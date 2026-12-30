# Validação — 0.0.71

## Escopo e resultado

Regressão de parada/reconexão na fronteira entre controle, TX e recuperação DMA. A reprodução falhou na 0.0.70 original antes de qualquer reset; passou com a correção. Não houve execução no Mac nem no hardware físico nesta revisão.

- Suite `scripts/run-host-tests.sh`: **104 executáveis C++ e cinco testes Python**, todos concluídos com sucesso.
- `scripts/check-macos-adapter-syntax.sh`: **14 unidades do adaptador**, sintaxe com os shims de host, concluída com sucesso. Isso não é uma compilação com o SDK real do macOS.
- ASan/UBSan: oito executáveis, todos aprovados; resultados em `sanitizers-0.0.71.json`. Leak detection foi desativada porque o modelo IOKit não implementa toda a contagem de referências; não há alegação de ausência de leaks no kernel real.
- Versão do plist, header e projeto Xcode: 0.0.71/build 71; lista de fontes de produção inalterada; ABI 1/2 e Connectivity 0.1.5 preservados. Plists analisados, scripts shell/Python verificados e ZIP submetido a CRC.

## Casos novos

`test_macos_control_tx_recovery` verifica retune e idle com Q0 pending=1, isoladamente e junto com RX 0x1c0. Compara bytes e sincronização DMA até a prova de reset; exige mesmos dois mapeamentos, sem free/unmap, prova de RX/TX/PCU/IRQ/PCI, IQ invalidada e orçamento de recuperação de tráfego preservado.

Dez injeções de falha verificam pendência=2, QCU ainda habilitada, outro estado RX, BME preso, PCU ocupado, reset ineficaz, snapshot de quiet inválido, estação não configurada, ausência de proprietário e erro no timer. Duas verificações adicionais mantêm o bloqueio na parada de energia e no teardown do serviço.

`test_macos_control` exercita as operações reais Connect/Disconnect para as duas assinaturas, incluindo nova INI/generation e RX reativado somente após preparação. Os testes existentes de runtime, DMA, PM, WMM, HT, segurança e recursos avançados continuam passando.

## Limites

Não foram executados `xcodebuild`, link com SDK real, `kmutil`, app SwiftUI nem RF neste ambiente. O diagnóstico de uma placa física bloqueada ainda é necessário para relacionar a ocorrência ao caso reproduzido. A mensagem genérica também pode resultar de outras falhas que continuam sendo recusadas.
