# Validação da 0.0.64

Executada em Linux. Compilação/link Xcode, Mach-O, assinatura, carregamento e throughput físico da 0.0.64 não foram executados. Os resultados físicos recebidos são da 0.0.63: 40/3 Mbps com pedido 10 dBm e 29,03/3,16 Mbps com pedido 20 dBm.

| Verificação | Evidência |
| --- | --- |
| ASan/UBSan | 30 executáveis aprovados, incluindo o novo timer e as regressões de pipeline/HT/segurança/recuperação. `sanitizers-0.0.64.json`. |
| Suíte host | 76 executáveis C++, quatro testes Python, projeção regulatória e sintaxe dos adaptadores. `host-tests-0.0.64.txt`. |
| Cabeçalhos do kernel | 18 unidades com libclang/alvo x86_64 Darwin e MacKernelSDK; zero diagnósticos. Os imports C do frontend, inclusive BPF, continuam verificados. `native-header-check-0.0.64.json`. Isso não é link/ABI do binário final no Sequoia. |
| Projeto | 18 fontes, Debug/Release, x86_64, versão 0.0.64/build 64, credenciais vazias, experimentos desligados, pedido padrão 10 dBm e polling TX de 1 ms. `project-check-0.0.64.json`. |
| Novo teste integrado | `test_macos_tx_timer`: o próprio adaptador é executado com deadline/cancelamento e event sources modelados; timer na mesma workloop, intervalo 0/1 e origem das conclusões. |
| Pacing condicional | 200 quadros com RX/IRQ ausentes: 2260 ms no modo compartilhado e 113 ms com polling TX de 1 ms. Hardware simulado conclui por passo; não é resultado de velocidade de rádio. |
| Propriedade DMA | DONE com QCU ainda ocupada conserva todos os bytes e não reutiliza o lote, tanto com mapping direto quanto indireto. As regressões de pipeline/HT/TID/retry mesmo PN e retenção continuam ativas. |
| Ciclo de vida | Prazo já armado não é adiado por novos kicks; fila vazia cancela; disable/sleep/stop/release e callbacks cancelados não acessam memória liberada. Falhas de criação/attach/agendamento têm testes. |
| Recuperação | Regressões de RXORN/TX pendente, reset/INI/IQ, NF, RF-kill, rekey e limites de recuperação. O mock agora distingue falhas do timer IQ/RX das falhas do timer TX, preservando o ponto de injeção de cada cenário. |
| Descritores Linux | 47.904 imagens multirate e 2.880 individuais preservadas; formato e cadeia publicada não mudaram. |
| Deltas | Média de submissão/coleta calculada pelos deltas, fração por origem e rejeição de pares com modos de polling distintos; gauges não viram contadores. |

ASan/UBSan estão registrados em `sanitizers-0.0.64.json`; leak checking dos mocks permanece desativado pelos refcounts incompletos de IOKit. Empacotamento verifica CRC, bytes contra fontes, campos sem credenciais, versões, permissões de scripts e cobertura do runner.

O teste no Mac deve manter 10 dBm, HT20 e canal 1/20 MHz. Os novos contadores precisam confirmar quanto a rota adicional participa e se há efeito sobre latência/throughput. FIFO 512 bytes, rate control, política de potência, segurança e limites de reuso DMA foram preservados. F09 e os demais blocos pendentes não foram tratados como concluídos.
