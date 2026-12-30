# Auditoria Linux 0.0.47 — tratamento na 0.0.48

Esta matriz distingue implementação, limites de escopo e validação física pendente. As mudanças de rádio/DMA/energia desta revisão não foram executadas na placa aqui.

| Achado | Tratamento nesta revisão | Limite |
|---|---|---|
| F01 NF periódico | UpdateMode distinto; NO_UPDATE_NF preserva referência filtrada no longcal | Validar valores/temporização na placa |
| F02 NF fora de faixa | Sanitiza para máximo/nominal; mantém amostra bruta, contador e indicação de interferência | Leitura poison/acesso e hardware travado continuam fatais |
| F03 IQ/CalValid | 20 minutos de validade, 5 s para retry, estado de medição, geração por reset; TX já operacional pode continuar durante IQ | Não reproduz todos os contextos de calibração de todos os chips |
| F04 RX/TX/BME | Mesmo proprietário; TX parado/verificado antes de qualquer BME-off/reuso RX; retenção de ambos os mapeamentos em parada incerta | Continua banco inteiro, com pausas e possível descarte contabilizado do TX abortado |
| F05 RX só beacons | Dispatcher de gerenciamento/dados, autenticação/associação, LLC/SNAP, QoS/padding, fragmentação e A-MSDU | Buffer RX 4092; sem descritor encadeado de MPDU maior |
| F06 TX | Descritor legacy, QCU/DCU, endereços DMA32 do mapper, ACK/retries/status, IRQ S0/S1, timeout e backpressure | Um descritor em voo, sem agregação TX |
| F07 estação | MLME aberta, BSSID/AID/MAC, perda de beacon/reconexão, WPA2 PSK/CCMP, rekey e Ethernet | Canal/BSSID fixos; não é mac80211 completo; sem EAP/SAE/PMF |
| F08 enX | Filho IOEthernetController com interface, medium, enable/disable, filtros, filas, estatísticas e link verdadeiro | Interface Ethernet; não Wi-Fi nativo |
| F09 ciclo de vida | Down/up, sleep stop, wake com reset/INI completos e invalidação de calibração; recuperação de overrun limitada a três tentativas | Retorno exige parada comprovada; erro de acesso/estado incerto não é apagado para tentar de novo |
| F10 potência | Teto explícito, EEPROM/CTL/antena, canais ativos 1–11, temperatura após TX; RF-kill observado antes do envio | Política conservadora; não é uma base regulatória mundial/roaming completa |
| F11 robustez/ANI | Contadores de escuta/ocupação e erros, níveis ANI antigos, supervisão de link, continuação curta quando esgota budget RX | Algoritmo de taxas simples, sem equivalência completa ao Minstrel; carga nativa pendente |
| F12 recepção/performance | Frames maiores que 2048, metadados já decodificados, QoS/padding, fragmentos, A-MSDU, seleção/ajuste legacy | HT/SGI negociados, A-MPDU/BA/reordenação continuam pendentes e não são anunciados |
| F13 modularidade | Inicialização real passa pela HAL/família AR9002 com callback do proprietário; prontidão aceita evidência operacional | Perfis de outros chips continuam desabilitados; diagnóstico histórico não concede prontidão |
| F14 telemetria | PCI/BME unificados, fases reais, IQ medindo/idade/geração, TX/link/segurança/ANI e parada conjunta | Snapshots históricos de INI continuam nomeados como INI |

A implementação permite testar os cinco passos propostos na auditoria até a primeira conexão legacy aberta/WPA2. Não declara concluída a paridade de desempenho/recursos avançados com o Linux.
