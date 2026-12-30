# Resolução da auditoria da 0.0.57 na revisão 0.0.58

Base: Ath9kMac-0.0.57.zip, SHA-256 `1606422cb3017110554b5902f18b4713201aa2c97c99f7006482cae62029ef81`. Revisão de 12/11/2026. A matriz distingue defeitos corrigidos, investigação instrumentada e recursos maiores ainda ausentes. Os itens de produto/802.11n da auditoria não são declarados concluídos por esta revisão.

| ID | Situação | Implementação e evidência |
| --- | --- | --- |
| F01 | Corrigido | `readRXDescriptor` lê DONE primeiro, faz barreira e adquire a imagem; rejeita regressão/poison. Sem DONE lê só o link de software. Regressão com produtor intercalado e backing coerente/indireto. |
| F02 | Corrigido | MORE inicia descarte que inclui todos os continuadores e o terminal. Estado de fragmentação é limpo. Teste com tails que parecem MPDUs válidos e retorno a um quadro independente. |
| F03 | Corrigido | Parada/encapsulamento/enfileiramento falhos no EAPOL acionam `failStationSecurity` e o dono PCI. M3, pairwise, GTK e resposta repetida com fila cheia cobertos. Port fecha, chaves são limpas e isolamento/reset ou retenção preservados. Link-down com TX não parável usa o mesmo dono. |
| F04 | Corrigido para legacy | `LegacyTXPolicy` reúne taxas, resposta básica/obrigatória, preâmbulo e duração. O header usa a taxa primária; cada série tem PktDuration e DurUpdate como no Linux. Comparação binária com a função Linux e teste no adaptador real. |
| F05 | Corrigido no perfil | RF-kill inibe respostas PCU e fila QCU, fecha port e descarta software pendente. RX permanece explicitamente somente recepção. Liberação exige TX ocioso e mantém IQ/estado; toggles da interface não liberam ACK/CTS. Erro de acesso/parada é operacional. |
| F06 | Corrigido para ERP/legacy | IE ERP validada, Use_Protection/Barker e capacidade de preâmbulo acompanhados. CTS-to-self apenas nas séries OFDM pertinentes; RTS por threshold, mutuamente exclusivo com CTS. Slots/CW continuam associados à BSS. Não há proteção de HT anunciada. |
| F07 | Estimador, retries e telemetria corrigidos | Sucessos/tentativas por janela, EWMA de histórico, expiração e sondagem; não há mais média por completion que favorecia ACK em primeira tentativa. Caso 1000 ACKs/3000 tentativas fica próximo de 33,3%, não 52,8%. Tempos/preâmbulo/resposta entram no score; retries têm teto de sete e orçamento por série. Não é uma implementação integral do Minstrel Linux. |
| F08 | Ainda ausente | WMM/negociação HT/MCS, A-MPDU, Block ACK e reordenação operacional continuam etapa própria. Nenhum bit de capacidade HT foi habilitado isoladamente. Preparação PHY em HT20 e lote de 16 descritores não são agregação 802.11n. |
| F09 | Instrumentado; confirmação física pendente | Frontend retorna aceitação, só conta Ethernet aceita, transfere mbufs por inputPacket/Queue + flush e mede perdas/bytes/submissões. Teste executa `Ath9kEthernetController.cpp` e o adaptador RX. Coletor inclui o subtree e netstat. O modelo de ifnet não prova o comportamento do binário do Sequoia; o zero BSD ainda exige teste no Mac. |
| F10 | Corrigido | Chainmask, INI amostral, ADDAC, PHY e PLL abortam na primeira prova de restauração falha; RTC falho também marca estado incerto. Sem PCI memory decode não há tentativas de escrita. Há estágio/offset e proibição de novas escritas incompatíveis. 20 falhas de escrita e 18 de leitura exercitadas no dono real. |
| F11 | Limites expostos; política completa pendente | Publicados ceiling solicitado/aplicado, cfgCTL, mínimos CTL e potência por taxa. Mantidos EEPROM, redução de duas cadeias/antena, SD_NO_CTL e teto de desenvolvimento de 10 dBm total. Não se habilitaram TX em 12/13, potência maior nem seleção completa por país. AR9287 não suporta 5 GHz. |
| F12 | Base preservada e diagnóstico ampliado | Sleep/wake, reset/INI/IQ novos e retenção segura existentes continuam cobertos. Restauração incerta agora é uniforme. Integração por dispositivo com D0/D3/ASPM/CLKREQ/SerDes e testes prolongados em hardware continuam pendentes; não se copiaram escritas PCIe sem contrato de energia macOS. |
| F13 | Parcial | Deadline deriva do beacon interval, com limites 1–10 s; ERP/preâmbulo/slots são atualizados. Canal/BSSID continuam fixos. Scan multicanal, CSA/retune, roaming, TSF/TIM/DTIM/powersave e negociação mais abrangente não foram adicionados. |
| F14 | Limite mantido e explícito | Configurador continua derivando PMK fora do kernel, sem eco, com escrita atômica 0600. Runtime publica origem de desenvolvimento; pacote distribuído fica sem credenciais. Isso não elimina a PMK no plist/bundle configurado. Userspace autenticado/Keychain ainda precisa ser implementado. |
| F15 | Extração parcial, gates preservados | Política de duração/taxa/resposta agora é módulo portável comum. Workspace de preparação tem dono explícito. Outras famílias continuam bloqueadas, pois não possuem os caminhos próprios testados. AR9287 fora do perfil 2×2/open-loop não foi habilitada. |
| F16 | Corrigido | Versão central para logs/propriedades, verificada contra plist/projeto/build 58. `Ath9kDriverOperationalState` descreve runtime; `Ath9kIntegratedINIReportScope` e PowerPlanStatus identificam preparação. Mensagens históricas de plano não autorizam MMIO nem significam TX runtime desligado. |
| F17 | Cobertura ampliada; medição nativa pendente | Sete executáveis de regressão novos, frontend real incluído, modelo de leitura intercalada, falhas de chaves/restore/RF-kill, teste binário Linux ampliado e métricas da workloop/CCMP/fila. Workspace INI foi para heap. ASan/UBSan e headers passaram; stack AppleClang e carga/latência real ainda precisam ser medidos. |

