# Queda da 0.0.62 — análise e teste da 0.0.63

Entrada: `ath9k-0.0.62-queda.txt`, SHA-256 `0701c7930786ec3fad368bb2c320589334d4f73b622c4c2c2d9484f87617266f`. O arquivo reenviado com sufixo `(1)` tem os mesmos bytes. A coleta contém duas amostras separadas pelo procedimento de dez segundos, com todos os 983 campos Ath9k idênticos.

| Campo | Valor observado | Significado |
| --- | --- | --- |
| Driver | 0.0.62/build 62 | A nova revisão foi carregada. |
| PassiveRXStatus | station-tx-service-failed | O serviço interrompeu RX/TX, não apenas o link. |
| StationLastTXFailure | ht-aggregate-completion-invalid | Parou no validador do último descritor do agregado. |
| PassiveRXActive / SecurityStatus | No / stopped | Confirma o desligamento do caminho de tráfego. |
| PassiveRXElapsedMs | 26945, sem avanço | Aproximadamente 27 segundos de atividade RX antes da parada. |
| WorkServiceCalls | 5644, sem avanço | O serviço/timer não continuou processando entre as amostras. |
| TXSubmitted / TXCompleted / ACKed / Failed | 3525 / 3523 / 3112 / 413 | Inclui tentativas/retries; duas pendentes entram nas falhas ao descartar o lote na parada. Não equivale a perda de pacotes IP. |
| HTTXAggregates / Subframes | 529 / 2226 | HT/agregação funcionaram antes da falha. |
| MissingBA / PartialBA / Retried | 37 / 89 / 252 | Há perdas/retries anteriores, sem prova de que sejam a condição que disparou o último validador. |
| TXFIFOFailures / underruns / ajustes | 0 / 0 / 0 | Não há evidência de falha do novo ajuste FIFO nesta coleta. |
| TXFIFOConfigRaw | 131205 = 0x00020085 | FTRIG=8 (512 bytes), DMA=128 bytes. |
| TXTimeouts / runtime recovery / reset attempts | 0 / 0 / 0 | A falha de validação não chamou a recuperação antiga. |
| DMAStopVerified / TXStopVerified / BuffersRetained | Yes / Yes / No | RX/TX pararam com prova de segurança. |
| PowerRequestedTwiceDb / AppliedPowerLimitTwiceDb | 20 / 14 | Pedido de 10 dBm total, limite de 7 dBm por cadeia antes dos demais alvos/CTL. Não foi um ensaio de pedido de 20 dBm. |
| RegulatoryStatus / PowerCfgCTL | country-eeprom-intersection-ready / 48 | Seleção regulatória aceita para este perfil/canal e CTL ETSI da EEPROM. Não valida automaticamente outros canais. |
| RecoveryState | passive-rx-capture-in-progress | Rótulo antigo ficou desatualizado após a parada; corrigido na 0.0.63. |

## Limite da conclusão

Na 0.0.62, uma única condição agrupava `!done`, poison, TID não zero, plano vazio e série final fora do plano. `publishStationTXFailure` copiava o slot 0 do endereço CPU. Em agregação, a conclusão é do último descritor; os status do primeiro podem ser zero, como nesta coleta. Não é possível decidir entre TID, série final e consistência da leitura usando esses dez zeros.

O Linux documenta que o hardware pode reportar um TID diferente no status de transmissão. `ath_tx_complete_aggr` só confere TID quando existe BA; BA de outro TID perde validade e seus subframes são retransmitidos. Nosso validador fatal para qualquer `completion.tid` era uma divergência concreta. A 0.0.63 corrige-a sem relaxar DONE, ociosidade ou propriedade DMA.

O reproducer comparativo em `ht-completion-regression-0.0.63.json` executa o serviço pai dos dois adaptadores com a mesma conclusão sem BA/TID=7. A base 0.0.62 para com a mensagem observada e a revisão continua com link/chaves ativos. A validação inclui também BA explicitamente de outro TID, que nunca pode reconhecer os MPDUs locais.

Referência conferida: [Linux xmit.c, ath_tx_complete_aggr](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/xmit.c), snapshot `9d66f26fefacebfeed15de31c1123451a17ff119` já usado pelo projeto. `ar9002_mac.c`/`mac.h` continuam definindo o formato; esta revisão altera o consumo/diagnóstico do status, não os descritores publicados.

## Testar estabilidade mantendo o pedido de 10 dBm

Na pasta nova, configure o mesmo perfil:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --country BR --power-dbm 10 --wpa2
sh scripts/build-macos.sh
sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac
```

Carregue somente depois da versão anterior descarregar:

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.63-inicial.txt" 2>&1
```

Mantenha canal 1/20 MHz e use a conexão por pelo menos cinco minutos antes de comparar velocidade. Depois:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.63-apos-5min.txt" 2>&1
```

Se cair antes, colete imediatamente, sem recarregar primeiro. Se surgir retenção de buffers, falha de reset/prova ou estado incerto, faça o desligamento completo usado nos testes. A 0.0.63 continua recusando reuso de DMA sem prova.

## Campos para a próxima leitura

- `HTTXWrongTID`: BA presente, mas pertencente a outro TID; descartado e retransmitido.
- `HTTXNoBATIDIgnored`: bits TID não zero em conclusão sem BA; esses bits não têm autoridade.
- `HTTXFeedbackDiscarded`: conclusões não confiáveis para aprendizado RF.
- `HTTXInvalidFinalSeries`: série final fora do plano; deve acompanhar a recuperação limitada, sem indexação indevida.
- `HTTXLastCompletionStatus0…9`, `Slot`, `PlanUsed` e `ResetGeneration`: última imagem HT lida integralmente. Isso não significa que a imagem passou na validação.
- `StationTXFailureSlot/DescriptorDMA/Status0…9/RateIndex/TID/BA/PlanUsed/PlanRate*/PlanTries*`: imagem da falha específica via mapeamento DMA. `DescriptorValid` significa leitura integral; `Done`/`Corrupt` descrevem a decodificação.
- `RXDMARuntimeRecoveryReason`, contadores/provas de reset, retenção de buffers e nova geração IQ: permitem verificar a recuperação quando necessária.

F09 e os demais blocos F12/F14/F13 continuam separados deste conserto. Não foi alterada a potência padrão, FTRIG inicial, rate control, encadeamento ativo, tamanho de janela BA ou calibração periódica para tentar mascarar a queda.
