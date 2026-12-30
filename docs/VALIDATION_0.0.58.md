# Validação da 0.0.58

## Ambiente e alcance

Revisão de fonte executada em Linux. Sem acesso ao AR9287 ou ao macOS do usuário; não houve build/link Xcode, assinatura, carregamento kmutil, validação Mach-O final nem teste RF desta revisão. O pacote contém o projeto fonte para compilar no Mac.

## Verificações locais

| Verificação | Resultado / evidência |
| --- | --- |
| Suíte completa | 66 executáveis C++ com `-Wall -Wextra -Werror -pedantic` e dois testes Python. Log em `host-tests-0.0.58.txt`. |
| ASan e UBSan | 20 executáveis de controle de taxas, criptografia, DMA, tráfego e regressões. `sanitizers-0.0.58.json`. Leak checking desabilitado porque os refcounts dos mocks de IOKit são incompletos. |
| Cabeçalhos de kernel | 14 unidades de produção analisadas contra os cabeçalhos reais de MacKernelSDK por libclang, sem diagnósticos. `native-header-check-0.0.58.json`. Checagem de fonte; não é link/ABI de Sequoia. |
| Sintaxe dos adaptadores | RX, INI, frontend Ethernet e energia com shims e sem exceptions/RTTI. |
| Projeto Xcode / plist | 14 fontes ativas, Debug/Release, versão 0.0.58/build 58, x86_64, dependências válidas, credenciais vazias e experimentos desativados. `project-check-0.0.58.json`. Dez scripts shell e quatro Python parseados. |
| Descritores Linux | 47.520 imagens multirate com proteção/duração/links/IRQ + 2.880 imagens individuais contra a função original Linux; memória completa de 96 bytes comparada. |
| Stack exploratório | `stack-usage-0.0.58.json`: run INI 864 bytes Debug e 624 bytes -Os em GCC/Linux/shims, após mover planos para heap. Antes a auditoria observava 4.400/3.760. Valores por função, não consumo total da cadeia nem valor AppleClang. |
| Pacote | CRC, bytes de cada arquivo contra a fonte, versão, modos executáveis, ausência de artefatos compilados e de credenciais reais verificados no empacotamento. |

Os testes antigos de tráfego mantêm as provas de backing coerente/indireto, produtor DMA independente, lote TX imutável, conclusão por slot, reentrada, NF/IQ, watchdog, interrupções, overrun, retenção e reset. As expectativas de número de tries foram atualizadas para **entre o número de séries e sete**, pois o novo orçamento evita gastar sete tentativas lentas em um pacote grande. O bit DurUpdate agora é esperado nos descritores operacionais. As comparações com a referência Linux permanecem independentes dessas expectativas.

## Regressões novas

- `test_macos_rx_transactions`: o produtor conclui entre a cópia de metadados e DONE que quebrava a 0.0.57; o consumidor corrigido espera a aquisição. Testa ambos os backings, descarte de cadeia MORE de três descritores, recuperação em quadro independente, rejeição do frontend, flush e falta de memória do workspace sem escrita MMIO.
- `test_macos_security_failures`: falhas operacionais em GTK, M1 pairwise, M3 e resposta repetida com fila cheia fecham port e chegam à recuperação/quarentena. Uma renovação GTK normal permanece funcional.
- `test_macos_rfkill_policy`: ACK/CTS automáticos e QCU bloqueados, interface down/up sem bypass, liberação apenas com fila ociosa e associação nova.
- `test_legacy_tx_policy`: equações de duração Linux, respostas básicas/obrigatórias, preâmbulo curto, mudanças ERP, estimativa tentativa/sucesso e expiração de evidência.
- `test_macos_legacy_tx_policy`: descritor que o adaptador real publica, NAV, duração de todas as séries, CTS dinâmico, RTS forçado, CCK curto e telemetria por taxa/classe.
- `test_macos_network_frontend`: executa o frontend e RX reais com modelo de mbufs/IONetworkInterface. Exercita fila/flush, bytes, rejeições, saídas de erro, link-down, disable e liberação exata de cada mbuf. Não substitui a validação BSD no Mac.
- `test_macos_restore_failures`: dono real de restauração, injeção em 20 escritas e 18 leituras, cinco grupos, RTC, perda de PCI memory decode e ausência de novas tentativas após incerteza.

