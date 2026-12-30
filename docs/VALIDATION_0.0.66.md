# Validação da 0.0.66

## Resultado

- Suíte completa `sh scripts/run-host-tests.sh`: 80 executáveis C++, quatro testes Python e verificação da projeção regulatória aprovados. Repetida após a correção final de cancelamento.
- 34 executáveis com AddressSanitizer e UndefinedBehaviorSanitizer aprovados. O teste do controle foi recompilado/executado novamente após a correção final de cancelamento e ajuste dos RSSIs de fixture para valores brutos. LeakSanitizer desativado por limitações de refcount dos shims de IOKit; não se afirma verificação de leaks.
- 21 unidades de produção analisadas com os headers de kernel disponíveis: zero diagnósticos. Os 18 imports BSD mantêm nomes C, incluindo `_bpf_tap_in`.
- Sintaxe dos 11 adaptadores com declaration shims aprovada.
- Projeto Xcode: 21 fontes de produção presentes exatamente uma vez, configurações Debug/Release x86_64 e versão/build 0.0.66/66 coerentes com plist e Version.hpp. Credenciais vazias, experimentos desativados, runtime control ativo. 11 scripts shell e oito arquivos Python analisados.
- ABI 1 idêntico à cópia do Connectivity 0.1.2; o pacote do app não foi alterado. Não há dependência de build entre as pastas.

Os relatórios JSON desta revisão estão nesta pasta: `host-tests-0.0.66.json`, `sanitizers-0.0.66.json`, `native-header-check-0.0.66.json`, `adapter-syntax-0.0.66.json` e `project-check-0.0.66.json`.

## Regressão reproduzida e corrigida

O teste foi adicionado antes de modificar o código de produção. O adaptador 0.0.65 falhou na asserção de continuar do canal 6 para o 7, com RXD/RXE=0x24 e DMADBG_7=0x281c0. Com a correção, a mesma reprodução passou com um reset comprovado e os mesmos dois mapeamentos.

O teste de integração usa o adaptador real com transporte PCI/DMA simulado e cobre:

1. Treze paradas consecutivas com a assinatura física, inclusive fim da busca; conclusão da busca, cache completo e retorno a idle. Orçamento de falhas propositalmente já esgotado, provando a separação de resets planejados.
2. Comparação de memória RX/TX e sincronizações durante o reset, proibindo alterações antes da prova. Duas alocações/mapeamentos permanecem os mesmos, sem liberações prematuras.
3. Cancelar, desconectar e esquecer com o quirk ativo. Nenhum reinício automático após idle.
4. As três operações chegando entre reset comprovado e INI, tanto no primeiro reset limpo quanto após o quirk: cancelamento imediato na gate, sem nova geração/INI/RX.
5. Busca de uma estação WPA2 já autorizada, retorno ao perfil e exigência de IQ/handshake novos; desconexão posterior também sujeita ao quirk.
6. Dez falhas: reset que não limpa DMA, leitura venenosa, BME preso, TX ainda ativo, assinatura DMA diferente, identidade incorreta, timer falho, PCU ocupada, IRQ sem máscara comprovada e cleanup anterior falho. Mantêm ambos os mapeamentos retidos e erro fatal, sem declarar scan concluído.
7. IQ histórica não aparece válida no ABI após a falha; o primeiro erro permanece após novo comando de desconexão. Falha ao preparar perfil cancela a continuação de INI.
8. Conversão RSSI relativa para estimativa dBm, mantendo -128 como desconhecido. Testes anteriores de CSA, roam, sleep, autorização, limites e WPA2 continuam presentes.

A suíte anterior de recuperação durante tráfego também passou, incluindo orçamento de três recuperações/minuto e oito falhas que retêm ambos os mapeamentos. Não foi removida nenhuma barreira de parada/reset.

## Limites

O host é Linux. Não houve build/link nativo com Xcode, carga via kmutil nem teste físico da **0.0.66** neste ambiente. Os diagnósticos físicos recebidos são da **0.0.65** e demonstram descoberta parcial, não associação ou internet. A correção e os modelos não provam sucesso no hardware; siga o roteiro de `RELEASE_NOTES_0.0.66.md`.

Não foram ajustadas velocidade/potência, rate control ou a política regulatória. A implementação segue limitada a AR9287/2,4 GHz/HT20 com canais 1–13 conforme país/EEPROM, controle em primeiro plano e reassociação. Powersave, background scan, roaming contínuo e outras famílias permanecem fora deste marco.
