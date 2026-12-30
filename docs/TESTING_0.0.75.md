# Testar Ath9kMac 0.0.75 no Sequoia

Use a kext **0.0.75** e **Ath9k Connectivity 0.1.11**. Comece na AR9287 PCIe em **WPA2-Personal com CCMP, canal 1 e largura de 20 MHz**. Essa combinação permite medir desconexão e F9 enquanto o WPA3 exclusivo continua pendente.

## 1. Compilar e carregar

Na pasta que contém `Ath9kMac.xcodeproj`:

```sh
sh scripts/build-macos.sh Release
kmutil showloaded | grep -i ath9kmac
```

Encerre o Connectivity antigo. Se estiver usando carga manual e houver uma versão anterior carregada, descarregue-a pelo identificador antes de carregar a nova. Isso interrompe a rede desta placa. Se a sua instalação carrega a kext no boot, use o fluxo de atualização dessa instalação e confirme a versão após reiniciar.

```sh
sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac
sh scripts/load-built-kext.sh Release
kmutil showloaded | grep -i ath9kmac
```

Confirme `(0.0.75)`. Na pasta separada do Connectivity:

```sh
sh scripts/build-app.sh Release
open "build/Release/Ath9k Connectivity.app"
```

Conecte à rede de teste e confira IPv4. Os exemplos abaixo usam `en4`. Substitua pelo `enX` da Ath9k se ele mudar.

```sh
ipconfig getifaddr en4
```

## 2. Desconectar e reconectar

Clique em **Desconectar** com o link ativo, confira o estado e reconecte sem recarregar a kext. Repita três vezes. Faça um ciclo com o autenticador externo em um AP WPA2 com PMF para conferir a saída protegida. Ensaie também durante uma busca em segundo plano.

```sh
ioreg -r -l -c Ath9kPCIDevice | grep -E 'Ath9k(Disconnect|StationLink|ControlPhase|RecoveryState|DMABusMasterEnabled)'
```

`Ath9kDisconnectTXStatus` indica `acked`, `no-ack` ou `deadline` para a tentativa no ar. `local-only` indica saída sem TX, por exemplo durante uma visita fora do canal. O driver deve finalizar a parada de DMA e permitir uma nova conexão. A chave `Ath9kDisconnectTXProtected` mostra se o quadro enfileirado usou PMF.

## 3. Medir F9

Com o link ativo, inicie a coleta e receba tráfego pela Ath9k durante 20 segundos. Uma transferência de outro computador da LAN evita depender da velocidade da internet.

```sh
python3 scripts/collect-rx-accounting.py --interface en4 --seconds 20 --output "$HOME/Desktop/ath9k-f9-075.json"
netstat -ibn -I en4
```

Procure `bsd-rx-avancou`, com deltas positivos de `Ath9kFrontendRXSubmitted`, `rx_packets` e `rx_bytes`. Se o relatório mostrar handoff crescente e RX BSD zerado, compare outro build com `Ath9kNativeRXImmediate=true` na personalidade `AR9287`. Mantenha `Ath9kNativeRX=true` nesse ensaio. O terceiro caminho usa `Ath9kNativeRX=false` para testar deltas explícitos em `ifnet_input`. Recompile, recarregue e faça uma coleta completa para cada modo.

## 4. Conferir recursos avançados

| Ensaio | O que medir |
| --- | --- |
| CSA | Conecte um AP WPA2 com a opção **Usar autenticador externo e roaming automático**. Use um AP de teste que envie CSA ao mudar para outro canal permitido. Confira `Ath9kChannelSwitchStatus=complete`, novo canal, mesmo BSSID e continuidade do IP. Meça o intervalo sem resposta de ping. |
| Retirada da extensão HT40 | Em AP que negocie HT40, desative a extensão. Confira largura programada de 20 MHz e o estado da mesma sessão externa. |
| Busca durante tráfego | Mantenha ping ao gateway. Faça uma busca em segundo plano e confira retorno ao canal de serviço. Se PM=1 ficar sem ACK, o log mostra `enter-unconfirmed-returning` enquanto tenta PM=0. |
| CCMP, roaming e repouso | Compare RX/TX por hardware em WPA2, troque entre dois APs de teste do mesmo domínio FT e faça um ciclo de sono/retorno. Registre a mudança de BSSID, o IP e o estado do rádio. |

```sh
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-075-controle.txt"
```

## 5. Identificar outra placa

Para uma placa dos IDs da [matriz](../LINUX_PARITY.md), habilite o diagnóstico na cópia de desenvolvimento antes de compilar:

```sh
/usr/libexec/PlistBuddy -c 'Set :IOKitPersonalities:Ath9kReadOnlyProbe:Ath9kEnableReadOnlyProbe true' Ath9kMac/Info.plist
sh scripts/build-macos.sh Release
```

Depois de carregar a revisão, confirme família, SREV e resultado da leitura.

```sh
ioreg -r -l -c Ath9kPCIProbe | grep -E 'Ath9kProbe'
```

A personalidade de rede experimental aplica-se apenas ao **168c:002d**. Para testar essa placa, habilite `IOKitPersonalities:AR9287PCI:Ath9kExperimentalAR9287PCI` na cópia de desenvolvimento. Confirme primeiro EEPROM válida e publicação do `enX`. Em seguida verifique beacons, IRQ por linha, IQ, associação WPA2 e parada de DMA. A personalidade padrão de 168c:002e pode ser usada com os valores originais do plist.
