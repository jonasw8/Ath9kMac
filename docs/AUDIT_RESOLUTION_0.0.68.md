# Resolução da auditoria 0.0.67 → 0.0.68

| Achado | Correção | Evidência |
| --- | --- | --- |
| A67-01 — dado HT após rekey derrubava o rádio | Preserva tabela de taxas HT/flag e BA no fechamento temporário da porta. Descarta ciphertext RX pendente da chave antiga; M4 confirmado continua obrigatório. Desconexão real limpa os estados juntos. | `test_macos_ht_runtime` envia/conclui dado após M4, exige link/radio, PN avançado uma vez e BA preservada, DMA direto/indireto. |
| A67-02 — quirk RX virava falha permanente no repouso | Root/IOPM fazem quiescência antes de bloquear BAR/ack D3. PowerSuspend permite apenas assinatura conhecida com TX parado, isolamento e prova pós-reset; termina ocioso, sem INI/rearme/reuso nesse callback. | `test_macos_lifecycle_regressions`: duas ordens de PM; ambos os buffers/sync imutáveis até prova; wake com geração nova. Reset falho, outra assinatura e BME/TX presos retêm mapeamentos. |
| A67-03 — UserClient terminal parecia transitório | Teardown retorna NotAttached antes do controle nulo. Transporte fecha erros terminais; polling seguinte reabre provider. NotReady transitório mantém a sessão. UI invalida estado antigo. Sem repetição automática de mutações. | Cliente antigo antes/depois de liberar controle, respostas zeradas e teste C do transporte. SwiftUI real aguarda Mac. |
| A67-04 — Forget deixava PMK na quarentena | Forget/Disconnect apagam PMK/supplicant/CCMP e scratch CPU imediatamente, inclusive em D3. Bloqueiam dados novos e M4 cancelado. DMA retido permanece intacto. | PMK zero antes do tick mesmo com stop não comprovado; guardas de DMA preservados. |
| A67-05 — CTL não selecionado recusava bootstrap | RX de teto zero e TX final compartilham cfgCtl país/EEPROM. World/SD_NO_CTL continuam estritos. | Domínio selecionado válido/outro inválido, world, domínio selecionado malformado, NO-IR, US13 e limites de quatro bordas. CTLs físicos ainda pendentes. |
| A67-06 — diagnóstico misturava origem/tempo | Credencial app/legado correta; frequência, geração e instante próprios por observação BSS. | Caminhos de observação/publicação revisados e suíte dos adaptadores. |

WMM negocia independentemente de HT, inclusive legacy com WMM Information sem HT Capabilities. Retém quatro EDCA/ACM, classifica DSCP IPv4/IPv6 e VLAN PCP, mantém ordem por TID, prioriza controle/EAPOL e atende BE/BK/VI/VO com pesos limitados. Quatro QCU/DCUs usam EDCA/TXOP; toda prova de stop/idle inclui as filas possuídas. Outra fila pendente não pode tomar a exceção antiga do QCU0.

BA TX tem estado, token, SSN, timeout e DELBA por TID; no máximo uma negociação nova por turno. BAR/retry usam o TID correto. RX reorder passa de 16 para 64 posições por TID no recurso heap. O lote continua até 16 descritores e o agregado até 16 KiB/4 ms. Retry não recria ciphertext/PN.

A supervisão envia até três probes dirigidos antes do limite de perda; só resposta do BSSID/SSID/canal/segurança atual renova a atividade. Keepalive ocioso usa Null Data sem PN/autorização. RX Ethernet válido e dados TX confirmados renovam atividade. Os fixtures de beacon foram corrigidos para conter endereço de transmissor válido; não foram removidos guardas para aceitar quadros inválidos. A regressão de pipeline foi atualizada para a prioridade nova de EAPOL, mantendo a exigência de envio isolado.

Power save é **opt-in/experimental**. TIM valida AID/bitmap/DTIM; agendamento verifica idade, canal, geração, TSF consistente e overflow/wrap. Entrada exige ACK do Null PM=1 e ausência de TX/NF/IQ/quiet pendente. AR9287 usa o ramo Linux sem AUTOSLEEP: timers TBTT/TIM/DTIM e FORCE_WAKE_ON_INT. Wake força RTC awake antes de MMIO e limpa o bit PM de quadros autogerados. Dados/TIM causam Null PM=0 confirmado antes do payload. Falhas usam recuperação existente e não liberam mapeamentos sem prova. O app/CLI verificam capacidade; padrão desligado.

O proprietário PCI foi dividido em bringup, diagnósticos legados e ciclo principal. A extração inicial de 49 métodos foi comparada byte a byte; experimentos seguem desabilitados. O target contém 24 unidades, cada uma uma vez, sem outro matcher PCI ou família habilitada.

`collect-rx-accounting.py` correlaciona amostras filtradas da instância/interface, ifnet_stat publicado e linha Link do netstat. Calcula deltas e recusa geração/provider/contador reiniciado. Não corrige contadores por estimativa. O contrato ifnet_input foi conferido no [XNU Sequoia](https://github.com/apple-oss-distributions/xnu/tree/43a90889846e00bfb5cf1d255cdc0a701a1e05a4), tag `xnu-11417.140.69`. A causa física do RX BSD zero continua pendente.

A [matriz](../LINUX_PARITY.md) separa implementação, teste físico e recurso ausente. Scan ativo/background, roaming contínuo, HT40, TX A-MSDU, key cache, WPA3/PMF/EAP, WoWLAN, outros modos e chips continuam abertos. Não há resultado novo de velocidade.

## Estado dos Fx

| ID | Situação nesta revisão |
| --- | --- |
| F01–F06/F10 | Correções anteriores preservadas nos testes; validação RF/DMA nativa continua. |
| F07 | Controle adaptativo presente; Minstrel completo e otimização de velocidade pendentes. |
| F08 | WMM legacy/HT de quatro ACs, BA por TID/janela 64 e correção A67-01; HT40/TX A-MSDU e agregação contínua pendentes. |
| F09 | Aberto, com novo coletor correlacionado; exige medição BSD/netstat no Mac. |
| F11 | A67-05 corrigido no planejamento; CTL/canais físicos ainda precisam de coleta. |
| F12 | A67-02 corrigido e PS de estação opt-in implementado; energia física, idle-D3/WoWLAN pendentes. |
| F13 | Probing/keepalive/PS adicionados; scan foreground/CSA/reconexão preservados. Scan ativo/background e roaming contínuo pendentes. |
| F14 | A67-03/04 corrigidos; app separado 0.1.3. Build/Keychain/recarga nativos pendentes. |
| F15 | PCI bringup/diagnósticos extraídos; outras famílias continuam sem implementação operacional. |
| F16 | Frequência/geração por BSS e fonte de credenciais corrigidas; diagnóstico de WMM/BA/PS ampliado. |
| F17 | 90 C++/5 Python, 44 ASan/UBSan, 24 unidades em headers e 12 shims aprovados; link/hardware pendentes. |
