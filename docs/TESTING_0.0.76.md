# Testar as placas PCI no Sequoia

Use **Ath9kMac 0.0.76** e **Ath9k Connectivity 0.1.12**. Para comparar as quatro placas, use uma de cada vez no mesmo computador. No roteador, configure um SSID de teste em 2,4 GHz, canal fixo **1**, largura **20 MHz**, modo misto **b/g/n** e **WPA2-Personal AES** com PMF opcional. O perfil selecionado no Connectivity deve ser o desse SSID. O país é `BR` para a bancada no Brasil.

| Placa anunciada | PCI esperado | Propriedade `Ath9kFamilyDMAFormat` |
| --- | --- | --- |
| AR9285 | `168c:002b` | `legacy` |
| AR9485 | `168c:0032` | `edma` |
| AR9565 | `168c:0036` | `edma` |
| QCA9565 | `168c:0036` | `edma` |

## Compilar e carregar

Na pasta da kext, use o build Release.

```sh
sh scripts/build-macos.sh Release
```

Se a instalação usa carga manual, encerre o Connectivity antigo e descarregue a versão anterior antes de carregar o build. Isso encerra qualquer conexão ativa da Ath9k. Para carga no boot, atualize a instalação pelo fluxo usado no seu computador e reinicie.

```sh
sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac
sh scripts/load-built-kext.sh Release
kmutil showloaded | grep -i ath9kmac
```

Confirme a versão 0.0.76. Os IDs novos já estão habilitados em `Ath9kMultiFamilyStation` no plist. Na pasta separada do app, compile e abra a 0.1.12.

```sh
sh scripts/build-app.sh Release
open "build/Release/Ath9k Connectivity.app"
```

## Medir cada placa

1. Clique em **Buscar redes**. Aguarde a conclusão e confirme SSID, BSSID e canal. A primeira confirmação de RX é um beacon e o aumento de `Ath9kFamilyRXDescriptors`.
2. Selecione o SSID WPA2 de teste, informe a senha e clique em **Conectar**. Confira `Ath9kFamilyCalibrationReady=Yes`, `Ath9kStationLink=Yes` e IPv4 no app. Caso o serviço ainda esteja sem DHCP, rode `sh scripts/activate-network.sh` na pasta da kext.
3. Faça ping ao IP do roteador pelo `enX` da Ath9k. Para conferir F9, use uma transferência de outro computador da LAN e compare `Ipkts` e `Ibytes` na linha `<Link#…>` do `netstat` antes e depois. Substitua `en4` pelo nome que o app mostrar.
4. Desconecte e reconecte três vezes. Entre os ciclos, confira `Ath9kDisconnectTXStatus` e BME desligado. Com uma conexão ativa, teste um repouso e confirme nova associação ou o erro de retorno.

```sh
ipconfig getifaddr en4
netstat -ibn -I en4
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-076-teste.txt"
```

Se o driver aparecer em `kmutil` e a interface estiver ausente, veja se o PCI admitiu a revisão e se o HAL conseguiu validar EEPROM e chegar ao estado ocioso. O perfil experimental publica também o último registrador de falha. Em falha de `start()`, que remove o serviço do IORegistry, recolha as mensagens do kernel.

```sh
log show --last 10m --predicate 'process == "kernel" AND eventMessage CONTAINS[c] "Ath9kMac"' --style compact
```

A pessoa que compara com a AR9287 PCIe pode repetir os ensaios dela com [o roteiro anterior](TESTING_0.0.75.md). Para isolar uma incompatibilidade de uma família nova, a cópia de desenvolvimento pode desativar `Ath9kExperimentalMultiFamily` e ativar `Ath9kEnableReadOnlyProbe` para obter o diagnóstico com DMA desativado.
