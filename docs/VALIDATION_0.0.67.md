# Validação da 0.0.67

## Verificações concluídas

- `sh scripts/run-host-tests.sh`: 80 executáveis C++, quatro testes Python e projeção regulatória aprovados na revisão final.
- 34 executáveis com ASan/UBSan aprovados. Controle, recuperação DMA e recuperação em tráfego foram recompilados e executados novamente após os últimos ajustes de mensagem/propriedade de diagnóstico e guarda de lifecycle. LeakSanitizer não foi utilizado, devido às limitações dos refcounts dos shims.
- 21 unidades de produção com os cabeçalhos de kernel disponíveis: zero diagnósticos. Os 18 imports BSD preservam nomes C, incluindo `_bpf_tap_in`.
- Sintaxe dos 11 adaptadores com declaration shims aprovada.
- Projeto Xcode validado: 21 fontes de produção exatamente uma vez, Debug/Release x86_64, versão/build 0.0.67/67 coerentes. Credenciais vazias, experimentos desativados e runtime control ativo. Onze scripts shell e oito arquivos Python analisados.
- ABI 1 idêntico ao Connectivity 0.1.2; pacote do app não alterado. Calculador de potência, executores portáteis INI/PHY, decoder EEPROM, TX, RX, segurança e energia permanecem byte a byte iguais à 0.0.66.

Relatórios: `host-tests-0.0.67.json`, `sanitizers-0.0.67.json`, `native-header-check-0.0.67.json`, `adapter-syntax-0.0.67.json` e `project-check-0.0.67.json`.

## Regressão reproduzida antes de editar produção

Uma tabela sintética com bordas válidas até o bin 162 (canal 11), seguidas por zeros em vez de terminador aceito pelo planejador, reproduziu na 0.0.66: geração 13, canal 12, máscara visitada 0x07ff, INI `invalid-eeprom-board-plan`, potência `invalid-ctl-edges`, retenção ativa. A asserção de terminar a busca e continuar no canal 1 falhou.

O modelo reproduz o caminho e o diagnóstico; os CTLs físicos ainda não foram coletados e seus valores não são presumidos iguais ao exemplo. Não foi alterada a validação de bordas para aceitar o caso sintético.

## Novos cenários

1. Busca com a recusa sintética: só visita os canais preparáveis 1–11, conclui, mantém os mesmos mapeamentos e aceita começar uma conexão no canal 1 sem power cycle.
2. Placa com planos válidos preserva todos os canais 1–13. Interseções BR/US/world e NO-IR permanecem. CTLs de grupo divergente podem permitir preparação RX passiva com TX recusado; não são criadas permissões de transmissão.
3. Consulta/recálculo de cobertura e recusa de conexão em canal inválido executam sem MMIO, BME ou reset. Publicação de máscaras, motivos e quatro bordas CTL conferida. Zero canais preparáveis recusa scan antes de alterar hardware.
4. Recusa de plano simulada entre a pré-validação e a INI: report atual substitui o histórico, mantém IQ inválida e retorna erro de plano. Com nova prova de idle válida, o rádio fica parado/disponível para outra solicitação explícita, sem agendar RX. Uma solicitação posterior compatível inicia preparação nova.
5. Cinco falhas da prova de idle (DMA 0x1c0, PHY ativa, PCU ocupada, IRQ habilitada ou leitura venenosa de RX) mantêm quarentena e retenção de ambos os mapeamentos. O tratamento não aceita BME desligado como prova suficiente.
6. Suítes anteriores: assinatura DMA da 0.0.65, 13 transições planejadas, comparação de memória antes da prova, cancelamento entre reset/INI, retorno ao perfil WPA2, IQ/handshake novos, orçamento de recuperação, IRQ, timer, sleep, segurança, HT20 e regulatório continuam aprovadas.

## Limites

Este ambiente é Linux. Não houve build/link com Xcode, carga via kmutil ou teste físico da **0.0.67**. Os diagnósticos fornecidos são da **0.0.66**: mostram recepção/avanço da busca, sem associação. Os testes de modelo não provam conexão no hardware nem suporte físico dos canais 12/13. A revisão os mantém disponíveis somente se a política e os planejadores existentes passarem; canais recusados passam a ser pulados e diagnosticados.

Velocidade/potência não foram ajustadas. Kext/app permanecem separados, sem novos frameworks ou APIs externos. Siga o roteiro de `RELEASE_NOTES_0.0.67.md` para validação física e coleta das bordas CTL reais.
