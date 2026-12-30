# Dados regulatórios de estação

Fontes fixadas:

- wireless-regdb, commit [40095bd16e53d5c5682fd6e7e3dbbbfaf0fe5410](https://kernel.googlesource.com/pub/scm/linux/kernel/git/wens/wireless-regdb/+/40095bd16e53d5c5682fd6e7e3dbbbfaf0fe5410/db.txt), fonte em `sources/db.txt` e licença em `sources/LICENSE.regdb`.
- Linux ath, commit [9d66f26fefacebfeed15de31c1123451a17ff119](https://github.com/torvalds/linux/tree/9d66f26fefacebfeed15de31c1123451a17ff119/drivers/net/wireless/ath), fontes `sources/regd.h` e `sources/regd_common.h`, com seus avisos/licenças.

O gerador produz `countries.json` e `Ath9kMac/Hardware/Regulatory/RegulatoryTables.hpp`. A projeção cobre centros de canal 1–13, os 24 canais de 20 MHz em 5 GHz e pares HT40 válidos. Regras sobrepostas são intersectadas. DFS, NO-IR, uso interno e flags desconhecidas impedem TX. O canal 14 e as demais larguras ficam fora da projeção.

```sh
python3 scripts/generate-regulatory.py --check
```

Os hashes das fontes são obrigatórios. Uma atualização deve fixar novo commit, revisar mudanças, atualizar hashes e executar novamente a suíte; não há download, execução de dados ou interpretação de texto regulatório no kernel. As tabelas compiladas são limitadas e constantes.

O país selecionado é combinado com o país/domínio EEPROM. EEPROM country 0x809c corresponde a CN, com par APL1_WORLD e CTL ETSI para 2,4 GHz. O padrão vazio é tratado como US conforme Linux. Códigos especiais/antigos sem país correspondente na projeção são rejeitados, sem inventar equivalências. Os domínios mundiais da EEPROM preservam NO-IR em 12/13, as restrições adicionais de 64/66/69 e as regras específicas de 5 GHz. Beacons preservam o estado NO-IR.

Depois da decisão de país ainda são obrigatórios os CTLs de calibração, os targets por taxa, ganho de antena, correção de duas cadeias e teto de desenvolvimento. Na 0.0.62 o pedido padrão continua em 10 dBm totais, com opção explícita `--power-dbm 20` para comparação. O valor mais alto de uma base não aumenta sozinho o pedido, e um pedido maior continua limitado pela interseção e pelos CTLs/targets. A propriedade aceita até 40 half-dB; 50 é rejeitado. Um orçamento insuficiente para a redução de duas cadeias/antena bloqueia TX em vez de transformar um pedido negativo por cadeia em zero.

A propriedade `Ath9kStationRegulatoryPolicyComplete` se refere ao escopo **AR9287 2×2/open-loop/2,4 GHz/HT20** identificado por `Ath9kStationRegulatoryScope`. Não afirma paridade de todos os recursos/famílias do Linux. A configuração continua exigindo o país correto do local de uso.
