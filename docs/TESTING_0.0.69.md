# Testes no Mac — Ath9kMac 0.0.69 + Connectivity 0.1.4

Os ZIPs contêm fontes/projetos completos separados. Ambiente de validação desta revisão é Linux; build/link/carga e rádio real precisam ser verificados no Mac.

## Primeiro ciclo

Mantenha canal 1/20 MHz do AP e potência atual. No primeiro ensaio deixe **Economizar energia** e **Agregar quadros pequenos** desligados. Na pasta da kext:

```sh
sh scripts/build-macos.sh
sh scripts/load-built-kext.sh
kmutil showloaded | grep -i ath9k
```

Confirme 0.0.69 sem cópia anterior carregada. Na pasta Connectivity:

```sh
sh scripts/build-app.sh
open "build/Release/Ath9k Connectivity.app"
```

Selecione BR, faça busca e conecte em JONAS. Confirme associação, IP/DHCP e navegação separadamente. Mantenha tráfego por dez minutos; faça três desconexões/reconexões e três buscas/cancelamentos. A busca **ainda interrompe a associação** e retorna com novo handshake.

## Scan ativo e passivo

A busca do app transmite probes apenas quando a kext anuncia a capacidade e o rádio permite TX. Para comparar pelo CLI (compilado no projeto Connectivity):

```sh
sh scripts/build-cli.sh
./build/Release/ath9kctl scan --country BR --wait
./build/Release/ath9kctl scan --country BR --passive --wait
./build/Release/ath9kctl scan --country BR --ssid "JONAS" --wait
```

Observe `Ath9kScanActiveTX`, `Ath9kScanProbes` e `Ath9kScanProbeDeferrals`. Um canal sem IQ atual permanece passivo; contador zero de probes não prova que o código está ausente. Para SSID oculto use probe dirigido pelo CLI; o app também mantém entrada manual de SSID/BSSID/canal. Não remova bloqueio NO-IR ou de IQ para forçar o teste.

## A-MSDU, SMPS e BA

Depois do primeiro ciclo estável, desconecte e marque **Agregar quadros pequenos (experimental)**; reconecte em HT20 e gere tráfego de pequenos pacotes na LAN. Observe:

```sh
ioreg -r -l -c Ath9kPCIDevice | grep -E 'Ath9k(TXAMSDU|PeerSMPS|BAExpiredTX|BAExpiredRX|TXBA|RXBA)'
```

Os contadores `Ath9kTXAMSDUFrames` e `Ath9kTXAMSDUMSDUs` devem subir quando houver MSDUs compatíveis simultaneamente na fila. Pacotes grandes, falta de acúmulo, legacy e EAPOL não são compostos. Uma opção habilitada não garante que existiu tráfego elegível. Desmarque/reconecte para comparação. A-MSDU não é promessa de velocidade.

SMPS e timeouts BA dependem do AP anunciar/enviar os controles. Um AP com SMPS desabilitado/timeout BA zero não deve produzir transições ou expirações. Os testes de host exercitam os outros ramos; não altere o AP principal apenas para fabricar uma expiração.

## RX/BSD — F9

O padrão agora é `Ath9kNativeRX=true`, fila IONetworkInterface. Com tráfego durante 15 segundos:

```sh
python3 scripts/collect-rx-accounting.py --interface en4 --seconds 15 --output ath9k-0.0.69-rx.json
netstat -ibn -I en4
```

Use o enX real, se tiver mudado. O JSON inclui `delivery_mode`, contadores de handoff/IONetwork/ifnet_stat/netstat e identidade/geração. **InputErrnoValid=false** no modo nativo: flush conta pacotes, não retorna errno BSD. Não interpretar `LastInputErrno=0` como prova de aceitação IP nesse modo. F9 só fecha após observar RX BSD/netstat na nova coleta.

Se for necessário comparar os backends, na fonte da kext:

```sh
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:AR9287:Ath9kNativeRX false' Ath9kMac/Info.plist
sh scripts/build-macos.sh
```

Recarregue pelo fluxo habitual antes de coletar. `true` restaura o novo padrão. Esta configuração é de diagnóstico do frontend; não muda RF/potência. Não misture intervalos de versões/backends.

## Regressões anteriores

Teste rekey PTK/GTK, dez ciclos de repouso/retomada, app aberto durante recarga da kext, Forget/Keychain, busca nos canais permitidos e CSA com AP de teste. Power save continua experimental e deve ser testado separadamente após estabilidade. Nenhum novo canal ou bit de potência é necessário para este roteiro.

Colete o primeiro erro antes de reiniciar:

```sh
sh scripts/collect-control-diagnostics.sh > ath9k-0.0.69-controle.txt
sh scripts/collect-rf-diagnostics.sh > ath9k-0.0.69-radio.txt
```

Se o driver declarar DMA incerto/power cycle necessário, preserve os logs e faça desligamento completo antes de outro ensaio. Não libere buffers retidos manualmente.
