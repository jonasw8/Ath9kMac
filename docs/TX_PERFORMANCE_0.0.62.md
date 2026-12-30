# Ensaio de TX — 0.0.62

Compare 10 e 20 dBm solicitados usando a mesma 0.0.62, o mesmo computador, BSSID, canal 1, banda de 20 MHz, posição e servidor. HT20 fica habilitado nos dois casos; não use `--legacy` neste ensaio. FTRIG já começa em 512 bytes em ambos. Uma comparação direta com a 0.0.60 também envolve a integração regulatória da 0.0.61, portanto não isola apenas FIFO.

## Preparação e primeiro pedido: 10 dBm

Na pasta que contém `Ath9kMac.xcodeproj`:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --country BR --power-dbm 10 --wpa2
sh scripts/build-macos.sh
```

Com a versão anterior descarregada e o hardware em estado limpo:

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.62-10dbm-inicial.txt" 2>&1
```

Confirme versão 0.0.62, link autorizado, HT20 ativo e ausência de falha regulatória. A placa real tem EEPROM 0x809c/CN; com BR espera-se o grupo CTL ETSI=48. Se aparecer `eeprom-country-ctl-missing`, interrompa o ensaio e envie o diagnóstico; não force SD_NO_CTL ou outro grupo para contornar o bloqueio. A seleção regulatória ainda não foi confirmada neste hardware.

Para upload, capture os contadores antes, faça o teste e capture depois:

```sh
python3 scripts/tx-performance.py capture "$HOME/Desktop/ath9k-10dbm-upload-antes.json"
# Execute agora somente o teste de upload.
python3 scripts/tx-performance.py capture "$HOME/Desktop/ath9k-10dbm-upload-depois.json"
python3 scripts/tx-performance.py compare "$HOME/Desktop/ath9k-10dbm-upload-antes.json" "$HOME/Desktop/ath9k-10dbm-upload-depois.json" > "$HOME/Desktop/ath9k-10dbm-upload-delta.json"
```

Use outro par de arquivos para download. Evite tráfego paralelo. Os deltas medem todo o intervalo entre capturas, inclusive o tempo dos comandos; a média de bytes do driver não substitui o throughput relatado pelo teste.

Se houver um servidor iperf3 na rede local, o comando no servidor é `iperf3 -s`. No Mac, substituindo o endereço pelo desse servidor:

```sh
iperf3 -c IP_DO_SERVIDOR -t 30
iperf3 -c IP_DO_SERVIDOR -t 30 -R
```

O primeiro é upload; `-R` é download. Faça uma captura antes/depois de cada comando, não um único par que misture os dois sentidos. O roteador só serve como destino se estiver realmente executando o servidor iperf3.

## Segundo pedido: 20 dBm

Reconfigure e recompile:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --country BR --power-dbm 20 --wpa2
sh scripts/build-macos.sh
sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac
```

Só carregue a nova cópia depois de descarregar a anterior. Se a parada falhar ou houver buffers retidos/estado incerto, faça o desligamento completo já usado nos testes. Para comparar estados iniciais, use o mesmo procedimento de desligamento nos dois pedidos.

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.62-20dbm-inicial.txt" 2>&1
```

Repita upload e download com nomes `ath9k-20dbm-...`. Nunca compare o endpoint inicial de 10 dBm com o final de 20 dBm: são duas sessões e duas configurações diferentes. Para voltar ao padrão, use novamente `--power-dbm 10`, recompile e recarregue.

## Como ler os resultados

