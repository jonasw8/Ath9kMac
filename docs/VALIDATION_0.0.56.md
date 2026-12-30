# Validação — 0.0.56

Data: 12/11/2026, horário do usuário. Ambiente Linux, GCC/G++ 14.2; sem Xcode nem AR9287 físico.

## Base e pedido

Base 0.0.55, SHA256 `5c109cff906f13393506d4b5ea97ec27206db0bc8331a9e9f9f9c952de100c44`. Seus 274 arquivos foram conferidos byte a byte com o ZIP entregue, antes de extrair outra árvore. A base permanece preservada.

O usuário informou cerca de 2,70 Mbps de download e upload e pediu as três correções de estabilidade pendentes. O diagnóstico da 0.0.55 mostrava 54.000 kbit/s de taxa preferida TX, 1.467 ACKs/1.500 completions, 33 falhas TX, zero timeout TX, zero reset DMA, zero reciclagem de banco e uma autorização WPA2/link up em 210.157 ms. Esse registro não reproduziu as falhas auditadas nem demonstrou que elas causavam a lentidão.

## A1: RX sem DONE

`drainPassiveRX` respeita o link DMA e o descritor retido antes de inspecionar o sucessor. Uma conclusão do sucessor autoriza reler o atual. DONE que aparece na releitura segue o caminho normal. DONE que continua ausente causa descarte controlado do atual e dos possíveis continuadores até o primeiro sem MORE. Os payloads descartados não são lidos ou entregues; a montagem de fragmentos de software é invalidada, preservando chaves e contadores PN.

O descritor perdido passa pelo mesmo holdback: só é reinicializado quando o driver consome o sucessor comprovadamente concluído. A cauda nula permanece. Links estranhos, poison, leitura curta e sucessor com taxa corrupta não autorizam avançar ou resetar genericamente. `nextPassiveRXDone` considera o sucessor, para que o orçamento de drenagem não volte indefinidamente ao primeiro descritor.

O watchdog registra avanço e evidência RX. Requer causas RX com no máximo 100 ms de idade, ao menos três amostras do timer e dois segundos sem consumir descritores. Quietude ou causas TX não satisfazem o critério. O prazo é política nova desta kext; não é uma constante copiada do Linux. Ele detecta falta de progresso com evidência, não todos os travamentos possíveis em silêncio de RF.

## A2: NF pendente

A política operacional, no adaptador, acrescenta limite de 30.000 ms à carga NF cooperativa. O primitivo portátil ainda apenas informa Pending/Deferred/Complete; o chamador decide recuperação. Bootstrap mantém suas verificações estritas. Atrasos menores não invalidam IQ ou chaves. A leitura de conclusão é feita antes de avaliar o prazo, permitindo conclusão no limite sem reset indevido.

Quando a carga permanece pendente no prazo, registra duração/progresso RX, invalida IQ e aciona o coordenador. Prazos de medição NF e de espera NF antes de IQ também usam essa recuperação no perfil de estação. Erros de transporte, poison ou dados de calibração inválidos mantêm a saída fatal, sem uma permissão genérica de reset. O driver não escreve maxCCA=-50 sobre uma carga ainda pendente.

## A3: timeout TX e isolamento

`serviceStationTX` tenta parada limitada sem marcar retenção antes de avaliar a assinatura. Se essa parada comprovar ocioso, o quadro é contado como falha e a associação pode continuar. Se falhar, `requestRuntimeRecovery` executa isolamento serializado dos motores RX/TX, interrupções e BME e chama o mesmo reset comprovado usado na recuperação anterior.

O coordenador admite uma parada totalmente limpa, ou as assinaturas RX/TX exatas já suportadas. A entrada nova não apaga falhas de acesso/restauração/isolamento para fabricar elegibilidade. O relatório TX atual é separado da primeira falha histórica; somente o atual participa dos guards. As filas e registradores são relidos antes de resetar. O limite de três resets por janela de 60 segundos permanece.

Durante reset, ambos os mapeamentos ficam retidos. Só a prova física após reset libera sua reutilização. Então uma INI completa é agendada para outro callback, a geração avança e IQ/WPA2 precisam ser refeitas. O serviço anterior encerra ao perder a sessão para o reinício. Falha de prova, timer ou orçamento mantém quarentena e exige estado físico limpo. A correção de resultados tipados da fila Ethernet da 0.0.55 permanece sem mudanças.

## Referências primárias

Linux ath9k do commit `9d66f26fefacebfeed15de31c1123451a17ff119`, já usado na auditoria:

- [recv.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/recv.c): `ath_get_next_rx_buf`, releitura de DONE e descarte de sequência; `buf_hold` conserva o último descritor. A implementação adapta essa decisão à cadeia fixa e ao IODMACommand da kext.
- [calib.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/calib.c), [ar9002_calib.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/ar9002_calib.c) e [link.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/link.c): falhas de manutenção/calibração propagadas para reset, em vez de aguardar indefinidamente. A espera cooperativa de 30 segundos é decisão específica desta kext.
- O código de reset AR9002 e os guards físicos/macOS das revisões anteriores continuam sendo a base da prova; não foi adotada política de ignorar falhas ou liberar memória apenas por ter desligado BME.

## Resultados

`scripts/run-host-tests.sh`: **57 executáveis C++ e dois testes Python**, exit 0; saída em `host-tests-0.0.56.txt`. Mantém vetores CCMP/WPA2 independentes, imagens Linux TX, RF/potência, calibração, filas, repouso e recuperações anteriores.

