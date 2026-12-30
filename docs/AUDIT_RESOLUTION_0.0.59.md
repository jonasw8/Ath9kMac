# Estado dos achados na 0.0.59

Esta revisão sucede a matriz [0.0.58](AUDIT_RESOLUTION_0.0.58.md). Mantém as correções F01–F06, F10 e F16 daquela base. A palavra implementado abaixo descreve código e testes; não substitui o teste físico da 0.0.59.

| ID | Situação atual | Evidência e limites |
| --- | --- | --- |
| F07 | Aprimorado | EWMA 50/50, sondagem de evidência expirada e fallback com evidência. Estimador HT por MCS/airtime e sondagens. Testes de promoção, interferência, recuperação e séries. Não é Minstrel completo. |
| F08 | Primeiro caminho HT20 implementado; validação física pendente | HT/WMM na associação, MCS 0–15/SGI20, QoS BE, ADDBA/DELBA/BAR, TX A-MPDU e RX reorder antes de CCMP. Memória e janelas limitadas, BA parcial e retransmissão com mesmo PN. TX usa TID 0 e uma QCU; HT40/quatro ACs/TX A-MSDU/SMPS dinâmico ficam fora. |
| F09 | Caminho BSD substituído; confirmação física pendente | ifnet_input público, errno real, deltas exatos, enquadramento Ethernet e snapshots ifnet_stat/índice BSD. Teste com frontend e RX reais, alocação maior que pacote, BPF, referências, rejeição, lote 128 e stop. Ainda não é prova do contador do Sequoia ou aceitação IP. |
| F11 | Parcial, sem ampliação de potência | EEPROM/CTL e teto de desenvolvimento preservados. Regdb/país e transmissão em 12/13 continuam pendentes. |
| F12 | Parcial | Dono único e reset/INI/IQ após wake preservados. D0/D3/ASPM/CLKREQ por dispositivo e carga física precisam de trabalho e validação. |
| F13 | Parcial | ERP, BE WMM e HT protection acompanhados; mesma BSS/canal. Scan multicanal, CSA, roaming, TIM/DTIM e powersave completos não implementados. |
| F14 | Pendente | PMK ainda fica no plist/bundle configurado. Pacote sem credenciais. IOUserClient autenticado, app e Keychain precisam de implementação. |
| F15 | Parcial | Novos módulos portáveis HT20, BlockAck, RXReorder, HTRateControl e AMPDU. Proprietário PCI/IOKit permanece único; a separação integral do grande adaptador ainda não terminou. Outros chips continuam bloqueados. |
| F17 | Cobertura ampliada; verificação nativa pendente | 70 testes C++/2 Python, 24 executáveis ASan+UBSan, 14 unidades com headers reais e comparação de 47.904 imagens multirate + 2.880 individuais Linux. Falhas de BA/DMA/BSD e rekey em ambos backings. Stack exploratório GCC; Xcode/link, latência, throughput, sono e carga no Mac pendentes. |

## Resultado físico que originou a revisão

O log `ath9k-0.0.58-pos-teste.txt` registra 53.591 quadros oferecidos/enfileirados/submetidos pelo frontend e 62.756.421 bytes, sem erros de alocação/cópia. `netstat` continua com RX zero. Houve uma autorização/link e nenhum reset DMA no período; o usuário mediu 14 Mbps de download e 4 Mbps de upload. Há ACKs em 54 Mbps no histórico: o último rate de 2 Mbps não demonstra uso permanente dessa taxa. Esses resultados são da 0.0.58, não validação da 0.0.59.

## Regras preservadas

- O mesmo workloop governa filas, RX/TX, chaves, energia e reset. O filho Ethernet retém o loop até free.
- Sem sync-out global sobre RX device-owned; sem extensão de cadeia TX ativa; último DONE mais ociosidade antes de reutilizar um agregado.
- BME-off isolado não comprova DMA parado. Falha de prova mantém retenção/quarentena.
- Reordenação precede o commit de PN; retransmissão não aloca PN novo; M4 continua controlando o port.
- TxOK sem BA e bitmap com erro de transporte não significam ACK de cada MPDU. Erros de transporte não treinam a probabilidade RF.
- ifnet_input consome a lista em sucesso/erro. Referências e contadores de fila são separados da aceitação em IP.

## Conferência do parecer da 0.0.28

| Observação antiga | Estado conferido na base atual |
| --- | --- |
| g++ recusa `out = {};` | A implementação já usa `out = Report();`; suíte atual executada com GCC. |
| Capacidade journal contra pulso | 714+8=722 mantido, preenchimento total testado; buffer menor rejeitado sem armar ou escrever. |
| Rollback não confirmado | Não foi convertido em sucesso presumido. Snapshots opacos são recusados no restore conservador; falhas reais chegam ao dono PCI e bloqueiam escritas posteriores. |
| Pulso PHY isolado fora de ordem | Bloqueado na kext, mesmo se solicitado pelo plist. O helper portável só é exercitado em simulação. |
| Falta de override/canal/potência/calibração | Sequência operacional separada já implementada e usada antes do RX/TX de estação. |
| Falta de beacon real | Marco ultrapassado: logs posteriores mostram beacons e tráfego da BSS. Não se inferiu isso de `0xC968`. |
| Refatoração e MLME userspace | Extração em módulos é parcial. Supplicant/MLME atuais permanecem no kernel e não são apresentados como arquitetura final. |

As referências de preparação antigas continuam históricas. O caminho de estação não autoriza um experimento de PHY nem passa a considerar RX gain opaco como prova operacional.
