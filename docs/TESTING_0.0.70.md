# Testar 0.0.70 / Connectivity 0.1.5 no Mac Intel

Guarde as fontes anteriores. A revisão amplia substancialmente rádio e autenticação e ainda não foi executada no AR9287 físico. Faça os testes por recurso, observando logs antes de habilitar o próximo.

## Compilar/carregar

Na pasta da kext:

```sh
sh scripts/build-macos.sh
sudo kmutil unload -b br.com.jonasw8.driver.ath9kmac
sudo kmutil load -p "$PWD/build/Release/Ath9kMac.kext"
```

Se não houver cópia antiga carregada, o comando unload pode informar que o identificador não foi encontrado. Não tente forçar unload se houver DMA retida/recuperação incerta: nesse caso, desligue e faça o power cycle que você já utiliza.

Na pasta **separada** do app:

```sh
sh scripts/build-app.sh
open "build/Release/Ath9k Connectivity.app"
```

O Xcode também compila/incorpora os dois executáveis do autenticador. O primeiro build demora mais: compila OpenSSL e wpa_supplicant a partir dos fontes incluídos, sem Homebrew ou download. O diretório de trabalho temporário não contém espaços, mesmo que a pasta do app contenha.

## Sequência e critérios

1. **Regressão HT20/WPA2:** mantenha canal 1/20 MHz no JONAS. Conecte com os três novos toggles desligados. Verifique DHCP, gateway e tráfego por 10 minutos. F9 continua sendo medido separadamente; velocidade não é critério desta etapa.
2. **Background nativo:** conectado, clique em Buscar redes. O app pede scan background quando a capacidade é publicada. `Ath9kBackgroundScan` deve percorrer entrada/off-channel/retorno/complete; o IP e a associação devem ser preservados. Teste Cancelar e depois Desconectar/Esquecer. Períodos curtos sem tráfego durante cada visita são esperados.
3. **Autenticador externo/WPA2:** marque “Usar autenticador externo e roaming automático”, conecte novamente e mantenha HT40/hardware desligados. Confirme `Ath9kExternalSMEActive=Yes` e link somente após handshake.
4. **CCMP TX hardware:** habilite apenas a opção de criptografia de transmissão. Confirme `Ath9kHardwareCCMPTXProgrammed=Yes`, crescimento de Frames/Installs e ausência de Failures. RXEnabled continua No. Teste reconexão e rekey do AP.
5. **HT40:** somente num AP que anuncie HT40 e com país/EEPROM/CTL autorizando os dois canais. Marque “Permitir HT40”. Confira ProgrammedWidthMHz e NegotiatedWidthMHz=40, ADCDCValid=Yes e IQ válida. O roteador atual fixo em 20 MHz deverá continuar mostrando 20. Voltar o AP para 20 deve interromper TX largo e causar reconexão HT20.
6. **WPA3/PMF:** use um perfil/AP SAE-only com PMF obrigatório. A senha errada não pode abrir o link. Com senha correta, confirme PMFNegotiated e tráfego. Teste rekey/IGTK; frames robustos desprotegidos devem ser descartados/encaminhados ao SA Query, sem derrubar imediatamente a associação protegida.
7. **EAP:** selecione Enterprise e método TLS/PEAP/TTLS. Informe identidade, CA PEM e o nome DNS exato do RADIUS; no TLS, certificado e chave do cliente. CA errada, DNS errado ou credencial errada devem falhar com porta fechada. Não há suporte anunciado a Suite-B-192/GCMP-256.
8. **Roaming:** dois APs com mesmo SSID/segurança e mesma LAN/sub-rede. Use autenticador externo. Reduza o sinal/mude de AP; confira novo BSSID, handshake e IP preservado. Teste falta de candidato: o link não pode ficar falsamente ativo após a janela de 15 s. FT e ausência total de perda não são critérios desta versão.
9. **Ciclo de vida:** cancelar scan, fechar/reabrir app, desligar interface e repouso/retorno. Pare o app antes de recarregar a kext. Cada nova associação deve ter novas chaves; reinstalar a mesma chave nunca reduz PN/replay.

## Coletar diagnóstico

Na pasta da kext, após cada teste:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.70-radio.txt"
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.70-controle.txt"
ioreg -r -l -w 0 -c Ath9kPCIDevice | grep -E 'Ath9k(Background|External|HardwareCCMP|PMF|ADCDC|HTProgrammed|HTNegotiated)'
```

Colete também o erro completo do build se o Xcode falhar. O arquivo de configuração temporário do autenticador contém credenciais: não o publique e não habilite logs `-K`. O app o cria com permissão 0600 em diretório 0700 e o remove ao encerrar a sessão.
