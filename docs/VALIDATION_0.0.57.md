# Validação — 0.0.57

Data: 12/11/2026, horário do usuário. Ambiente Linux, GCC/G++ 14.2; sem Xcode nem AR9287 físico.

## Base e evidência física

Base 0.0.56, SHA256 `6bf1b384b26d758b1463e9885ac8ef4dbcd2e7057ed26ff40074015228524b96`. Seus 283 arquivos foram comparados byte a byte com o ZIP entregue antes de criar uma árvore separada; a base permanece preservada.

O diagnóstico físico da 0.0.56 mostrou RX/PHY ativos, IQ válida, WPA2 autorizada, 8.080 completions TX/7.940 ACKs, 140 falhas TX, zero timeout TX/NF, zero reset DMA, zero perda/descartes por DONE e zero reciclagem de banco em 144.963 ms. A taxa preferida TX no instante da coleta era 11 Mbps; RX incluiu 8.269 quadros a 54 Mbps. Há um motivo histórico de desconexão 8, mas apenas um link up/autorização no registro, sem momento suficiente para atribuí-lo a uma queda após a associação.

Os 8.019 descritores drenados pelo timer representavam 65,5% do RX. O contador misturava polling e continuação de orçamento; não demonstrava que todos esses quadros perderam uma interrupção. As amostras instantâneas de bits/s eram zero na coleta. O usuário mediu 2,50/3 Mbps no macOS e 50/10 Mbps no Windows e confirmou o mesmo desktop/AR9287 em dualboot. Não inferimos ganho de velocidade de um contador cumulativo ou de uma taxa PHY.

## Fila e propriedade DMA TX

O código anterior transmitia um único descritor e esperava completion/fila ociosa antes de preparar outro. A revisão usa um mapeamento TX de 64 KiB, dividido em 16 slots de 4 KiB, com descritor de 96 bytes e payload de até 2 KiB por slot. Segmentos de 32 bits são obtidos pelo DMA mapper. A preparação rejeita falta de espaço, desalinhamento, overflow da janela de 4 GiB e sobreposição entre intervalos TX.

A cadeia inteira é construída com cauda nula antes de TXDP/TXE. Não se altera uma cauda ativa. Todos os slots permanecem imutáveis até a conclusão de todos os descritores e prova de QCU ociosa. O último completion só é contabilizado quando TXE e a pendência física também estão limpos. O campo hardware de pendência não representa o total de descritores; a contagem de software acompanha o lote completo.

Cada slot armazena plano de taxas, tipo de quadro e tag de autorização. O driver lê DONE pelo IODMACommand antes de copiar o completion completo, evitando depender da sombra CPU de uma memória indireta. A publicação copia apenas payload/descritor necessários pelo mesmo comando, com barreira antes do acionamento. Não há sincronização completa do mapa em cada pacote ou escrita em memória de um lote ativo.

Gerenciamento/EAPOL ficam isolados em lotes de um. Quadros de dados adjacentes podem usar até o limite configurado, com interrupção solicitada no final. A reserva de controle considera fila de software e entradas ainda pendentes no hardware. Há no máximo 30 quadros de dados pendentes e 32 entradas totais no limite de admissão.

Completion por slot alimenta o plano correto, contabiliza ACK/retries uma vez e ignora erros FIFO/filtro/timer como treinamento de RF. Progresso renova o prazo de timeout de dois segundos; tempo total de um lote pode ser maior quando ele continua avançando. Após parada comprovada, só os descritores ainda não contabilizados são marcados como falha. Parada incerta mantém o lote e os mapeamentos retidos. O reset comprovado da 0.0.56 continua sendo obrigatório antes da reutilização de memória em recuperações elegíveis.

## Saída imediata e reentrada

`networkAction` continua validando e encriptando antes de transferir o pacote para a fila. Após a aceitação, tenta servir TX pela workloop compartilhada. Uma guarda cobre toda a execução de `serviceStationTX`; uma resposta síncrona do callback writable apenas enfileira software, sem publicar novos descritores no meio da conclusão.

Após aceitar um pacote, uma falha de publicação/acionamento não vira NoResources para repetir o mesmo mbuf. O controlador encerra a sessão com parada segura e retorna o resultado de aceitação à camada que já transferiu a propriedade. Falhas permanentes anteriores à aceitação mantêm os resultados tipados da 0.0.55.

