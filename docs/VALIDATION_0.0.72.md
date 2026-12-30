# Validação — 0.0.72

## Reprodução e escopo

O replay da sequência DONE positivo/imagem sem DONE falhou nos fontes da 0.0.71 antes da alteração: `accepted=0`, `failure=1`, `descriptor-done-regressed`, uma leitura de status e uma imagem. Após a alteração: `accepted=1`, `failure=0`, duas leituras de status e duas imagens. O teste não altera bytes do buffer por meio do código do driver para fabricar conclusão.

A prova é sobre a política de aquisição, não sobre a origem física da divergência do Mac. Não houve execução física nesta revisão.

## Verificações

- `scripts/run-host-tests.sh`: 105 executáveis C++ e cinco testes Python; resultados em `validation-0.0.72.json`.
- `scripts/check-macos-adapter-syntax.sh`: 14 unidades do adaptador com shims de declaração; não equivale ao SDK real.
- ASan/UBSan: oito executáveis, com resultado detalhado em `sanitizers-0.0.72.json`. Leak detection desabilitada porque o modelo não implementa toda a contagem de referências IOKit; não há alegação de ausência de leaks no kernel real.
- Plists, sintaxe dos scripts shell/Python, versão/build 72 e lista de fontes de produção do Xcode conferidos; nenhum novo import de kernel/API e nenhuma mudança de ABI ou app.
- ZIP de fontes verificado por CRC; a lista de alterações está em `CHANGED_FILES_0.0.72.txt`.

## Casos novos

`test_macos_rx_snapshot` executa o adaptador real em 30 cenários, cobrindo memória direta e indireta:

- uma/duas divergências transitórias recuperadas, sem payload antes de imagem válida, sem escrita DMA/sync global/reset;
- conclusão entre peek e leitura completa, com e sem retry, tanto no início quanto na cauda com link nulo;
- serviço RX completo com a corrida no peek após drain, continuação agendada e link preservado;
- retorno a InProgress sem sucessor concluído: cursor e ownership preservados até nova conclusão;
- mesmo retorno com sucessor concluído: descarte do atual e continuador sem ler payload e sem aceitar PN indevido; próximo CCMP válido é entregue;
- três divergências persistentes, falhas de leitura de status/imagem/link no retry e poison no status/imagem;
- divergência persistente seguida por RX preso em 0x1c0: preserva a falha primária e retém os dois mapeamentos, sem reset/liberação indevidos.

As regressões anteriores de aquisição DONE-first, lookahead/lost-DONE, wrap/hold, DMA/PM, controle TX e segurança permanecem na suite. Não foram executados `xcodebuild`, link com SDK real, `kmutil`, SwiftUI nem RF neste ambiente.
