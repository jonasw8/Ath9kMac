# Validação — Ath9kMac 0.0.48

Data: 11/11/2026. Ambiente: Linux, GCC/G++ 14.2.0, Python 3.12.14; análise por libclang com alvo x86_64 Darwin e cabeçalhos reais MacKernelSDK do Ath10kMac 0.0.91. Não havia Xcode nem AR9287 neste ambiente.

## Resultados

| Verificação | Resultado | Alcance |
|---|---|---|
| `sh scripts/run-host-tests.sh` | 47 executáveis C++ e um teste Python aprovados | Lógica portável, referências e adaptadores reais contra PCI/DMA simulados |
| ASan + UBSan | 10 executáveis aprovados | Estação, RXData, TX Linux, ANI, CCMP, WPA2 e quatro adaptadores macOS |
| `sh scripts/check-macos-adapter-syntax.sh` | Aprovado | Declarações reduzidas IOKit; não SDK/ABI |
| `scripts/check-kernel-headers.py` | 14 unidades, zero warnings/erros | Tipos/APIs com cabeçalhos reais e flags kernel; não gera objeto nem faz link |
| Projeto/plists/scripts | Sintaxe, 14 fontes no target, arquivos, flags AES, versões e shell/Python conferidos | Estrutura do pacote; não executa xcodebuild, PlistBuddy ou networksetup |
| Credenciais distribuídas | SSID/BSSID/PSK vazios; estação/WPA2/experimentos desligados | Configurar antes de compilar |

Sanitizers usaram `-fsanitize=address,undefined`, `-fno-omit-frame-pointer` e interrupção no primeiro erro. LeakSanitizer foi desativado: as declarações de teste não implementam destruição/refcount de todos os objetos IOKit. Portanto **não é auditoria de vazamentos** nem de concorrência no kernel.

## Evidência relevante

- TX: 2.880 imagens completas de descritores confrontadas com a função original Linux, incluindo FCS, retries/taxa, potência, controle e endereços.
- RF/potência: regressão de 329 casos RF/FIFO e 260 potência/OLPC/temperatura.
- ANI: 90 combinações dos controles da família antiga; máscaras, limiares, escuta e limpeza de contadores.
- RX engine: 104 pontos de falha de partida e 104 de restart; retenção em parada incerta e polling.
- RX contínuo: simulação de dez minutos com 24 reusos e extensão até a validade IQ de 20 minutos; duas conclusões IQ no cenário completo. Correção anterior preservada em timeout recuperável, NF periódico e falhas de stop/rearm.
- Estação: dois mapeamentos DMA, gates IQ/potência, MAC/BSSID/AID, associação, TX/Ethernet e fila; slot/CW do BSS; pausa NF coordenada; down/up com ACK/CTS; aviso de sleep e nova INI/reset no wake; retenção conjunta se TX não parar.
- WPA2: vetores de handshake/rekey; M2 não abre a porta de M4, ACK da M4 correta, M3 retransmitida em cache sem reinstalação, GTK/PTK e descarte por prazo.
- CCMP: ciphertext/MIC do vetor 1 da RFC3610; tamanhos, corrupção, replay, MIC inválido sem avançar PN, reinstalação e esgotamento PN.
- RX dados: padding QoS, key-miss limpo seguido de MIC/PN por software, rejeição de plaintext seguro; fragmentos por identidade/TID/prazo/PN; A-MSDU inteiro validado antes de entregar, resposta TX reentrante sem sobrescrever RX.
- Configuração: vetor publicado de PMK `IEEE`/`password` (dados artificiais), PSK, limites de entrada, modos e flags conflitantes.

## Reproduzir no host

```sh
sh scripts/run-host-tests.sh
sh scripts/check-macos-adapter-syntax.sh
```

A checagem opcional com cabeçalhos reais requer Python `libclang` e cabeçalhos de kernel obtidos separadamente:

```sh
python3 scripts/check-kernel-headers.py --headers /CAMINHO/MacKernelSDK/Headers
```

O relatório acompanha o projeto em `native-header-check-0.0.48.json`, neste diretório. `project-check-0.0.48.json` registra a estrutura conferida. O SDK não é redistribuído.

## Aceitação ainda necessária no Mac

1. Build/link x86_64 no Xcode; validar Mach-O KEXT_BUNDLE com o helper do projeto.
2. Após desligamento completo, carregar só a 0.0.48 configurada para um AP real em canal 1–11, modo misto legacy, aberto ou WPA2-Personal/CCMP.
3. Confirmar RX, IQ válida nas duas cadeias, TX submetido/concluído/ACK, autenticação/associação e AID. Em WPA2, segurança autorizada após M4.
4. Confirmar `Ath9kStationLink = Yes`, enX correto, DHCP, ARP, DNS e tráfego bidirecional. Interface registrada sem link não conclui este passo.
5. Medir perda/latência/carga; testar down/up, perda de AP, renovação de chaves, sleep/wake e overrun. Confirmar stop e ausência de DMA posterior.

Não há velocidade medida nem internet confirmada na 0.0.48. O log físico positivo da 0.0.47 valida só a base RX daquela revisão. HT/MCS, A-MPDU/BA/reordenação, HT40, scan/roaming, regdb completa e WPA3/EAP/PMF continuam pendentes.
