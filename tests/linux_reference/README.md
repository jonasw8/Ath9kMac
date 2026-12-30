# Referência Linux portátil de teste

`AR9287Reference.hpp` contém corpos originais de funções de ath9k extraídos do commit `2687c848e57820651b9f69d30c4710f4219f7dbf`, mantendo os avisos de licença Atheros. Origem: https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/

Arquivos: `hw.c`, `ar5008_phy.c`, `ar9002_phy.c`, `ar9002_hw.c`, `eeprom.c`, `eeprom_9287.c` e `ar9002_calib.c`. Constantes foram resolvidas dos headers da mesma revisão, preservando o tipo dos literais. As funções usam stubs para registradores, tipos e condições de HT20/2 GHz; não dependem dos modelos do driver para calcular resultados.

`test_ar9287_linux_rf_power.cpp` compara mapas de registradores e resultados: delta slope, spurs em canais 1–13, revisão/FIFO, targets interpolados, CTL, referência OLPC e compensação térmica. As escritas por taxa e XPD gain também são conferidas. O fixture não faz parte do target da kext.

Limites: não simula rádio, DMA, latências físicas, eficiência de recepção ou mac80211. Não cobre HT40/closed-loop. O limite de edges no driver é o tamanho real do array AR9287 (4); os casos de referência Linux usam listas terminadas ou limites de frequência que não ultrapassam o array. Os stubs não corrigem os algoritmos do driver nem são usados por ele.

## 0.0.48

AR9002TXReference.hpp conserva a função original ar9002_set_txdesc() e suas macros/estruturas aplicáveis do Linux no mesmo commit2687c848e57820651b9f69d30c4710f4219f7dbf. Só são fornecidos tipos/WRITE_ONCE/SM e identificação de hardware para compilação host. O teste confronta2880 imagens completas de96bytes com o construtor portátil. Não representa transmissão física.
