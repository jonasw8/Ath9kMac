# TX — medir o intervalo entre lotes

Esta revisão altera somente o serviço de reserva de conclusão TX e sua instrumentação. IRQ continua ativo. O timer rápido não executa a drenagem RX nem a manutenção de RF, não muda o rate control e não estende cadeias em andamento.

## Primeiro teste: configuração padrão

Na pasta que contém `Ath9kMac.xcodeproj`:

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --country BR --power-dbm 10 --wpa2
sh scripts/build-macos.sh
```

O ZIP novo traz `Ath9kTXCompletionPollMs=1`. O configurador preserva esse campo; também preserva um valor 0 escolhido depois para comparação.

Depois de descarregar a versão anterior:

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.64-inicial.txt" 2>&1
```

Confirme versão/build 0.0.64/64, `TXCompletionPollMs=1`, timer attached, associação/WPA2/HT20 e ausência de falhas. `TXCompletionTimerArmed` pode ser No quando a fila está vazia; isso é esperado. Mantenha canal 1/20 MHz, mesma posição e servidor de teste. Teste estabilidade e download/upload; não altere potência e polling simultaneamente.

## Capturas por teste

Para cada sentido, use um par exclusivo. Exemplo de upload:

```sh
python3 scripts/tx-performance.py capture "$HOME/Desktop/ath9k-64-upload-antes.json"
# Execute somente o ensaio desejado neste intervalo.
python3 scripts/tx-performance.py capture "$HOME/Desktop/ath9k-64-upload-depois.json"
python3 scripts/tx-performance.py compare "$HOME/Desktop/ath9k-64-upload-antes.json" "$HOME/Desktop/ath9k-64-upload-depois.json" > "$HOME/Desktop/ath9k-64-upload-delta.json"
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.64-pos-teste.txt" 2>&1
```

O upload pode ser o teste já usado pelo usuário. Se houver iperf3 e um servidor local, use `iperf3 -c IP_DO_SERVIDOR -t 30` para upload e, em outro par, `iperf3 -c IP_DO_SERVIDOR -t 30 -R` para download. A média por bytes entre capturas inclui o intervalo total dos comandos e não substitui a velocidade relatada pelo ensaio.

Se o link cair, a captura de desempenho pode recusar a sessão. Colete imediatamente com `collect-rf-diagnostics.sh`, antes de recarregar, para preservar a falha. Reset/reconexão/mudança de configuração invalida um par de deltas.

## Comparação controlada do timer

Se necessário, compare o modo anterior de reserva com o novo na própria 0.0.64. Para desativar apenas o timer adicional:

```sh
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:AR9287:Ath9kTXCompletionPollMs 0' Ath9kMac/Info.plist
sh scripts/build-macos.sh
```

Descarregue a cópia anterior e carregue o novo build antes de testar. O modo 0 mantém IRQ e watchdog compartilhado RX/TX, normalmente de 20 ms. Para voltar ao padrão:

```sh
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:AR9287:Ath9kTXCompletionPollMs 1' Ath9kMac/Info.plist
sh scripts/build-macos.sh
```

Recarregue novamente. Use nomes de arquivos diferentes para cada modo e ensaio. Compare resultados repetidos e os deltas de cada teste; não subtraia uma sessão 0 da sessão 1 nem misture os dois modos num par. Potência permanece em 10 dBm nos dois.

## Interpretar a instrumentação

| Campo | Unidade e significado |
| --- | --- |
| TXCompletionMPDUsDirect | MPDUs coletados por chamada direta de serviço, normalmente a saída de rede. |
| TXCompletionMPDUsRXIRQ | MPDUs coletados durante o serviço de IRQ. |
| TXCompletionMPDUsRXTimer | MPDUs coletados pelo timer compartilhado RX/manutenção. |
| TXCompletionMPDUsTXTimer | MPDUs coletados pelo timer TX adicional. |
| TXCompletionStatuses* | Mesmas origens, contando uma conclusão por agregado ou quadro isolado. Não multiplica um agregado pelos seus MPDUs. |
| TXObservedBatches | Lotes totalmente coletados com timestamp de submissão válido. |
| TXBatchObservedTotalUs | Soma do tempo entre submissão e coleta desses lotes, incluindo transmissão, retries e atraso de serviço. Não isola o tempo depois de DONE. |
| TXBatchObservedMaxUs | Maior tempo observado de submissão até coleta; gauge histórico. |
| TXCompletionTimerCalls/Arms | Callbacks executados e timeouts programados; não são busy loops. |
| TXCompletionTimerNoProgress | Callback sem novos MPDUs concluídos; pode ser uma transmissão ainda em andamento. Não equivale a falha. |
| TXCompletionTimerIgnored | Callback cancelado ou sem estado operacional elegível, sem serviço de hardware. |
| TXCompletionTimerMaxLatenessMs | Maior atraso de execução em relação ao prazo aproximado solicitado; gauge histórico, sem promessa de tempo real. |
| TXCompletionTimerTotalUs/MaxUs | Tempo de execução do callback. Não é uma medida global de CPU. |
| TXCompletionTimerFailures | Falha de preparação/agendamento que entrou no caminho normal de parada; examine os motivos específicos e a prova de DMA. |
| tx_submit_to_harvest_mean_us no relatório | Delta de TXBatchObservedTotalUs dividido pelo delta de TXObservedBatches. |
| tx_fast_timer_mpdu_fraction no relatório | Fração dos MPDUs concluídos no intervalo coletada pelo timer TX. Participação não prova causalidade por si só. |

Os tempos do novo callback são publicados separadamente de `WorkServiceTotalUs`, que mede o serviço RX/manutenção. Há outros tempos aninhados; não some todos como uso global de CPU. Um reset não autoriza reutilizar mapeamentos sem prova; a política de retenção de RX/TX continua ativa.

## Relação com o Linux

O snapshot ath9k já adotado usa a conclusão por IRQ/tasklet em `ath_tx_tasklet`/`ath_tx_processq` e seu scheduler próprio. Esta implementação mantém lotes imutáveis e acrescenta uma verificação de reserva por timer; não passa a implementar o encadeamento/scheduler completo do Linux. Fonte: [xmit.c](https://github.com/torvalds/linux/blob/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath/ath9k/xmit.c).

O caso de teste sem RX/IRQ demonstra a diferença entre os caminhos de reserva. No log físico anterior não existia a classificação por origem, portanto a hipótese de atraso ainda precisa do ensaio no Mac. Se o upload continuar próximo de 3 Mbps, use os novos dados antes de alterar MRR/Minstrel, agregação ou encadeamento ativo.