Antes de nova submissão, o serviço revalida sessão, lease e estado de energia/recuperação, inclusive após callbacks. Estado e link IORegistry são atualizados quando mudam, evitando strings/locks repetidos no caminho de dados; a publicação completa periódica continua. Os eventos reais do sink de rede não foram removidos.

## RX

O caminho normal por IRQ e watchdog mantém orçamento de 32 descritores. Uma continuação por timer pode drenar até 128 no modo contínuo da estação. Um prazo cooperativo de dois milissegundos é conferido entre quadros; ele não interrompe um quadro pela metade. Trabalho restante continua marcado e agenda o timer de 1 ms já existente.

O modo de diagnóstico por banco finito mantém o orçamento/cadência anterior. A regressão completa detectou a diferença de contagem de sincronizações quando a continuação maior era aplicada também a esse modo; o escopo foi restringido ao modo operacional contínuo. A verificação foi repetida após essa correção.

Os novos contadores separam timer de continuação e watchdog normal. Sua soma preserva o contador antigo. Holdback, cauda nula, releitura de DONE, watchdog de progresso, manutenção NF e prova de reset não foram substituídos por critérios permissivos.

## Referências primárias

- Linux [ar9002_mac.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/ar9002_mac.c): `ar9002_set_txdesc`, campos de link, séries e interrupção. A função original em `tests/linux_reference/AR9002TXReference.hpp` permanece sem mudanças.
- Linux [xmit.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/xmit.c): `ath_tx_txqaddbuf` encadeia descritores e aciona a fila legacy. A revisão usa lotes pré-publicados e espera ocioso antes de reutilizar armazenamento; não é um port do encadeamento ativo e tratamento de stale buffers do Linux.
- Linux [mac.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/mac.c): leitura da pendência e TXE para verificar fila ativa. O coordenador de parada/reset existente da kext continua exigindo as provas físicas de RX/TX/PCU/IRQ/BME.
- IODMACommand do MacKernelSDK real: APIs readBytes/writeBytes já usadas no RX, agora aplicadas à publicação e leitura pontuais de TX. A análise de API é separada dos mocks de memória coerente/indireta.

## Resultados dos testes

`scripts/run-host-tests.sh`: **59 executáveis C++ e dois testes Python**, exit 0; saída em `host-tests-0.0.57.txt`. Inclui os cenários de estabilidade da 0.0.56 e os dois novos executáveis.

### Descritores e limites

`test_ar9002_multirate_linux` compara **15.840 imagens completas de 96 bytes** com a função Linux original: combinações de quatro taxas descendentes, comprimentos, cadeias, potências, cauda nula/encadeada e interrupção ligada/desligada. Também verifica índice final, séries malformadas, link desalinhado, alias de mapeamentos e limite de 4 GiB. As 2.880 imagens de uma série anteriores continuam passando.

### Novo `test_macos_tx_pipeline`

Executa o adaptador real com produtor DMA independente que segue TXDP e links físicos, sem usar o cursor de completion do driver como lista de transmissão. Observadores proíbem publicação com TX ativo; snapshots verificam que prefixos de descritor e payloads permanecem imutáveis enquanto o produtor conserva propriedade/prefetch.

- Quatro casos combinam limite 1/16 e memória coerente/indireta. Cada caso envia **3.031 quadros CCMP** por repetidos lotes no mesmo mapeamento, totalizando **12.124**. O peer independente valida MIC/PN dos payloads; não há duplicação ou rollback. Em memória indireta, a sombra CPU permanece desatualizada, garantindo que o driver usa o backing efetivo.
- No ensaio inicial, 31 quadros exigem **31 acionamentos com limite 1 e três com limite 16**. É uma contagem controlada na mesma implementação, não comparação física com a 0.0.56 ou benchmark em Mbps.
- A primeira saída já inicia TX sem esperar 20 ms do timer. Admissão cheia não consome PN. Conclusões em séries alternativas alimentam a taxa do slot correto. Reentrada de writable não publica ou reescreve DMA ativa.
- Estado/link constante não gera novas publicações IORegistry durante as rajadas. Isso verifica remoção de trabalho repetido, sem medir seu custo real no kernel.
- DONE do último descritor com QCU ainda ativa mantém todo o lote retido. Limpar a fila permite a conclusão; não há liberação por DONE apenas.
- Um lote leva 24 segundos simulados, completando um quadro a cada 1,5 s: o prazo acompanha progresso e não produz timeout indevido.
- Dados/controle/dados dividem a cadeia nos limites EAPOL. Os vetores WPA2 anteriores continuam verificando M4 em lote individual e recusa de índice de fallback impossível.
- Seis falhas de transferência: payload curto, descritor curto, mutação seguida de retorno curto, leitura curta de status/completion e poison. Falhas antes do acionamento não iniciam DMA; falhas de conclusão com pendência não comprovada mantêm quarentena, sem reset genérico.
- Parada parcial após três completions de um lote de 16 conta exatamente 13 pendentes como falha. O timeout pela entrada normal também alcança isolamento/reset comprovado desse lote, reutiliza os mesmos dois mapeamentos e exige nova IQ/autorização.
- Um aviso de repouso disparado pelo callback de completion revoga a sessão sem nova publicação DMA. Retorno de callbacks não permite retomar uma sessão sem lease.

