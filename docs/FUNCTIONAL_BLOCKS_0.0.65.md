# F12, F14, F13 e app — contratos da 0.0.65

| Bloco | Implementação | Limite prático |
| --- | --- | --- |
| F12 | IOPM por dispositivo; barreira de desligamento; coordenação root/PCI; SerDes e WA AR9287 D0/D3; reset/INI/IQ novos; retenção conjunta na falha | Precisa de ciclos físicos. Política de configuração PCI/ASPM do pai permanece em IOPCIFamily. Não há política própria de idle D3, WoWLAN ou ajuste de L0s/L1 pelo app. |
| F14 | IOUserClient com privilégio/tarefa revalidados, ABI fixo e buffers pequenos no heap; CLI e app; Acesso às Chaves; PMK volátil | Autoriza usuário da sessão, não autentica uma assinatura exclusiva do app. Compatibilidade antiga com plist continua explícita e contém PMK se configurada. |
| F13 | Scan passivo 1–13 conforme RX; conexão conforme TX/EEPROM/CTL; CSA/quiet; busca/reconexão ao mesmo SSID e segurança; cancelamento/retorno; validação TIM/DTIM | Foreground, com interrupção e reassociação. Não inclui roaming contínuo, powersave operacional, TSF/TIM/DTIM completo, PMF ou background scan mantendo PTK. |
| App | Barra de menus, redes, senha/Keychain, rede manual/oculta, conexão/desconexão e status do enX | Precisa de build e teste nativo. Associação não prova DHCP nem acesso à internet. Serviço novo pode precisar de configuração administrativa do macOS. |

## Propriedade e ABI

Ath9kPCIDevice mantém a propriedade exclusiva do rádio, workloop, DMA, IRQ e segurança. Ath9kUserClient mantém referências do proprietário e da workloop até free(), para que um handle antigo receba erro após stop(), sem tocar em recursos liberados. Toda mutação entra na mesma workloop. A tarefa que usa a porta deve ser a que abriu o cliente; root ou usuário local/foreground deve continuar autorizado. Não há métodos de MMIO arbitrário, mapeamento de memória, chamada assíncrona ou descritores externos.

`Shared/Ath9kControlABI.h` define versão 1: pedido de 136 bytes e resposta de 2.552 bytes. A resposta fica abaixo de 4 KiB para o caminho inband do IOKit. Tamanhos exatos, versão, seletor, campos reservados, SSID até 32 bytes, BSSID unicast, país, canal, segurança e potência são validados. Campos reservados ocupam explicitamente a cauda de cada BSS, sem padding de pilha copiado ao userspace. Falhas retornam saída zerada. O app recebe somente metadados/estado/BSS; não recebe PMK/PTK/GTK. Pedidos copiados são apagados antes de liberar o workspace.

Seletores: status, scan, connect, disconnect, set-country, forget, cancel-scan. `expectedGeneration=0` não condiciona a mutação; um valor não zero deve coincidir com a geração atual. Scan/connect simultâneos são recusados com busy. Disconnect/forget cancelam intenção de reconexão e apagam a PMK do perfil; durante D3 isso ocorre sem MMIO. Sair do app não desconecta: o rádio continua sob o proprietário do kernel.

## DMA, retune e energia

As duas áreas DMA são alocadas/mapeadas uma vez em start(), fora da gate. O caminho controlado de troca de canal não aloca/reorganiza IOVA. Antes do primeiro uso (inclusive após repouso ocioso), confirma RX, QCU, pending, PCU e IRQ ociosos, além de BME off. A partir daí usa o reset físico normal. A preparação INI entra por callback separado, evitando empilhar o workspace de calibração sob o pedido userspace ou sob o reset.

Scan nunca configura estação/ACK nem transmite probe request. Desabilita associação durante a mudança, invalida IQ antigo e só libera TX após IQ nova, regulação e configuração completas. Ao restaurar uma conexão, descarta BA/reorder/segurança antigos e executa novo handshake. Nenhum caminho reutiliza buffers depois de parada não provada. BME off, isoladamente, não basta para liberar memória.

As notificações root e PCI podem chegar nas duas ordens. D3 bloqueia ambos os timers e o runtime antes de reconhecer a transição; D0 não retoma enquanto root ainda está em sleep. Wake não duplica o reset. A sequência AR9287 SerDes/CLKREQ de nove palavras mais latch e os valores WA seguem `ar9002_hw.c`, `ar9002_initvals.h` e `reg.h` do Linux, pin `9d66f26fefacebfeed15de31c1123451a17ff119`, sob LICENSE-ATH9K. A escrita serial não é tratada como registrador legível e nunca recebe journal inverso. PMCSR/ASPM do pai não são escritos diretamente.

## Descoberta, CSA e reconexão

A busca percorre somente a interseção RX do país e EEPROM, com 350 ms de recepção por canal e prazo total de 90 s. Cache limitado a 32 BSS, deduplicado por BSSID, preserva SSID bruto. Rejeita IEs truncados/duplicados relevantes e anúncios de canal divergentes do RF sintonizado. WEP/TKIP, WPA3-only, enterprise ou PMF obrigatório aparecem como segurança não suportada. O scan conectado é interrompido e retorna ao perfil ao terminar ou cancelar. Disconnect durante scan apaga o perfil e não retorna à rede.

CSA só é acompanhada a partir do BSSID associado; o destino precisa de canal TX permitido e nova preparação regulatória completa. Modo quiet interrompe TX e ACK/CTS antes do retune. O anúncio CSA não amplia país/capacidade; alvo 5 GHz ou fora da política interrompe o rádio com erro. CSA sem PMF conserva a limitação de autenticidade dos management frames do modo WPA2 suportado.

Quando a conexão não se recompõe no prazo, a política opcional AutoReconnect busca BSS recentes do mesmo SSID e tipo de segurança. Escolhe o maior RSSI permitido, com idade máxima de 30 s. Há no máximo três tentativas, com espaçamento mínimo de 60 s entre buscas automáticas. Não é fast roaming: novo BSSID implica associação e PTK novas. A primeira associação dá até 45 s após RX iniciar para IQ/MLME/segurança; o estado IP continua no macOS.

## Credenciais e app

O app deriva PMK com PBKDF2-HMAC-SHA1/4096 via CommonCrypto, fora do kernel. Acesso às Chaves armazena senha na conta do usuário, não sincronizada e acessível com a sessão desbloqueada. Perfil em NSUserDefaults contém apenas SSID/BSSID/canal/país/segurança e metadados públicos. Só salva senha após abrir o link protegido. Buffers C transitórios são apagados; objetos Foundation de senha existem transitoriamente na memória do processo e não constituem garantia de zeroização de todas as cópias internas do framework.

O app fica na barra de menus, sem Dock, e usa a mesma API do CLI. App/CLI têm projeto próprio, com SwiftUI e ponte Objective-C. Uma cópia local idêntica do ABI permite builds sem referências entre repositórios. Feche-o antes de descarregar/recarregar a kext. O build usa assinatura ad hoc local; não inclui distribuição/notarização nem instalador privilegiado. O frontend continua Ethernet/enX com o nome Ath9k WLAN Adapter. Não se promete menu Wi-Fi nativo ou DHCP configurado por um cliente não privilegiado.
