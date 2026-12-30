# Validação — 0.0.53

Data: 11/11/2026, horário do usuário. Ambiente Linux, GCC/G++ 14.2; sem Xcode nem AR9287 físico.

## Base e diagnóstico

Base 0.0.52: SHA256 `c176d0d78dd7b47435901199ad93fdc1d616083b76ec02df7bff9b3fcb808fcc`. Os 245 arquivos do ZIP foram comparados byte a byte com a base local antes de abrir esta revisão. As fontes da 0.0.52 foram preservadas em outra árvore. O nome de produto e o helper de serviço de rede não foram alterados.

O arquivo de diagnóstico enviado pelo usuário corresponde à **0.0.51**, que tem o mesmo código de rádio/DMA da 0.0.52:

| Evidência no diagnóstico físico | Valor | Interpretação |
| --- | --- | --- |
| IQ válida / erro MIC | Sim / zero | Calibração e tráfego protegido funcionaram antes da falha |
| Ethernet RX / TX com ACK | 2.740 / 2.118 | Houve tráfego em ambas as direções |
| Status RX | `rx-fifo-overrun` | O serviço interrompeu a sessão por RXORN |
| Cursor / capacidade do banco | 1.024 / 1.024 | Cauda do banco atingida; EOL também observado |
| Descritores consumidos / reciclagens | 4.173 / 4 | A recepção já havia atravessado vários bancos |
| Último ISR | 57 (`0x39`) | RXORN e EOL presentes juntos |
| TXE / Q_TXD / pendências QCU0 | 0 / 1 / 1 | Fila desabilitada, mas ainda com trabalho pendente |
| Parada RX / parada TX | Comprovada / não comprovada | O TX impediu a recuperação e o reuso dos mapeamentos |
| Reset DMA da 0.0.51 | Zero tentativas | Não ocorreu a assinatura RX-DMA `0x1c0` tratada pela revisão anterior |
| Tempo registrado do RX | 32.714 ms | Tempo do serviço RX; não mede o intervalo desde o boot/carga |
| Estado final de en4 | Inativa, sem IPv4 informado | O log não comprova DHCP ou internet sustentados |

O esgotamento do banco é compatível com o RXORN observado; o snapshot não determina sozinho todos os eventos físicos anteriores. O código tinha duas lacunas concretas: não antecipava o fim da cadeia e encerrava a sessão por RXORN antes de tentar uma parada/rearme que preservasse a associação. O stop TX também não tinha o aborto de arbitragem do Linux; depois de seu timeout, a recuperação anterior exigia TX já comprovadamente parado.

## Referências primárias

Linux ath9k, commit `2687c848e57820651b9f69d30c4710f4219f7dbf`:

- [mac.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/mac.c): `ath9k_hw_numtxpending`, `ath9k_hw_stop_dma_queue` e `ath9k_hw_abort_tx_dma`. A implementação usa somente a QCU0 pertencente a este driver e acrescenta readbacks, restauração dos controles e prova final de ociosidade.
- [reg.h](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/reg.h): máscaras quiet/clear-VMF, force-channel-idle e ignore-backoff.
- [recv.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/recv.c): ligação de buffers com cauda nula e retenção de descritor antes do relink. Esta revisão não pretende portar esse mecanismo contínuo; mantém a estratégia existente de banco finito com ownership comprovado.

## Resultados locais

`scripts/run-host-tests.sh` concluiu com exit 0: **50 executáveis C++ e dois testes Python**. Saída preservada em `host-tests-0.0.53.txt`.

Novos testes:

- `test_ar9002_tx_stop`: assinatura física TXE zero/pendência um, parada normal, aborto quiet, restauração dos três controles, prazo limitado de 5,895 ms no modelo, pendência persistente, TXE ativo, poison e pendência que reaparece ao retirar TXD. Injeta **53 falhas** de leitura/escrita, incluindo stores que alteram o registrador antes de falhar. Falhas de restauração após timeout não autorizam reset.
- `test_macos_rx_overrun`: usa os adaptadores macOS reais com PCI/DMA simulados. **12 rajadas de banco completo com RXORN/EOL e TX pendente** rearmam os mesmos dois mapeamentos sem queda de link, troca de chave ou reinício dos contadores CCMP. Após cada rearme, um novo quadro CCMP chega pelo descritor RX e é entregue ao sink Ethernet, sem MIC inválido. A reciclagem antecipada também é exercitada.
- O mesmo teste exercita o aborto que continua sem êxito: após isolamento, reset precisa provar RX/TX ociosos e só então inicia INI assíncrona com nova geração. Sete casos negativos retêm ambos os mapeamentos: reset que não limpa pendência, poison em Q_STS, BME preso, TXE ainda ativo, limite de resets, timer indisponível e poison no controle quiet.

Regressões mantidas: recuperação RX-DMA `0x1c0`, três longcal NF com TX em voo sem pausa, repouso entre reset e INI, 10 minutos simulados de recepção contínua e fronteira de IQ de 20 minutos, controle de link/enX/WPA2/M4, chaves/replay, A-MSDU, RF/potência e 2.880 imagens TX comparadas com o formato Linux. O teste de engine RX mantém 104 falhas de startup e 104 de restart. O tempo simulado não equivale a ensaio de duração no hardware.

O mock foi ampliado para representar quiet abort e distinguir chaves em heap de memória DMA: liberar a sessão de segurança não requer BME desligado; liberar descritores, buffers, mapeamentos ou seu proprietário continua exigindo isolamento. Isso permite testar WPA2 com BME preso sem remover o guard de memória DMA.

## Verificações adicionais

- `check-macos-adapter-syntax.sh`: adaptadores aprovados com os shims declarativos.
- `check-kernel-headers.py`: **14 unidades**, alvo x86_64 Darwin, cabeçalhos reais MacKernelSDK e flags kernel, zero diagnósticos. Resultado em `native-header-check-0.0.53.json`. É análise sintática/API, não produção de Mach-O ou teste de link.
- Projeto/plist: 14 fontes presentes nas configurações Debug/Release, versões 0.0.53/53 consistentes, x86_64/kext, flags AES e dependências preservadas. Dez scripts shell e quatro arquivos Python analisados. Perfil distribuído com SSID/BSSID/PSK vazios, estação/WPA2 e experimentos desativados. Resultado em `project-check-0.0.53.json`.
- **ASan/UBSan aprovados em seis executáveis:** stop TX, RX overrun, recuperação DMA, estação, WPA2 e RX contínuo. `-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer`, interrupção no primeiro erro. Relatório em `sanitizers-0.0.53.json`. LeakSanitizer desativado porque o mock IOKit não modela todos os refcounts/destrutores; não é auditoria de vazamentos ou concorrência real.

## Validação física pendente

Compilar/carregar a 0.0.53 no Mac, iniciar com a placa após desligamento completo e medir pelo menos cinco minutos com tráfego. Verificar endereço IPv4, comunicação com o gateway e acesso à internet; recolher os contadores de reserva RX, FIFO, aborto TX e reset caso haja queda. Nenhum resultado local garante que a placa física obedeça ao aborto ou ao reset. Se a prova falhar, a kext mantém a quarentena e exige novo desligamento completo.

O banco RX ainda é finito e suas pausas podem perder quadros; a reserva de 128 entradas é uma margem de implementação, não garantia para qualquer taxa/latência. Reposição por descritor, HT/MCS, agregação/Block ACK, HT40, roaming, regulação completa, WPA3/EAP/PMF e integração nativa no menu Wi-Fi continuam fora desta revisão.