### Novo teste `test_macos_rx_lookahead`

Executa o adaptador real contra produtor DMA que segue os links publicados, sem depender do cursor de software. O produtor retém sua última conclusão como possível dono de prefetch e recusa reinicialização prematura. Observadores distinguem payload copiado, descarte permitido e prova de sucessor para um DONE perdido.

- Memória coerente e backing indireto: 16 descritores, primeiro sem DONE, 15 sucessores concluídos. Avança 16, descarta dois e aceita 14; não para banco ou reinicia DMA. O caso antes ficava no cursor zero.
- Segue a cadeia dinâmica até o wrap 1023 → 0 e repete a perda, mantendo o último retido e publicações seguras.
- DONE atrasado aparece durante a leitura do sucessor: releitura entrega os dois quadros, sem marcar perda ou descartá-los.
- Cadeia com MORE: descarta toda a sequência possível e retoma no quadro seguinte.
- Três quadros CCMP com PN consecutivo: os dois afetados são descartados; somente o terceiro entra na pilha. Replay RX termina no PN do quadro validado; TX PN, chave e autorização permanecem.
- Cinco guards: cauda nula não é atravessada; link estranho, poison, leitura curta e taxa corrupta no sucessor não permitem consumo/publicação indevidos ou reset genérico.

### Novo teste `test_macos_runtime_recovery`

Exercita a entrada normal `servicePassiveRX`, incluindo completion TX, manutenção e watchdog:

- Timeout TX com TXE=0/pending=1/aborto restaurado sem êxito: chega ao reset, comprova filas e agenda nova INI. Antes, esse caminho encerrava em retenção permanente sem tentar reset.
- Aborto limitado que obtém ocioso: mantém associação, chaves e mapeamentos, sem reset.
- Nove casos recusados ou em quarentena: prova pós-reset falha, poison TX, BME não desliga, TXE preso, orçamento esgotado, timer falha, registrador de aborto poison, relatório histórico elegível com nova pendência não elegível e PCU sem isolamento. Nenhum libera os mapeamentos indevidamente.
- NF travada com 30 beacons válidos ao longo de 30 segundos: preserva a sessão durante a espera; no prazo executa reset comprovado. Observador recusa maxCCA=-50 antes da conclusão/reset e modela a limpeza do latch NF pelo reset físico.
- Conclusão NF observada no limite: completa sem reset, preservando chaves/link/PN. Quatro falhas de isolamento/orçamento/agendamento mantêm quarentena.
- Prazos separados de medição NF e de espera NF antes de IQ também chegam ao coordenador.
- EOL/RXOK persistentes ou RXDESC repetida sem progresso acionam recuperação. EOL isolado, silêncio e causas exclusivamente TX por cinco minutos simulados não a acionam.
- As recuperações positivas usam os mesmos dois mapeamentos, exigem nova geração de NF/IQ, mantêm porta fechada sem IQ/autorização e também cobrem repouso entre prova e INI.

### Regressões e ferramentas

- Modelo de RX contínuo anterior: duas simulações de dez minutos/58.800 quadros CCMP, produtor independente, memória coerente/indireta, NF atrasada com TX pendente e falhas DMA. Continua sem paradas/resets/queda de link no tráfego normal simulado.
- Controle de taxas e WPA2 da 0.0.55 preservados, incluindo fallback real no descritor, índice final, ACK de M4, vetores criptográficos, replay e trabalho RX/TX separado.
- Shims declarativos: `check-macos-adapter-syntax.sh` aprovado.
- MacKernelSDK real, alvo x86_64 Darwin e flags kernel: **14 unidades, zero diagnósticos**; `native-header-check-0.0.56.json`. Verificação de API/sintaxe, sem geração/link de Mach-O.
- **ASan/UBSan: 11 executáveis**, em `sanitizers-0.0.56.json`: controle de taxas, multirate Linux, adaptador multirate, WPA2, RX contínuo, RX por banco, estação, recuperação DMA, overrun e os dois novos testes. LeakSanitizer desativado devido a refcounts/destrutores incompletos do mock; não verifica concorrência PCI real.
- Projeto/plist: 14 fontes, Debug/Release, versão 0.0.56/build 56, x86_64/kext, shell/Python analisados, credenciais vazias, experimentos desligados. Controle de taxas da 0.0.55 continua habilitado por padrão. Registro em `project-check-0.0.56.json`.

## Limites

As três correções estão implementadas e cobertas por regressões locais; estabilidade física continua pendente. Os testes não reproduzem toda a ordenação PCI, atomicidade de publicação, cache/prefetch, latência de IRQ, mapeamento AppleVTD ou comportamento de RF. O watchdog exige evidência RX: não promete diagnosticar toda ausência de tráfego em um canal silencioso.

O orçamento de resets limita tentativas por janela; não é uma garantia de recuperação permanente de um defeito físico. Recuperação completa derruba temporariamente o link para refazer IQ/associação/WPA2. Isso é diferente de paradas rotineiras de banco: estas não foram reintroduzidas no tráfego normal.

Não houve build/link Xcode nem teste físico da 0.0.56. A referência de 2,70 Mbps foi informada pelo usuário para a 0.0.55; nenhum ganho foi medido aqui. HT/MCS/WMM, A-MPDU/Block ACK/reordenação, múltiplos descritores TX, criptografia por hardware, HT40, roaming, regulação completa e menu Wi-Fi nativo continuam fora deste pacote. O próximo teste deve medir velocidade e observar estabilidade sob tráfego prolongado.
