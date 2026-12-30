# Validação — 0.0.73

Reprodução na 0.0.72: conclusão de foreground scan sem próximo timer entregou `ScanDone=0` pelo polling ABI 2, apesar de `scanSerial=1` e parada limpa. A implementação corrigida publica a transição também no polling, mantendo a validação de proprietário/token e sem executar hardware por esse caminho.

- Suite completa: 106 executáveis C++ e cinco testes Python aprovados. A regressão específica foi repetida após os últimos ajustes de diagnóstico/testes.
- ASan/UBSan: seis executáveis, incluindo controle, sessão avançada, scan externo, PM e recuperação DMA/TX. Resultados em `sanitizers-0.0.73.json`; leaks não são verificados porque o modelo IOKit não implementa todos os refcounts.
- Sintaxe do adaptador: 14 unidades com shims, sem SDK real.
- Versão/build 73, plists, scripts e lista de fontes do projeto conferidos. Headers compartilhados das ABIs 1/2 sem alteração; compatibilidade com app 0.1.6 preservada.

`test_macos_external_scan` usa o adaptador real com transporte PCI/DMA simulado. Cobre oito combinações de scan ativo/passivo e estado anterior (sem perfil, perfil nativo desconectado, nativo conectado e externo desconectado). Verifica a ordem BSS/ScanDone, emissão única, ausência de evento da GUI anterior, PMK antiga apagada e avanço de Commit/preparação/IQ/Ready/Confirm sem reiniciar a associação. Testa também background de associação externa preservado, rejeição Busy sem apagar perfil, fila de 64 BSS drenada antes de ScanDone sem overflow e proprietário incorreto sem evento. A política fatal de perda de eventos críticos continua coberta por `test_macos_advanced`.

O teste injeta sucesso de IQ depois da preparação para exercitar a fronteira MLME e não calcula um handshake SAE com AP. Não foram executados Xcode/SDK real, kmutil, autenticação física ou teste de throughput. Veja `TESTING_0.0.73.md` para o ensaio físico.
