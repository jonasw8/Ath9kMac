# Teste no macOS Sequoia com AR9287

Use os fontes de Ath9kMac 0.0.74 e Ath9k Connectivity 0.1.10 em pastas separadas. Os comandos abaixo partem da pasta que contém o respectivo projeto Xcode.

## 1. Compilar e confirmar a versão carregada

Encerre o Connectivity anterior. Na pasta da kext, compile a revisão e confira a versão em uso.

```sh
sh scripts/build-macos.sh Release
kmutil showloaded | grep -i ath9kmac
```

Se houver uma versão anterior carregada e ela puder ser descarregada, use `sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac`. Descarregar interrompe a conexão deste adaptador. Se ele carregar pelo boot, substitua a cópia pelo método que usou para instalá-la e reinicie. Para carga manual, use o bundle validado pelo script.

```sh
sh scripts/load-built-kext.sh Release
kmutil showloaded | grep -i ath9kmac
```

A saída deve conter `(0.0.74)`. Na pasta do app, compile e abra a versão correspondente.

```sh
sh scripts/build-app.sh Release
open "build/Release/Ath9k Connectivity.app"
```

## 2. Começar pelo ZTE

Mantenha o canal 1 e os 20 MHz já configurados. No app, selecione BR, busque a rede WPA3 exclusiva e conecte com as opções de hardware no padrão. Anote se houve associação, se o link ativou e se o macOS obteve IPv4. Na máquina em que o adaptador é en4, confira o endereço com `ipconfig getifaddr en4`.

Na pasta da kext e na pasta do app, respectivamente, colete os dados da mesma tentativa.

```sh
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-074-controle.txt"
```

```sh
sh scripts/collect-auth-diagnostics.sh > "$HOME/Desktop/ath9k-0110-sae.txt"
```

Procure as respostas de autenticação e associação, a indicação de PMF e a transição para link ativo. Se a associação parar, registre o estágio e o último status no mesmo instante. Para verificar o cache PMKSA, uma reconexão do mesmo worker pode aproveitar o cache mantido em memória. Encerrar o app também encerra o worker.

## 3. Exercitar as mudanças

| Ensaio | O que observar |
| --- | --- |
| CCMP | Comece com RX e TX por software. Em conexões sucessivas habilite RX hardware, depois TX hardware. Gere tráfego. Para RX, confira `Ath9kHardwareCCMPRXEnabled` e o aumento de `Ath9kHardwareCCMPRXFrames`. Registre rejeições e falhas junto com o estado do link. |
| HT40 | Use um AP de teste que anuncie 40 MHz na faixa permitida e habilite HT40 no app. Compare `Ath9kHTProgrammedWidthMHz` com `Ath9kHTNegotiatedWidthMHz`. Com o ZTE fixado em 20 MHz, o resultado esperado é 20. Ao retirar a extensão, verifique o retorno em HT20. |
| Busca durante tráfego | Faça ping ao gateway pela interface do adaptador e clique em buscar. Confira o retorno ao canal original e a continuidade da sessão. Para SSID oculto, use o perfil manual com o SSID exato. |
| Roaming | Use dois APs com o mesmo SSID, segurança e LAN. Para FT, configure o mesmo domínio de mobilidade e chaves compatíveis entre os APs. Varie o sinal. Confirme a mudança do BSSID no app ou no AP, o método de autenticação no log do AP, o endereço IP e a interrupção no ping. |
| PMF/EAP/credenciais | Confira reconexão e rekey, senha incorreta seguida de senha correta e reabertura do app com PMF obrigatório. Para EAP, use RADIUS com CA e nome de servidor conhecidos. Teste a recusa de um certificado ou nome inválido e confira se a credencial anterior permanece no Keychain. |
| Repouso | Com a conexão ativa, faça um ciclo de repouso/retorno. Confira busca, reconexão e tráfego no mesmo adaptador. Se o rádio reportar parada de DMA incerta, salve o diagnóstico antes do próximo ciclo de energia. |

Em dual boot ou com outro adaptador ativo, use o endereço da interface para identificar o caminho do ping. Por exemplo, em en4 com IPv4 e gateway DHCP:

```sh
ping -c 20 -S "$(ipconfig getifaddr en4)" "$(ipconfig getoption en4 router)"
```
