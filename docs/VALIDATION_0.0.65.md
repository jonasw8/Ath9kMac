# Validação da 0.0.65

Fonte preparada em Linux. Os testes e headers Apple não equivalem a build/link da kext, compilação AppKit, nem ensaio do AR9287.

## Verificações reproduzíveis

```sh
sh scripts/run-host-tests.sh
sh scripts/check-macos-adapter-syntax.sh
```

O primeiro executa os 80 testes C++, quatro suítes Python e projeção regulatória. O teste C do transporte userspace agora pertence ao projeto Connectivity separado. Novos cenários incluem scan real do adaptador simulado nos 13 canais, ausência de TX/ACK no scan, reset/INI separados, cancelamento/disconnect, IQ/porta WPA2, controle de acesso/tarefa/ABI, CSA quiet, CSA fora do domínio, roaming controlado, sleep durante scan, forget sem MMIO em D3 e primeiro scan após sleep ocioso. F12 verifica ambas as ordens de notificação e retenção de memória após TX não parar. SerDes/WA são comparados com constantes da sequência Linux e todos os pontos de falha do transporte. O teste C verifica mensagens inband, sanitização de respostas malformadas, parser de BSSID e parâmetros PBKDF2; não testa a implementação Apple de CommonCrypto/Keychain.

Os 34 casos ASan/UBSan do kernel e a checagem dos 21 fontes de produção contra MacKernelSDK estão registrados nos JSON desta revisão. O projeto Xcode da kext inclui todos os fontes de produção uma vez. O projeto Connectivity separado contém a UI SwiftUI e a ponte userspace; seu CLI é compilado por script próprio. Não há AppKit/IOKit userspace no link da kext. O projeto do app foi validado estruturalmente; só o Xcode no Mac pode confirmar seu build/link e a UI.

## Roteiro no Mac

1. Preserve a versão estável, feche o app e descarregue a kext antiga. Compile a kext com build-macos.sh; no projeto Connectivity separado, use build-app.sh. Carregue somente a cópia recém-compilada.
2. Sem configurar SSID no plist, abra o app e confirme o estado ocioso. Selecione BR no Brasil. Faça busca: confira JONAS, BSSID 9c:63:5b:90:29:6e e canal 1. Nenhum erro de acesso/ABI deve aparecer.
3. Conecte com WPA2, aguardando IQ e negociação. Confira associação, en4/link, DHCP e navegação. O app pode abrir o Acesso às Chaves. Feche e reabra o app: a conexão deve continuar; desconecte e reconecte com a senha salva.
4. Teste cancelamento de scan e scan conectado: há interrupção deliberada, seguida de nova associação. Clique em Desconectar durante a busca: não deve reconectar por conta própria. Esquecer senha deve apagar a entrada do Acesso às Chaves e a credencial do runtime.
5. Faça sleep/wake conectado, desconectado antes do primeiro scan e durante a busca. Exija uma única nova geração de reset, IQ antiga inválida e retorno ao perfil correto. Se aparecer `power-cycle-required`, interrompa os testes e faça desligamento completo antes de nova carga.
6. Depois, teste canal 6, 11, 12 e 13 no AP, respeitando país/EEPROM. CSA/roaming exigem AP e cenário apropriados; não foram validados fisicamente. Não selecione 5 GHz para esta placa.

Coleta, sem senha/PMK na resposta:

```sh
sh scripts/collect-control-diagnostics.sh > ath9k-0.0.65-controle.txt
sh scripts/collect-rf-diagnostics.sh > ath9k-0.0.65-radio.txt
```

Esta revisão não foi avaliada com teste de velocidade. Powersave Wi-Fi completo, scan preservando associação, fast roaming, F09 e famílias adicionais continuam pendentes.