## Contratos que permanecem obrigatórios

- Um dono PCI e uma workloop serializada governam RX, TX, chaves, energia e reset.
- Não há links mutáveis em lote TX ativo, reutilização do último descritor antes de ociosidade, nem sync-out global sobre RX device-owned.
- Recuperação não transforma BME-off isoladamente em prova de DMA ocioso. Somente as provas conhecidas, com IRQ/PCU/PCI isolados e reset verificado, liberam os mapeamentos. Qualquer prova incerta retém a memória.
- PN/replay não reiniciam em retransmissão legítima de M3/GTK; falhas operacionais que exigem reset fecham o port e precisam de handshake novo.
- Falhas FIFO/filtro/transporte não treinam o estimador como perda RF. Telemetria registra os erros separadamente.
- Limites regulatórios/EEPROM não foram aumentados para buscar upload maior. No log da 0.0.57 havia seleção de 54 Mbps; o último fallback de 1 Mbps não significava que toda transmissão usava 1 Mbps.

## Referência Linux

Comparação principal com snapshot `9d66f26fefacebfeed15de31c1123451a17ff119` da árvore torvalds/linux, consultado em 12/11/2026. `tests/linux_reference/AR9002TXReference.hpp` conserva os avisos/licença e a função original `ar9002_set_txdesc`; seu corpo foi conferido idêntico ao snapshot atual. SHA-256 do corpo: `a6af7771c76d176b0f0fbb67d90057898fd60bebb82776f0a8e90b614784d98b`.

Fontes: `drivers/net/wireless/ath/ath9k/ar9002_mac.c`, `mac.h`, `hw.c`, `xmit.c`, `recv.c`, `eeprom_9287.c`, `ar9002_hw.c`, `pci.c`; política de BSS e duração em `net/mac80211`. O frontend segue o contrato público Apple de inputPacket/flushInputQueue. A implementação Apple pública consultada na auditoria não é uma prova do binário exato do Sequoia.

## Próximo teste que decide a situação real

No mesmo AP/canal/20 MHz, comparar o coletor antes/depois de tráfego. Conferir `Ath9kFrontendRXSubmitted`, bytes, falhas de alocação/cópia, `Ath9kFrontendRXQueueMismatch`, contadores BSD e estatísticas por taxa/classe. Só depois do teste físico será possível afirmar se o zero de RX desapareceu e se throughput/latência melhoraram.