## Compilar e testar no seu Mac

Use a nova pasta de fonte, que vem sem a sua PMK. Mantenha o roteador no canal 1 e 20 MHz como no teste anterior:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --wpa2
sh scripts/build-macos.sh
```

A senha é solicitada sem eco. O configurador não coloca a senha textual na kext, mas a PMK derivada ainda é credencial e fica no perfil/bundle configurado. O pacote distribuído não a contém.

Substitua a kext antiga usando o mesmo procedimento de teste das revisões anteriores. Se a sessão antiga indicou DMA não parado, retenção ou pedido de power cycle, mantenha o desligamento completo antes de usar o novo binário. Não sobreponha um driver carregado nem tente liberar DMA retido à força.

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.58-antes.txt" 2>&1
```

Faça o teste de tráfego na mesma rede e execute de novo:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.58-depois.txt" 2>&1
```

O coletor agora inclui os contadores BSD da interface correta; não é necessário supor que continuará sendo en4. Os scripts de configuração e ativação não foram alterados para mudar canal, potência, segurança do sistema ou hardware.

## Ler os resultados

| Grupo | Como interpretar |
| --- | --- |
| `Ath9kDriverVersion/Build/OperationalState` | Deve mostrar 0.0.58/58 e o estado runtime atual; não confundir relatório de preparação com link ativo. |
| `Ath9kStationEthernetRX/Bytes` | Pacotes aceitos pelo sink do frontend; agora exclui falta de memória/cópia. Não é contador de ACK nem de tráfego WAN. |
| `Ath9kFrontendRXOffered/Queued/Submitted/SubmittedBytes` | Oferta, enfileiramento e flush entregues à interface. Espera-se que o delta de Submitted acompanhe os pacotes BSD de entrada. |
| `Ath9kFrontendRXAllocationErrors/CopyErrors/StateDrops/QueueMismatch/Pending` | Localizam perdas no frontend. Pending deve voltar a zero após drenagem. QueueMismatch deve permanecer zero. |
| `Ath9kTX{Data,EAPOL,Management}Rate{kbps}…` | Totais de vida da sessão por taxa e classe: Attempts, ACKs, AttemptFailures, Bytes, FailedPackets, TransportErrors. Bytes são bytes MAC sem FCS, não bytes Ethernet/WAN. |
| `Ath9kTXDataRate{kbps}Probability1024` | Estimativa normalizada em 1024; não confundir probabilidade com taxa física. |
| `Ath9kTX{classe}Size{Small,Medium,Large}…` | Tamanhos MAC <=256, <=1024 e >1024 bytes. Permite separar controle curto de tráfego de dados maior. |
| `Ath9kWork…` | Tempos em microssegundos na workloop, TX, RX e CCMP; máximos não representam percentis. ServiceTotalUs inclui chamadas espúrias e o diagnóstico. |
| `Ath9kStationPower…TwiceDb` | Unidade de meio dB, antes do offset de codificação da tabela; cfgCTL e origem são publicados. A política de domínio ainda é parcial. |

Falhas de hardware/criptografia/transporte não são todas perda RF. Comparar deltas do mesmo período, não apenas o último rate raw. IP recebido por DHCP, link verde ou 54 Mbps nominais não demonstram ganho de throughput por si sós.

## Recursos maiores que continuam fora desta revisão

HT/MCS/WMM/A-MPDU/BA/reordenação; política regulatória completa; D0/D3/ASPM por dispositivo; scan/CSA/roaming; configuração autenticada por userspace/Keychain; novas famílias de chips e interface Wi-Fi nativa. A revisão preserva o perfil legacy testável enquanto corrige seus defeitos.
