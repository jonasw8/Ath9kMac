# Diagnóstico recebido — falha RX na 0.0.70

Análise dos arquivos `ath9k-radio-erro.txt` e `ath9k-controle-erro.txt`. Nenhuma senha, chave ou identificação dos outros APs foi incorporada a este relatório.

| Evidência da coleta | Interpretação |
| --- | --- |
| DriverVersion 0.0.70 / build 70 | A coleta foi feita na versão anterior à correção TX 0.0.71 |
| PassiveRXFailureOperation `descriptor-done-regressed` | Status observado como DONE, mas imagem copiada sem DONE |
| PassiveRXStatus `rx-descriptor-peek-failed` / FailureStage `mask-after-acknowledge` | A falha apareceu na leitura de prontidão após o drain de RX |
| PassiveRXFailedOffset 12 / CleanupFailedOffset 12 | `0x000c` é o marcador usado pelo adaptador para falhas de transferência de descritor; não comprova que uma leitura MMIO nesse registrador falhou |
| StationTXStopVerified Yes; TXStopFailures 0; LastEnabled 0; LastPending 0 | Não houve falha de parada TX nem a assinatura pending=1 tratada na 0.0.71 |
| StopCommand 36 (`0x24`), StopDMAStatus 164288 (`0x281c0`), StopDMAIdle No | A parada encontrou RXE ainda ativo e a assinatura RX DMA `0x1c0` |
| StopIRQVerified/StopBusMasterOff/StopPCUIdle Yes; DMAStopVerified No | Isolamento parcial não é prova de DMA ociosa |
| BuffersRetainedForSafety Yes; RecoveryState `runtime-stopped-power-cycle-required` | Os mapeamentos foram mantidos; a próxima conexão foi recusada |
| RXDMAResetAttempts 4 / Quiescences 4 / ProofVerified Yes; ControlDMAResetAttempts/Proofs 3 | Histórico de recuperações anteriores; não autoriza ignorar a falha atual |
| RXDMARuntimeRecoveryRequests 0 | A falha de leitura encerrou RX diretamente, sem solicitar recuperação normal de tráfego |
| PassiveRXFrames 122585; DescriptorsConsumed 146275; ElapsedMs 3937025 | O rádio havia recebido tráfego; o intervalo da sessão RX registrado é de aproximadamente 65 min 37 s |
| CRCErrors 23690; CorruptDescriptors/SyncErrors 0 | Há erros FCS acumulados. Esta coleta não estabelece que eles causaram a inconsistência das leituras |
| ProgrammedWidth/NegotiatedWidth 20; HardwareCCMPTXRequested No; ExternalSMEActive No | A ocorrência não depende de HT40, CCMP TX por hardware ou autenticador externo |

## Relação com o código

`servicePassiveRX` drena o orçamento e chama `nextPassiveRXDone` para decidir a continuação. Entre o peek inicial e `readRXDescriptor`, o DMA pode apresentar uma conclusão. O leitor antigo conferia o status e depois adquiria a imagem, porém encerrava a sessão na primeira ausência de DONE nessa imagem. A política de barreiras e aquisição é necessária; transformar uma única divergência em falha permanente era excessivamente rígido.

A 0.0.72 relê o mesmo descritor com limite fixo, mantendo o requisito de uma imagem com DONE. Um status que volte a InProgress não autoriza payload, avanço ou reposição sem as provas do caminho existente. Três imagens contraditórias, poison ou transferência curta permanecem fatais. A parada continua preservando a falha inicial e retendo buffers se RX não parar.

Há também uma corrida de prontidão: o descritor atual pode ficar pronto depois do primeiro peek. Nesse caso, aguardar o sucessor retardava o serviço sem necessidade. A revisão retorna pronto quando a aquisição válida do atual comprova a conclusão, inclusive para a cauda sem sucessor.

## Limite da conclusão

A sequência que produz a falha foi reproduzida em host e a política de tratamento foi corrigida. A causa física da divergência de status/imagem não foi determinada. O teste novo modela essas leituras; não mede o DMA do Mac. Os contadores novos permitem distinguir uma recuperação transitória de uma inconsistência persistente na próxima coleta física.
