# Validação — 0.0.55

Data: 12/11/2026, horário do usuário. Ambiente Linux, GCC/G++ 14.2; sem Xcode nem AR9287 físico.

## Base e evidência

Base 0.0.54, SHA256 `e4305801f61c712a89240038bd3583443507c578046e33b4164662340261a9ec`. Os 263 arquivos da base foram conferidos contra o ZIP antes de criar uma árvore separada. A árvore e o pacote anteriores permanecem disponíveis.

O diagnóstico fornecido `ath9k-0.0.54.txt` mostra a versão 0.0.54, en4 ativa com IPv4 192.168.0.12, estação associada e autorizada, IQ válida e sem falha atual. O usuário confirmou ausência de quedas e relatou lentidão. TX: 331 submitted/completed, 329 ACKs, duas falhas e zero timeout. TX de dados no instante da coleta: código 0x18, 11 Mbps CCK. RX incluiu 173 quadros de código 0x0c, 54 Mbps OFDM. Ethernet RX/TX: 321/327. O contador global de 734 CRCs não identifica apenas a rede escolhida.

RX estava no modo `held-descriptor-replenish`, sem polling fallback, com 3.479 descritores consumidos, 3.475 repostos e nenhum RXORN. Existiam dois resets históricos comprovados, mas apenas um link up e uma autorização WPA2 no contador atual. Não tratamos os resets históricos como prova de uma queda nessa coleta. NF não estava pendente. Não foram fornecidos números de download/upload.

Também foi constatado no código o anúncio constante de 1.000.000 bit/s à camada Ethernet. Foi corrigido para a capacidade nominal legacy de 54.000.000 bit/s. Isso corrige informação de interface; não demonstra que o número anterior era um limitador de tráfego do macOS.

## Implementação e referências

Linux ath9k, commit de referência `2687c848e57820651b9f69d30c4710f4219f7dbf`:

- [ar9002_mac.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/ar9002_mac.c): `ar9002_set_txdesc` e processamento de status TX. A revisão programa tries/rates/chain masks/potências das quatro séries no descritor de 96 bytes, e usa FinalTxIdx do completion. A função original extraída em `tests/linux_reference/AR9002TXReference.hpp` foi mantida sem mudanças.
- [mac.h](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/mac.h): máscaras das séries, FinalTxIdx e DataFailCnt.
- [xmit.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/xmit.c): contabilização de tentativas das séries anteriores ao índice final. A telemetria da revisão é uma estimativa baseada no mesmo campo bruto final; não mede duração real ou ACKs de cada tentativa.

O controlador em `LegacyRateControl.hpp` é novo e simplificado, não um port do Minstrel/mac80211. Mantém estatísticas de sucesso por tentativa, média suavizada de probabilidade e preferência por sucesso/airtime com custos conservadores. Faz sondagens a cada quatro quadros no início e a cada 16 após os primeiros 128; escolhe somente taxas legacy anunciadas pelo BSS e não inferiores à taxa básica de segurança. Fallback inclui a taxa básica e tem no máximo quatro séries/sete tentativas totais. A escolha não anuncia HT, MCS, WMM ou agregação.

O adaptador mantém um descritor TX em voo. Armazena o plano pertencente a esse descritor, aceita índices finais somente dentro das séries programadas e associa os ACKs à taxa correta. Não trata erros de FIFO/filtro/timer como perdas de RF para o aprendizado. Autenticação, associação e EAPOL continuam com uma série e sete tentativas; M4 só autoriza a porta após ACK válido.

`networkOutputStatus` preserva o IOReturn do backend. A fila Ethernet retorna Stall somente para NoResources; erros permanentes descartam o quadro e incrementam outputErrors. O wrapper booleano permanece para clientes anteriores. A correção evita que um quadro não encapsulável fique repetidamente bloqueando a cabeça da fila.

Os bytes RX contam chamadas ao sink Ethernet, antes de possíveis descartes na implementação do sink; bytes TX contam aceitação pela fila, antes do completion físico. As amostras de bits/s usam esses deltas e o tempo efetivo entre publicações. Não são um benchmark WAN, taxa PHY, prova de ACK de todos os bytes TX ou substituto dos contadores do macOS.

## Resultados