| Informação | Interpretação |
| --- | --- |
| `PowerRequestedTwiceDb` | Pedido total: 20 para 10 dBm, 40 para 20 dBm. |
| `RegulatoryEIRPTwiceDb` | Pedido limitado pela interseção país/EEPROM. Não é potência medida no ar. |
| `AppliedPowerLimitTwiceDb` | Limite por cadeia depois de correção de antena/duas cadeias. |
| `PowerRate*TwiceDb` / `PowerMCS*TwiceDb` | Valores por taxa após CTL/targets; podem ficar abaixo do pedido mesmo com `--power-dbm 20`. |
| `TXFIFOTriggerLevel` / `TXFIFOTriggerBytes` | Inicial 8 / 512; pode crescer com underruns, até 63 / 4032. |
| `TXFIFOUnderrunCompletions` | Conclusões com pelo menos um flag elegível; não multiplica o valor pelo tamanho do agregado. |
| `TXFIFOUnderruns`, `TXDataUnderruns`, `TXDelimiterUnderruns` | Flags separados; a soma pode exceder o número de conclusões com underrun. |
| `TXFIFOTriggerPendingIncrements` | Ajustes aguardando prova de fila ociosa. |
| `TXFIFOFailures` | Falha de acesso/configuração/readback; não é evidência de enlace RF ruim. |
| `TXMCS*Attempts/ACKs/FailedPackets/TransportErrors` | Deltas por MCS; tentativas de hardware estimadas, não airtime medido nem perda IP. |
| `TXMCS*FinalMPDUs` | Distribuição das tentativas de MPDU pelo MCS da série final. Inclui repetições de software do mesmo MPDU. |
| `TXDataLastFinalRateRaw` | Última taxa final de dados, sem ser sobrescrita por gerenciamento/EAPOL; 0x80–0x8f significa MCS0–15. É um gauge do endpoint. |
| `HTTXSubframes / HTTXAggregates` | Razão dos deltas: MPDUs por agregado submetido, não razão dos totais históricos. |
| `HTTXPartialBA` / `HTTXMissingBA` | PartialBA inclui MissingBA; os percentuais não devem ser somados. |
| `HTTXRetried` | MPDUs reenfileirados pelo software, mantendo ciphertext/PN/seq. |
| `StationTXFinalSeries*` / `StationTXRetryEstimate` | Contagem histórica ponderada por MPDU; preservada por compatibilidade. |
| `TXStatusFinalSeries*` / `TXStatusRetryEstimate` | Uma conclusão por agregado/quadro isolado, sem multiplicação pelo número de MPDUs. |
| `FrontendRXBSDPackets/Bytes` | Estatísticas retornadas pelo BSD. F09 permanece aberto se continuarem zeradas. Não há incremento artificial para esconder a diferença. |

Se o upload melhorar com 20 dBm e os limites efetivos por taxa realmente aumentarem, isso sustenta uma limitação por potência. Se os pedidos tiverem o mesmo limite efetivo, o ensaio não variou a potência de fato. Underruns só passam a ser hipótese sustentada por este teste se os deltas específicos aumentarem. Se continuarem zerados e o upload ruim, examine distribuição de MCS, BA/retries, tamanho de agregado e ocupação da fila; isso não prova por si só qual é a causa.

Os aproximadamente 7 dBm calculados para o pedido antigo são por cadeia; ganho de duas cadeias/antena participa da EIRP total. Não foi medida uma diferença de 8–10 dB frente ao Linux. Tempos dos callbacks/CCMP também não equivalem a uma medição global de uso de CPU. ACK TCP passa pelo caminho de dados; respostas MAC ACK/BA podem ser geradas pelo PCU e não devem ser tratadas automaticamente como descritores da fila de software.

## Referência verificada

Snapshot Linux ath9k `9d66f26fefacebfeed15de31c1123451a17ff119`. Valores conferidos em `hw.c` (defaults, limite e set_dma), `mac.c` (updatetxtriglevel), `reg.h`/`mac.h` (máscaras/unidades/status) e `ar9002_mac.c` (flags por conclusão). O Linux ajusta com interrupções temporariamente bloqueadas; esta implementação serializa pelo workloop e espera QCU0 ociosa antes de programar. ADC DC offset consta do AR9287 no Linux, com ADC gain excluído; permanece pendente aqui.

- [hw.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/hw.c)
- [mac.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/mac.c)
- [ar9002_mac.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/ar9002_mac.c)
- [ar9002_calib.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/ar9002_calib.c)
