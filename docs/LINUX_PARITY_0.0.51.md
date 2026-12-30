# Estado de paridade — Ath9kMac 0.0.51

A 0.0.50 comprovou CCMP e Ethernet RX, mas o DMA parou em torno de 60 segundos. A 0.0.51 faz NF sem parar DMA e acrescenta reset específico com prova posterior e nova inicialização. A carga/operação física da nova revisão permanece pendente; não há IPv4/internet confirmados. Veja RELEASE_NOTES_0.0.51.md.


A 0.0.50 corrige o helper BSD, completa setrxfilter(0) no stop e explicita software crypto/filtro por BSS. Evidência da 0.0.49 e limites em RELEASE_NOTES_0.0.50.md. A matriz de recursos abaixo é herdada da base; ainda não há Ethernet RX/internet confirmado fisicamente.

Referência: Linux ath9k, commit `2687c848e57820651b9f69d30c4710f4219f7dbf`. Alvo habilitado: AR9287 PCIe, duas cadeias, preparação HT20/open-loop. Estação transmite apenas taxas legacy 802.11b/g, canal fixo 1–11.

| Área | Implementação e evidência | Pendência |
|---|---|---|
| PCI/BAR/EEPROM | Proprietário único, layout/checksum e mapper DMA32 | AppleVTD sob tráfego físico |
| Reset/PLL/INI/RF | 714 entradas, board/analog/delta slope/spurs e quirks AR9287 | Repetição física após wake/reset operacional |
| Potência/RF-kill | EEPROM, targets/CTL/antena/cadeias, teto explícito, RF-kill e temperatura após TX | Regdb completa e testes físicos |
| AGC/NF/IQ | RX antes da IQ; NF inicial/periódico, sanitização e histórico; IQ por canal/reset e 20 minutos | Nova política na placa, falhas sob tráfego |
| RX/IRQ | DMA/IRQ/watchdog reais; reuso contínuo do banco, orçamento e fallback | Reposição por descritor e carga máxima |
| TX | ABI AR9002 comparada em 2.880 descritores completos, QCU/DCU, ACK/retries, IRQ e backpressure | Transmissão/ACK físicos e múltiplos descritores em voo |
| Estação | Autenticação/associação/AID, beacon loss e reconexão no mesmo AP | Scan ativo/roaming e MLME completo |
| Segurança | WPA2-PSK/CCMP por software, rekey, MIC, replay/PN e controle da M4 | Interoperabilidade física; hardware crypto, WPA3/EAP/PMF |
| Dados | Ethernet/LLC-SNAP, QoS/padding, fragmentos e A-MSDU | MPDU maior que buffer RX e negociação avançada |
| macOS | Filho IOEthernetController, enX, mbufs/filas/link/estatísticas | Registro, DHCP e tráfego físicos; menu Wi-Fi nativo |
| Ciclo de vida | Down/up, parada conjunta, wake/reset completo e recovery limitado | Validação física de suspensão/overrun |
| ANI/taxas | ANI antigo, escuta/PHY errors e adaptação legacy simples | Equivalência ao Minstrel e carga |
| HT/agregação | PHY HT20 preparado; recursos não anunciados pela estação | HT/MCS/SGI, A-MPDU/Block ACK/reordenação e HT40 |
| Famílias/HAL | Entrada real por AR9002; evidência operacional separada de survey | Outros chips só com sequências/testes próprios |

O log físico da **0.0.47** confirmou beacons contínuos, reuso DMA e uma IQ concluída. Isso não valida TX/estação da **0.0.48**. A suíte de host e a análise de APIs desta revisão estão em [docs/VALIDATION_0.0.48.md](docs/VALIDATION_0.0.48.md); os 14 achados da auditoria em [docs/AUDIT_RESOLUTION_0.0.48.md](docs/AUDIT_RESOLUTION_0.0.48.md).

Não é paridade completa com Linux nem confirmação de internet. AR9287 não oferece 5 GHz; PA calibration dos AR9285/AR9271 e bancos RF externos de outros chips não devem ser copiados para ele.