- `scripts/run-host-tests.sh`: **55 executáveis C++ e dois testes Python**, exit 0; saída em `host-tests-0.0.55.txt`.
- **3.960 imagens adicionais** de descritor completo comparadas com a função original Linux: todas as combinações descendentes de quatro taxas, quatro comprimentos e uma/duas cadeias; potências variadas e séries 2/2/2/1. Índices finais 0–3 e rejeição de séries malformadas. As **2.880 imagens de uma série** dos testes anteriores continuam passando.
- Modelo portátil do controle: taxas exclusivas do peer, teto de sete tentativas, BSS somente CCK/OFDM, promoção em bom sinal, recuo e retorno após interferência simulada, completions/entradas inválidos.
- **Adaptador macOS real, backend PCI/DMA simulado:** 768 quadros de dados CCMP com promoção a 54 Mbps, recuo para no máximo 12 Mbps quando as taxas superiores deixam de obter ACK no modelo e retorno a 54 Mbps. Verifica bits do descritor, ACK de série alternativa, retries, isolamento de erro FIFO, backpressure, erro permanente, despertar da fila, contagem de bytes e amostra de bits/s. Zero parada de banco/reset/mudança de link durante esse ensaio. Não é teste de velocidade real.
- WPA2 com vetores independentes: M2/M4 continuam em série única. Completion artificial de M4 com índice alternativo é recusado e não autoriza a porta; ACK válido posterior segue o comportamento esperado. Replay/MIC, chaves, PN, entrega com resposta aninhada e quadros de vizinhos continuam cobertos.
- Regressão RX contínuo: duas simulações de dez minutos/58.800 quadros CCMP, memória coerente e indireta, produtor independente, NF atrasada com TX pendente, zero parada de banco/reset/queda de link e falhas DMA em quarentena. O algoritmo de RX e sua propriedade não foram alterados nesta revisão.
- Shims declarativos: `check-macos-adapter-syntax.sh` aprovado.
- Cabeçalhos reais MacKernelSDK com alvo x86_64 Darwin e flags kernel: **14 unidades, zero diagnósticos**; `native-header-check-0.0.55.json`. Análise de API/sintaxe, sem gerar ou vincular Mach-O.
- **ASan/UBSan: nove executáveis**, conforme `sanitizers-0.0.55.json`: controle de taxas, imagem multirate Linux, adaptador multirate, WPA2, RX contínuo, RX contínuo por banco, estação, recuperação DMA e overrun. LeakSanitizer desativado porque os refcounts/destrutores do mock são incompletos; não verifica concorrência PCI real ou vazamentos da kext.
- Projeto/plist: 14 fontes, configurações Debug/Release, versão 0.0.55/build 55, x86_64/kext, nova referência de header, flags AES, shell/Python analisados. Pacote sem credenciais, experimentos e WPA2 desligados, controle novo disponível por padrão. Registro em `project-check-0.0.55.json`.

## Escopo preservado e pendências

Não houve alteração de potência, canal, PHY, IQ, NF, ANI ou algoritmo RX para buscar velocidade. O número nominal publicado não provoca eventos de link a cada sondagem, e não deve ser interpretado como promessa de 54 Mbps de internet. A opção `Ath9kLegacyRateControl=false` permite comparação com o controle anterior, preservando o RX contínuo da 0.0.54.

A revisão não encerra toda a auditoria anterior. Continuam pendentes o tratamento RX de um descritor sem DONE seguido de sucessor concluído, um prazo máximo com recuperação segura para NF que nunca conclui e a integração da recuperação comprovada de DMA ao caminho de timeout TX em execução. Nenhum desses estados foi convertido artificialmente em sucesso ou teve sua quarentena relaxada. A distinção entre erro permanente de pacote e backpressure foi corrigida nesta revisão.

Continuam fora do perfil: negociação HT/MCS/WMM, A-MPDU/Block ACK/reordenação, múltiplos descritores TX simultâneos, HT40, roaming/scan multicanal, base regulatória completa, criptografia por hardware e menu Wi-Fi nativo. O passo físico é comparar download/upload na mesma rede/canal, conferir qual interface transporta o teste e recolher o novo diagnóstico depois de pelo menos cinco minutos. Build/link Xcode, desempenho e estabilidade da 0.0.55 permanecem pendentes no Mac.
