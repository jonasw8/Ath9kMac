# Validação da 0.0.61

Fonte revisada em Linux. Sem Xcode/macOS físico nesta execução: não houve geração/link de um Mach-O, assinatura, carregamento kmutil nem medição de velocidade da revisão. O checkpoint físico anterior é 0.0.60, 20/4 Mbps.

| Verificação | Evidência |
| --- | --- |
| Suíte host | 72 executáveis C++ com warnings como erro, três testes Python e verificação da geração regulatória; `host-tests-0.0.61.txt`. |
| ASan/UBSan | 26 executáveis; `sanitizers-0.0.61.json`. Leak checking desativado pelos refcounts incompletos dos mocks IOKit. |
| SDK real / ABI | 18 unidades com libclang, alvo x86_64 Darwin e cabeçalhos MacKernelSDK; sem diagnósticos. Os 18 imports C do frontend continuam verificados. `native-header-check-0.0.61.json`. Não é link/ABI do binário final do Sequoia. |
| Projeto Xcode | 18 fontes ativas, novos headers registrados, Debug/Release, x86_64, versão 0.0.61/build 61, credenciais vazias, país padrão 00 e experimentos desligados. `project-check-0.0.61.json`. |
| Extração | Hashes dos 65 métodos e distribuição entre cinco módulos; 61 corpos finais idênticos à base. `runtime-extraction-0.0.61.json`. |
| Objetos independentes | Cinco unidades compiladas individualmente e link relocável sem definições múltiplas. `runtime-object-link-0.0.61.json`. GCC/ELF/shims, não Mach-O. |
| Stack exploratório | `stack-usage-0.0.61.json`: TX maior frame 1.376/1.776 bytes em -O0/-Os; estação 2.096/1.088, recuperação 2.080/992, RX 1.248/1.184. Frames por função em GCC/Linux/shims; não soma de chamadas nem medição AppleClang. |
| Regdb | Fonte conferida byte a byte contra o commit fixado, hashes checados, projeção reproduzível. `regulatory/PROVENANCE.json`, `regulatory/countries.json`, `scripts/generate-regulatory.py --check`. |
| Descritor Linux | As regressões existentes de 47.904 imagens multirate e 2.880 individuais continuam na suíte, incluindo HT/agregados. |
| Pacote | CRC, correspondência dos arquivos, versões, credenciais, modos executáveis e cobertura do runner verificados no empacotamento. |

## Casos regulatórios novos

`test_regulatory_policy` percorre 47.580 combinações país/canal/potência e verifica máscaras e limites por interseção. Inclui BR/CN/US, flags country/roaming, padrão vazio, world SKUs 64/66/69, NO-IR, domínio debug/desconhecido, índices fora do intervalo, ausência de CTL, calibração/opcap e orçamento insuficiente para antena/duas cadeias. Um plano não concede permissão de transmitir.

`test_macos_regulatory` executa o adaptador real: padrão US/FCC, EEPROM CN sintética com BR/canal 13/ETSI, países inválidos e canal proibido rejeitados antes da autorização de DMA de estação, diagnóstico da causa e revalidação antes do TX. O EEPROM usado é explicitamente sintético; não substitui os registros CTL da placa do usuário.

O teste antigo de retenção DMA ganhou um teto de potência explícito em seu perfil sintético, agora exigido no preflight. A prova de retenção dos dois mapeamentos quando TX não para permanece intacta.

## Teste no Mac

```sh
python3 scripts/configure-station.py --ssid "JONAS" --bssid "9c:63:5b:90:29:6e" --channel 1 --country BR --wpa2
sh scripts/build-macos.sh
```

Com a versão anterior descarregada:

```sh
sh scripts/load-built-kext.sh
sh scripts/activate-network.sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.61-antes.txt" 2>&1
```

Depois do tráfego, colete `ath9k-0.0.61-pos-teste.txt`. Preserve canal 1/20 MHz nesta comparação. O nome do adaptador continua Ath9k WLAN Adapter; o enX pode mudar de número.

| Campo | Resultado esperado no AR9287 do teste |
| --- | --- |
| Ath9kDriverVersion/Build | 0.0.61 / 61 |
| Ath9kStationCountry / EEPROMCountry | BR / CN |
| Ath9kStationPowerCfgCTL | 48, CTL ETSI da EEPROM CN |
| Ath9kStationRegulatoryStatus | country-eeprom-intersection-ready |
| Ath9kStationRegulatoryRXMask / TXMask | 8191 para BR∩CN, canais 1–13 |
| CountryEIRPTwiceDb / EEPROMEIRPTwiceDb | 60 / 40, informação das duas bases |
| RegulatoryEIRPTwiceDb / PowerRequestedTwiceDb | 20 / 20 com o pedido padrão; o teto da base não é aplicado como aumento |
| Ath9kStationPowerMCS0…15TwiceDb | Valores depois de CTL/targets/antena/duas cadeias, coerentes com o teto aplicado |
| Link/HT/BA/MIC/replay/reset | Sem regressão em relação ao teste da 0.0.60 |

Se faltarem CTLs do domínio escolhido, o TX deve ser bloqueado e o status deve indicar `eeprom-country-ctl-missing`. Não se faz fallback para outro grupo por suposição. F09 continua aberto; RX zerado no BSD não é tratado como prova de ausência de tráfego RF.
