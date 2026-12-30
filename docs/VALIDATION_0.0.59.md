# Validação da 0.0.59

Execução em Linux, sem AR9287 físico ou acesso ao Mac do usuário. O pacote é fonte. Não houve build/link Xcode, assinatura, teste kmutil, validação do executável Mach-O gerado ou medição de internet da 0.0.59.

| Verificação | Evidência |
| --- | --- |
| Suíte completa | 70 executáveis C++, warnings como erro, e dois testes Python; `host-tests-0.0.59.txt`. |
| ASan/UBSan | 24 executáveis; `sanitizers-0.0.59.json`. Leak checking desativado pelos refcounts incompletos dos mocks IOKit; isso não é auditoria de leaks do kernel. |
| Descritor Linux original | 47.904 imagens multirate completas, incluindo SGI, QoS pad e first/middle/last de agregado, mais 2.880 individuais. A comparação encontrou e corrigiu o requisito de zerar delimitadores na última MPDU. |
| Headers reais | 14 unidades de produção analisadas por libclang com MacKernelSDK, alvo x86_64 Darwin, sem diagnósticos; `native-header-check-0.0.59.json`. Não é build/link/ABI do Sequoia. |
| Sintaxe reduzida | Adaptadores RX/TX, INI, energia e Ethernet com shims, sem exceptions/RTTI. |
| Projeto/plist | Debug/Release, 14 fontes, cinco novos headers registrados, versão 0.0.59/build 59, x86_64, credenciais vazias e experimentos desligados; `project-check-0.0.59.json`. |
| Stack exploratório | `stack-usage-0.0.59.json`, GCC/Linux/shims em -O0 e -Os. Maiores frames: INI 1.216/1.168 bytes, RX/TX 2.096/1.328, frontend 208/176. Valores por função, não soma de chamadas nem stack AppleClang. Reorder de aproximadamente 1 MiB fica em membro do objeto de recursos no heap. |
| Pacote | CRC, bytes contra a fonte, versão, credenciais, cobertura do runner e modos executáveis verificados durante empacotamento. |

## Casos acrescentados

- `test_ht20_protocol`: HT/WMM estrito, negociação/fallback legacy, capacidades SMPS conservadoras, associação, sequência QoS, taxas HT, duração Linux, ADDBA/DELBA, limites de agregado e bitmap BA. Promoção/interferência/recuperação de MCS.
- `test_ht_reorder`: buracos, duplicatas, wrap 4095→0, janela, BAR, timeout de 100 ms e reset. A saída ordenada recebe o ciphertext original.
- `test_macos_ht_runtime`: executa a implementação real, com backing coerente e indireto. ADDBA, descritores/publicação do QoS pad, BA parcial e retry sem nova cifra/PN. RX com PN fora de ordem entra na reordenação e só depois no CCMP. Pairwise rekey conserva BA e mantém M4 como condição do link.
- `test_macos_ht_failures`: falhas de leitura de status/imagem/ciphertext, poison, série final inválida, transporte com bitmap não confiável, ausência de BA, limite de retry, BAR e distância entre sequências. Não presume ACK a partir de TxOK.
- `test_macos_network_frontend`: ifnet_input recebe header/receptor/lista e deltas; verifica errno/consumo em falha, BPF, falta de memória/cópia/referência, interface ausente, comprimento de alocação maior, erro de header/setdata, lote automático de 128 e flush na parada. Cada mbuf é liberado uma vez e cada referência ifnet tem release.
- `test_legacy_tx_policy`: evidência expirada usa uma tentativa de sondagem e é renovada por ACK, mantendo as regressões existentes de probabilidade e duração.
- `test_ar9287_full_bringup`: capacidade de 722 fixada; preenchimento máximo do probe apenas simulado e rejeição de buffer insuficiente sem MMIO. Restore permissivo de simulação não é o restore conservador da kext.

## Referências

Ath9k Linux, snapshot `9d66f26fefacebfeed15de31c1123451a17ff119`: [ar9002_mac.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/ar9002_mac.c), [xmit.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/xmit.c), mac.h e mac80211. Corpo da função de referência `ar9002_set_txdesc`, mantida com sua licença: SHA-256 `a6af7771c76d176b0f0fbb67d90057898fd60bebb82776f0a8e90b614784d98b`.

Contrato público Apple: cabeçalhos MacKernelSDK do projeto Ath10kMac 0.0.91, `IONetworkInterface.cpp` público e XNU [kpi_interface.c](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/net/kpi_interface.c)/[dlil.c](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/net/dlil.c), consultados em 12/11/2026. As cópias XNU consultadas são do branch main, não o binário exato do Sequoia. SHA-256 dos arquivos: `2c5ee0e4ae23c2b2b9ab5a63fa542fb727667ee4535c850076f09904f25f574e` e `21839fe91cda2201624d0aa0ed3396eba04f8f684a395040e0c784836870f25b`. A troca de API se baseia no contrato público; a causa exata do zero no sistema do usuário continua sendo hipótese até medir.

## Teste físico decisivo

Na pasta nova, configure sua rede e compile com Xcode:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --wpa2
sh scripts/build-macos.sh
```

O configurador solicita a senha sem eco e grava a PMK derivada. Não distribua a cópia configurada. Mantenha canal 1 e 20 MHz. Use apenas uma versão carregada por vez; se a sessão anterior deixou DMA retido/estado incerto, comece com o desligamento completo já utilizado nos testes.

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.59-antes.txt" 2>&1
```

Depois do teste de tráfego:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.59-depois.txt" 2>&1
```

| Grupo | Leitura esperada |
| --- | --- |
| DriverVersion/Build | 0.0.59/59, sem confundir a versão do fonte com a kext já carregada. |
| FrontendRXDelivery/LastInputErrno/InputErrors/Rejected | Caminho `public-ifnet-input-explicit-deltas`; errno zero e rejeições estáveis durante entrega normal. |
| FrontendRXBSDStatsValid/IfIndex/Packets/Bytes | Snapshot da interface real. Conferir mesmo índice/enX e deltas contra netstat; comparar com Submitted/SubmittedBytes. |
| FrontendRXHeaderErrors/InterfaceErrors/AllocationErrors/CopyErrors/Pending | Sem crescimento inesperado; Pending volta a zero após flush. |
| HT20Requested/HT20Active/HTPeerRXMCSMask/HTShortGI | HT só ativo com negociação válida; SGI depende do AP. |
| HTTXBAActive/Pending/Declined/BARequests | Distingue negociação de BA, timeout/recusa e fallback sem agregação. HT ativo pode existir sem BA. |
| HTTXAggregates/Subframes/PartialBA/MissingBA/Retried | Evidência de agregação e qualidade de entrega, não apenas sinalizadores de capacidade. |
| HTRXBATIDMask/ReorderBuffered/Released/Old/Timeouts/Gaps | Acordos RX e reordenação; timeout/gap altos merecem correlação com perdas. |
| TXMCSnAttempts/ACKs/Bytes/FailedPackets/TransportErrors | Distribuição real por MCS ao longo da sessão, em conjunto com a probabilidade estimada. |
| LinkUps/autorizações/reset/recovery/CCMP | Associação sustentada e ausência de regressão de chaves, MIC, DMA ou energia. |

Para comparação controlada, repita a configuração com `--legacy`, recompile e substitua a kext, mantendo AP, canal, largura e potência. Essa opção desativa HT/WMM/A-MPDU, preservando as correções BSD e legacy. Não compare apenas a taxa nominal do link ou o último MCS: use tráfego, latência, erros e deltas no mesmo intervalo.
