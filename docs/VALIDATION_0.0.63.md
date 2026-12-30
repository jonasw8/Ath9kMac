# Validação da 0.0.63

Implementação e verificações de host feitas em Linux. Não houve compilação/link Xcode, geração/assinatura de Mach-O, carregamento ou teste físico da 0.0.63. O teste físico recebido é da 0.0.62 e está analisado em `QUEDA_0.0.62_ANALYSIS.md`.

| Verificação | Evidência |
| --- | --- |
| ASan/UBSan | 29 executáveis aprovados, incluindo o novo teste de conclusão HT e as regressões de segurança/recuperação. `sanitizers-0.0.63.json`. |
| Suíte host | 75 executáveis C++, quatro testes Python, gerador regulatório e sintaxe dos adaptadores. `host-tests-0.0.63.txt`. |
| Cabeçalhos de kernel | 18 unidades x86_64 Darwin/libclang, zero diagnósticos. Imports C do frontend continuam conferidos, inclusive BPF. `native-header-check-0.0.63.json`. Isso não é link do binário final. |
| Projeto | 18 fontes, Debug/Release, x86_64, versão 0.0.63/build 63, campos de conexão vazios, experimentos desligados e teto padrão 20 half-dB. `project-check-0.0.63.json`. |
| Descritores Linux | 47.904 imagens multirate e 2.880 individuais continuam iguais à referência; layout publicado não mudou. |
| Novo teste integrado | `test_macos_ht_completion`: 60 casos TID1–15 com/sem BA e DMA direto/indireto, bitmap de outro TID nunca reconhecido, sem feedback RF espúrio, retry com mesmo PN/seq/ciphertext, limite de retries e BAR. |
| Recuperação | Série final inválida com prova DONE/ociosidade chama reset verificado; nova INI/RX/geração e IQ ainda necessária. Orçamento esgotado e falha de PCU mantêm quarentena e mapeamentos; não há falsa reconexão ou liberação. |
| Diagnóstico | Último slot de agregado lido via IODMACommand, inclusive no bounce; CPU/primeiro slot permanece zero no teste que demonstra o erro antigo. Nenhum write de descritor ou sync do mapa TX inteiro. Leitura curta remove status/plano anteriores. |
| Regressão comparativa | Mesmo reproducer no serviço pai: 0.0.62 para com `ht-aggregate-completion-invalid`; 0.0.63 permanece ativa. `ht-completion-regression-0.0.63.json`. O status físico original ausente não é reconstruído por esse teste. |
| Deltas | Novos contadores tratados como contadores e status bruto como gauge; regressões de reset/reconexão/configuração e whitelist continuam cobertas. |

Os resultados ASan/UBSan ficam em `sanitizers-0.0.63.json`. Leak checking dos mocks está desativado pelos refcounts incompletos de IOKit. A conferência final de ZIP inclui CRC, correspondência byte a byte com as fontes, versões, permissões de scripts, cobertura do runner e campos sem credenciais.

A correção não comprova estabilidade ou ganho de velocidade no rádio real. O próximo ensaio mantém pedido de 10 dBm, canal 1/20 MHz e HT20 e coleta os novos status caso ainda haja falha.
