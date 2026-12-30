# F9 — evidência recebida e mudança da .69

Fonte: `ath9k-rx.json` fornecido pelo usuário, SHA256 `c412cea3d2576b92fd8640a3070520aea31e1ea2dbe10082ee7eb5f692265ea0`. Versão .68, en4/ifindex 13; provider/ frontend e geração 95 iguais nas duas amostras. Intervalo de 15.139011 s.

| Medida no intervalo | Resultado |
| --- | ---: |
| Ethernet aceito pelo driver/frontend | 21.507 quadros |
| Bytes submetidos pelo frontend | 32.118.532 |
| Erros de alocação/cópia/header/interface/handoff | 0 |
| Rejeições/state drops/mismatch de fila | 0 |
| ifnet_stat RX pacotes/bytes | 0 / 0 |
| netstat Link RX pacotes/bytes | 0 / 0 |
| ifnet_stat TX / netstat TX | 7.023 / 7.297 |

A captura confirma a discrepância BSD na .68. Não mostra perda no handoff relatado nem reset entre os endpoints; não prova estabilidade por todo o período e não explica sozinha o upload de 2 Mbps. Snapshots são sequenciais e o ifnet_stat publicado pode ter atraso.

O caminho público ifnet_input já enviava deltas positivos e retornava errno zero. A inspeção de XNU não confirmou uma causa única para RX zero. A .69 passa pelo backend IONetworkInterface QueuePacket/flush usado pela família IOKit, com lista própria isolada enquanto o BSD pode reentrar. Mantém o backend anterior para comparação e mede ambos sem alterar estatísticas BSD por estimativa.

No modo nativo, flush retorna uma contagem, não errno. InputErrnoValid=false e NativeFlushed/NativeUnconfirmed tornam essa distinção visível. Os testes reproduzem um backend que recebe pacotes sem mudar estatísticas para impedir falso encerramento de F9. **Não há prova física de correção ainda.**

Referências primárias: [XNU Sequoia xnu-11417.140.69](https://github.com/apple-oss-distributions/xnu/tree/43a90889846e00bfb5cf1d255cdc0a701a1e05a4), `bsd/net/kpi_interface.c`, `dlil.c`, `dlil_input.c`; [IONetworkingFamily](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/bb910e2b458939f6b1f53c0fa6907f258b431ea4/IONetworkInterface.cpp), `inputPacket`, `pushInputQueue` e `flushInputQueue`.

Use o roteiro TESTING_0.0.69.md e envie a nova coleta antes de marcar F9 como corrigido.
