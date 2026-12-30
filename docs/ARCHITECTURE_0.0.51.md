# Arquitetura — Ath9kMac 0.0.51

Na 0.0.51, NF periódico da estação usa somente AGC/CCA com RX/TX ativos. Temperatura aguarda uma pausa de banco verificada. A assinatura DMA 0x1c0 estável tem recuperação limitada: isolamento PCI/IRQ/TX/PCU, reset com prova de RX/TX/PHY/IRQs ociosos, seguida de INI pelo timer e nova geração. O rótulo RecoveryUncertain continua permanente para falha de transporte ou prova incompleta. O reset conhecido é tratado antes de entrar nessa quarentena; os mapeamentos permanecem retidos até a prova.


Na 0.0.50, o helper usa a propriedade BSD nativa, a parada fecha filtros MAC/PHY antes de RXD e o caminho por software força bypass da criptografia de hardware. O receptor exclui outros BSSes antes de MIC/PN; contadores históricos de link/autorização são distintos do estado atual.

O alvo habilitado é o AR9287 PCIe `168c:002e` em macOS Intel. O projeto separa a lógica portável e a propriedade dos objetos IOKit. A estação desta revisão precisa de build e validação física no Mac; testes de host não demonstram associação por rádio.

## Propriedade e serialização

`Ath9kPCIDevice` é a única personalidade PCI. Abre o dispositivo, mapeia BAR0 e mantém workloop, IRQ, mapper, descritores RX/TX, reset e energia. `Ath9kEthernetController` é um serviço filho, sem match PCI próprio. Apresenta `IOEthernetInterface`/`enX`, fila, estatísticas e link, usando o mesmo workloop retido até sua liberação final.

Os callbacks `Ath9kNetworkSink` e as chamadas `networkEnable`/`networkOutput` passam pelo proprietário serializado. RX pode provocar uma resposta imediata da pilha; por isso os buffers de criptografia RX e TX são distintos.

| Componente | Responsabilidade |
|---|---|
| `Core/ChipCatalog`, `Hardware/FamilyOps` | Identidade PCI, perfis habilitados e seleção de família |
| `Hardware/Ath9kHAL` | Preparação AR9287 pela família e evidência operacional |
| `Hardware/Families/AR9002` | Reset/PLL/INI, board/RF/potência, AGC/NF/IQ e ANI específicos |
| `Hardware/RX` | ABI legacy, status, validação DMA e partida/parada/rearme |
| `Hardware/TX` | Descritor AR9002, QCU/DCU, timings, submissão e completion |
| `Hardware/80211` | Beacons, estação, LLC/SNAP, fragmentos/A-MSDU, RSN/supplicant e CCMP |
| `macOS/Ath9kPCIPassiveRX` | Adaptador RX/TX real, manutenção, estação, IRQ/watchdog e recuperação |
| `macOS/Ath9kEthernetController` | Apresentação Ethernet e integração de mbufs com o macOS |

A HAL/família recebe callbacks do proprietário para a transação real. A lógica portável não abre PCI nem detém objetos IOKit. Outros chips continuam fechados. O antigo survey não concede prontidão operacional.

## DMA e calibração

Há dois mapeamentos `IODMACommand`/`IOMapper`, com endereços de saída de 32 bits: banco RX e página TX. Endereços físicos da CPU não substituem endereços do mapper. RX usa 1.024 descritores de 96 bytes em stride 128 e buffers de capacidade 4.092 bytes em stride 4.096. O último descritor termina a cadeia. TX usa um descritor em voo e fila de software de 32 entradas.

RX ainda reutiliza o banco por parada/rearme completo. Antes de desligar Bus Master, pausa e confirma TX, além de PCU/RX/DMA. Parada TX incerta retém ambos os mapeamentos, mesmo que RX tenha parado. Esse estado não é apagado para um reset especulativo. Reposição individual de descritores permanece pendente.

NF inicial e periódico têm políticas distintas; o periódico preserva a referência filtrada. Amostras fora da faixa são sanitizadas com evidência bruta disponível. IQ tem validade de 20 minutos e retry de 5 segundos em timeout recuperável. A correção anterior vale apenas no mesmo canal/geração. Nova medição não invalida correção aplicável nem impede TX já operacional quando o proprietário coordena a medição.

## Estação, segurança e link

O perfil configura SSID/BSSID/canal fixo, autenticação aberta e associação infrastructure. TX aguarda IQ válida, limites de potência/CTL e DMA. AID é programado após aceitar a associação. Link Ethernet exige associação e, em WPA2, ACK da M4 correspondente. Beacons ou criação de `enX` não equivalem a link.

As taxas anunciadas são legacy 802.11b/g. Slot/CW acompanham o BSS, com adaptação simples por ACK/retries. O PHY usa preparação HT20, mas a estação não anuncia HT/WMM. Não há negociação A-MPDU/Block ACK ou reordenação. Parsers QoS, fragmentos e A-MSDU não significam negociações completas.

Supplicant/CCMP ficam no kernel nesta revisão, reaproveitando o Ath10kMac. MIC, replay/PN, M3 retransmitida sem reinstalação, renovação PTK/GTK e porta controlada precedem entrega de dados. RNG usa `random_buf`. O helper deriva PMK fora do kernel; Info.plist/bundle configurado contém credencial. Ainda não há user client/app de configuração.

## Energia e recuperação

Down/up controla dados e respostas automáticas ACK/CTS. Sleep operacional para RX/TX juntos. Wake só reinicia após parada limpa, com novo power/reset/PLL/INI/RF/AGC/NF e geração de calibração. Não há replay inverso de journal analógico. Recovery por overrun é limitado a três tentativas pelo mesmo caminho; erro de acesso/estado incerto mantém bloqueio.

Campos antigos de survey/INI são evidência da respectiva etapa, não indicadores globais de conexão. O diagnóstico operacional publica RX/TX, BME, IQ válida/idade/geração, segurança, link, ANI e parada conjunta.

## Pendências

Build/link Xcode e teste físico da 0.0.48; tráfego prolongado, AppleVTD e sleep/wake; reposição RX individual; HT/MCS/SGI, A-MPDU/BA/reordenação e HT40; scan/roaming multicanal; regdb completa; WPA3/EAP/PMF e menu Wi-Fi nativo. AR9287 não oferece 5 GHz.

Propostas e estados antigos estão em [docs/ARCHITECTURE_THROUGH_0.0.35.md](docs/ARCHITECTURE_THROUGH_0.0.35.md); documentam o histórico, não o estado atual.
