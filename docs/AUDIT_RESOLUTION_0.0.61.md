# Estado dos achados na 0.0.61

Primeiro bloco da sequência F15 → F11 → F12 → F14 → F13. A implementação e os testes de host são separados da confirmação física. O carregamento/tráfego da 0.0.60 já foi comprovado no Mac; a 0.0.61 ainda precisa do seu teste.

| ID | Situação | Alteração / pendência |
| --- | --- | --- |
| F15 | Etapa de organização do runtime implementada | RX/IRQ, TX, estação/segurança, recuperação/energia e diagnóstico em unidades próprias. Mesmo proprietário PCI e workloop. 65 métodos extraídos, 61 corpos finais idênticos à base; quatro incorporam F11/telemetria. Diagnósticos históricos do serviço PCI e novas famílias continuam pendentes. |
| F11 | Política implementada para AR9287 HT20; confirmação física pendente | 183 países, país/pares EEPROM, interseção de canais/EIRP, CTL específico, NO-IR preservado, calibração/targets/antena/duas cadeias e teto de 10 dBm. Configurador --country, canais 12/13 condicionais e falhas anteriores ao TX. Sem expansão automática, canal 14 ou 5 GHz. |
| F12 | Próximo bloco, ainda parcial | Parada/reset/wake existentes foram movidos sem mudar seus corpos. Falta registrar o ciclo de energia por dispositivo e completar sua coordenação com IOPCIFamily. Não se usaram métodos privados nem escritas ASPM/PMCSR especulativas. |
| F14 | Pendente | Credenciais ainda são PMK no plist/bundle configurado. IOUserClient com controle de acesso, ferramenta/app e Keychain não fazem parte da 0.0.61. |
| F13 | Pendente além do perfil fixo | Canal/BSSID fixos, ERP/WMM/HT acompanhados. Scan multicanal, CSA, roaming e powersave seguem etapas futuras, dependentes da política e do ciclo de vida. |
| F07 | Revisão de desempenho pendente | Na 0.0.60, MCS0 concentrou 54,6% do contador de tentativas HT por MPDU. Isso não mede tempo de rádio e não prova sozinho a causa de 20/4 Mbps. A política de taxas não foi alterada nesta revisão. |
| F08 | Primeiro caminho HT20 validado no hardware da 0.0.60 | HT/WMM, BA e agregação TX/RX confirmados, sem MIC/replay no log. Quatro ACs, HT40, SMPS dinâmico e TX A-MSDU continuam fora. |
| F09 | Aberto | Na 0.0.60: 47.437 pacotes / 59.179.109 bytes submetidos ao BSD com errno 0; ifnet_stat e netstat RX zero. Não há compensação artificial nem declaração de correção nesta revisão. |
| F17 | Ampliado | 72 C++/3 Python e geração regulatória verificável; 26 executáveis ASan/UBSan, 18 unidades com headers reais, checagem ABI BSD, objetos separados e stack exploratório. Xcode/link, RF e carga físicos da revisão pendentes. |

As correções F01–F06, F10 e F16 da base permanecem. Mapeamentos não são liberados com DMA incerto; país/regdb não concedem lease de MMIO ou autorização de TX sem IQ/segurança. Uma tabela de potência válida continua sendo um plano, não prova de operação.

## Critério para o checkpoint

Compilar e carregar 0.0.61 no mesmo AR9287, país BR/canal 1/20 MHz; confirmar EEPROM CN, CTL ETSI=48, potência aplicada sem aumento do teto, associação e tráfego. Isso valida a informação EEPROM real que os testes sintéticos não conseguem substituir. Em seguida, o bloco F12 pode mudar energia sem misturar uma eventual falha de seleção regulatória com uma falha de wake/reset.