### Novo `test_macos_rx_budget`

- Memória coerente e indireta: primeira drenagem IRQ de 32; continuação de 128; consumo dos 96 restantes; novo quadro por polling normal. Os contadores somam exatamente os 257 descritores.
- Um relógio independente adiciona 1 ms por cópia de payload. Cada callback consome dois quadros antes do limite de 2 ms, conserva trabalho pendente e permite concluir a fila depois.
- Nenhuma parada de banco, reset ou sincronização completa RX Out é introduzida no tráfego normal desses casos.

### Regressões e outras verificações

- RX contínuo anterior: duas simulações de dez minutos/58.800 quadros CCMP, produtor independente, memória coerente/indireta, NF atrasada com TX pendente, retenção e falhas DMA. Continua aprovado.
- Estabilidade 0.0.56: DONE perdido/atrasado, wrap, descarte de cadeia/PN, prazos NF, timeout TX normal, falhas de isolamento e repouso durante INI diferida aprovados. Os modelos que injetam uma transmissão passam a declarar explicitamente o lote de uma entrada, sem remover seus cenários de falha.
- WPA2 com vetores independentes: ACK de M4, corrida M2/M3, retransmissão de M3, CCMP, replay, MIC, chaves e entrega RX com resposta aninhada continuam aprovados. O teste de saída inspeciona o payload já publicado, pois agora a saída pode iniciar TX imediatamente.
- Shims declarativos: `check-macos-adapter-syntax.sh` aprovado.
- Cabeçalhos reais MacKernelSDK, alvo x86_64 Darwin e flags kernel: **14 unidades, zero diagnósticos**, em `native-header-check-0.0.57.json`. Não gera ou vincula Mach-O.
- **ASan/UBSan: 13 executáveis**, em `sanitizers-0.0.57.json`, incluindo os dois novos, controle de taxas, Linux multirate, WPA2, estação e recuperações/RX anteriores. LeakSanitizer desativado devido aos refcounts/destrutores incompletos do mock; não é auditoria de vazamentos ou concorrência PCI física.
- Projeto/plist: 14 fontes Debug/Release, versão 0.0.57/build 57, x86_64/kext, dependências e scripts analisados, credenciais vazias e experimentos desligados. `Ath9kTXBatchLimit=16`; `Ath9kLegacyRateControl=true`. Registro em `project-check-0.0.57.json`.

## Limites e próximo teste

Não houve build/link Xcode nem teste físico da 0.0.57. Os modelos não reproduzem todo prefetch/cache PCI, latência de IRQ, coerência AppleVTD, ordenação ou comportamento de RF. A fila mantém a prova de ocioso da transmissão anterior, acrescida de completion de todos os descritores; a validação física da nova cadeia ainda é necessária.

O limite de 2 ms RX é cooperativo e verificado entre quadros. Os tempos TX em ms incluem tempo de rádio e atraso até contabilizar o completion, sem separar suas parcelas. Os contadores de acionamento/bytes e as simulações não substituem medição de download/upload no desktop.

O perfil continua legacy, sem HT/MCS/WMM ou A-MPDU/Block ACK/reordenação; CCMP continua em software. Não foi prometido alcançar os 50/10 Mbps do Windows nesta revisão. Potência, canal, RF/INI, IQ/NF e os critérios físicos de quarentena foram preservados. Próximo passo: teste físico prolongado e comparação das taxas/filas, antes da etapa de negociação HT e agregação.
