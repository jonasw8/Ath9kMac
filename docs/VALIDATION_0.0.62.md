# Validação da 0.0.62

Execução em Linux. Sem Xcode/macOS físico: não foi gerado/linkado um Mach-O, nem feita assinatura, carga kmutil ou medição da velocidade desta versão.

| Verificação | Evidência |
| --- | --- |
| Suíte host | 74 executáveis C++, quatro testes Python, gerador regulatório e sintaxe dos adaptadores. `host-tests-0.0.62.txt`. |
| ASan/UBSan | 28 executáveis, incluindo os dois novos testes FIFO e as regressões de TX/RX/HT/segurança/recuperação/regulação. `sanitizers-0.0.62.json`. |
| SDK de kernel | 18 unidades, libclang/alvo x86_64 Darwin e cabeçalhos MacKernelSDK reais, zero diagnósticos. Os 18 imports C do frontend, incluindo BPF, continuam verificados. `native-header-check-0.0.62.json`. Isso não substitui link da kext no Sequoia. |
| Projeto Xcode | 18 fontes, Debug/Release, x86_64, versão 0.0.62/build 62, credenciais vazias, experimentos desativados, potência padrão 10 dBm. `project-check-0.0.62.json`. |
| Descritores Linux | Regressões de 47.904 imagens multirate e 2.880 individuais preservadas. O formato TX não mudou. |
| Política de potência | 95.160 combinações país/canal/potência; pedido máximo 40 half-dB, mesma interseção país/EEPROM, targets e CTL ainda limitam o plano. `test_regulatory_policy`, `test_station_configuration`. |
| FIFO portável | Valor inicial 0x00020015 vira 0x00020085, bits alheios preservados, flags separados, máximo 63, readback/poison/write failure, ausência de escrita com QCU ocupada, restauração do nível aprendido após reset. `test_ar9002_tx_fifo`. |
| FIFO integrado | Adaptador real com DMA direto/indireto; ajuste adiado durante lote, sucessor imutável, guard de registrador, contagem única para agregado e exclusão de underrun do feedback RF. `test_macos_tx_fifo`. |
| Deltas | Intervalo/bytes, ratios de agregação/BA/underrun, gauges fora de deltas, endpoint ausente identificado, reset/reconexão/mudança de perfil rejeitados, whitelist sem credenciais e CLI. `test_tx_performance.py`. |

ASan/UBSan e empacotamento são registrados em `sanitizers-0.0.62.json` e na conferência do pacote. Leak checking dos mocks é desativado pelos refcounts IOKit incompletos.

O checkpoint físico continua sendo a 0.0.60. O ajuste de FIFO e o pedido explícito maior de potência precisam do ensaio descrito em [TX_PERFORMANCE_0.0.62.md](TX_PERFORMANCE_0.0.62.md). Não foi alterado o encadeamento de descritores ativos, o piso de fallback ou a calibração periódica. F09/F12/F14/F13 continuam abertos; a organização F15 e regulação F11 da 0.0.61 foram preservadas.
