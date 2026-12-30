# Validação — 0.0.54

Data: 11/11/2026, horário do usuário. Ambiente Linux, GCC/G++ 14.2; sem Xcode nem AR9287 físico.

## Base e evidência física

Base 0.0.53, SHA256 `1bb89d0fcfaa7a75e1c3b81de172e2e9c4501456aa51e0a63b061d20fee85db3`. Os 254 arquivos foram comparados byte a byte com o ZIP entregue antes da edição. Esta revisão usa outra árvore; os arquivos de versões anteriores e o nome do adaptador foram preservados.

O diagnóstico físico `atk9k-0.0.53.txt` e a saída do helper fornecida pelo usuário mostram:

| Evidência | Valor | Consequência |
| --- | --- | --- |
| IPv4 pelo DHCP | Atribuído | O caminho de dados chegou a transportar a configuração de rede |
| Ethernet RX / TX com ACK | 4.196 / 3.773 | Tráfego bidirecional funcionou antes da falha |
| MIC inválido | Zero | O diagnóstico não aponta falha de integridade CCMP |
| Resets DMA tentados / comprovados / RX reiniciado | 8 / 8 / 8 | A recuperação foi executada várias vezes, refazendo sessões |
| Autorizações WPA2 / link ups | 7 / 7 | O driver voltou a autorizar tráfego após reinicializações |
| Motivo dos resets | `rx-dma-state-0x1c0` | As paradas do banco ainda atingiam a condição do hardware |
| RXORN / falhas de stop TX | Zero / zero | O dump atual mostra outra sequência em relação à falha anterior |
| Falha final | `rx-periodic-nf-load-failed` / `nf-load-timeout` | A carga NF de manutenção causou encerramento da última sessão |
| Registrador da falha NF | 0x9860 | Controle AGC/NF |
| Tempo da última sessão RX | 30.005 ms | Compatível com a manutenção periódica de 30 segundos |
| Stop final RX / TX | Não comprovado / comprovado | Cleanup voltou a encontrar RXE/RXD=0x24 e DMA=0x281c0 |

Os contadores acumulados não são uma contagem das quedas percebidas na interface gráfica. A última prova de reset é histórica: não comprova a parada que falhou no fim. O teste atribuiu IPv4, mas estabilidade e internet sustentada não foram demonstradas pelo dump.

## Referências e decisões

Linux ath9k, commit `2687c848e57820651b9f69d30c4710f4219f7dbf`:

- [recv.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/recv.c): `ath_rx_buf_link`, `ath_rx_buf_relink` e `ath_get_next_rx_buf`. A cadeia mantém cauda nula; `buf_hold` evita reinicializar o último descritor concluído antes que o hardware avance. A 0.0.54 segue essa retenção em vez de parar o banco em cada volta.
- [ar9002_mac.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/ar9002_mac.c): imagem RX e `ar9002_hw_rx_enable`. O RXE reabilita a cadeia ampliada após EOL.
- [calib.c](https://github.com/torvalds/linux/blob/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/calib.c): `ath9k_hw_loadnf` pode esperar RX/TX terminar. Em timeout, não carrega -50 sobre uma transferência ainda pendente, evitando recepção degradada. A revisão mantém bootstrap estrito com RX inativo, mas usa uma máquina de estados assíncrona para a manutenção ao vivo. O limiar de 250 ms é telemetria de atraso, não declaração de falha física.

Apple [IODMACommand.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IODMACommand.h) e [IODMACommand.cpp](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IODMACommand.cpp): `synchronize(Out)` pode copiar todo o intervalo preparado para memória indireta. Por isso não é usado sobre um banco RX ativo. `readBytes/writeBytes` transferem somente os trechos solicitados na memória efetiva do comando, inclusive via IOMapper. A implementação lê DONE antes do payload e usa barreiras de I/O entre imagem limpa, link e RXE.

O modo contínuo é selecionado no perfil de estação AR9287. O diagnóstico passivo mantém o banco finito e sua prova de parada/rearme. Nenhuma mudança converte uma parada RX-DMA 0x1c0 em sucesso; a recuperação existente continua exigindo isolamento e prova após reset.

## Resultados dos testes

`scripts/run-host-tests.sh`: **52 executáveis C++ e dois testes Python**, exit 0. Saída em `host-tests-0.0.54.txt`. Mantém os vetores independentes CCMP/WPA2, RF/potência, 2.880 imagens TX Linux, ANI, falhas de engine RX, calibração, repouso e recuperação das revisões anteriores.

### Novo modelo de RX contínuo

`test_macos_streaming_rx` executa os adaptadores macOS reais. O produtor acompanha os links DMA publicados e para na cauda nula, sem seguir o cursor de software. Ele recusa sobrescrever um buffer concluído e retém o último descritor como possível dono de prefetch. Observadores recusam publicação antes de copiar o payload ou reinicialização do último descritor ainda retido pelo produtor.

- Um caso usa memória coerente; outro usa backing separado, mantendo a visão CPU do banco desatualizada. Isso testa os acessos pelo comando DMA, não apenas ponteiros que funcionam quando não há memória indireta.
- Em ambos, primeira configuração TX ocorre sem RXD/BME-off. Uma rajada esgota a cadeia com TX pendente; RXE e relink recuperam EOL/RXORN sem abortar a transmissão ou perder a associação.
- Dois ensaios de **dez minutos simulados** entregam **58.800 quadros Ethernet CCMP**, com beacons do BSS, medição NF e uma carga atrasada por um segundo enquanto TX permanece pendente. Chaves, IQ válida e link são preservados. Nenhuma pausa de banco, reset DMA ou sincronização completa de memória RX ocorre no tráfego normal.
- O número de descritores repostos é igual ao de consumidos menos o último retido. Os mesmos dois mapeamentos RX/TX permanecem alocados.
- **Oito falhas**: leituras curtas de descritor/payload, publicação curta, link curto, store que altera o link e retorna erro, poison no status, poison ao procurar próximo quadro e metadado de ownership fora do banco. Com stop físico simulado preso, ambos os mapeamentos ficam em quarentena e não há reset genérico que esconda o erro.
- **Seis guards anteriores à escrita** recusam publicação com sessão inativa, lease ausente, transição de energia, recuperação incerta, BME desligado e índice inválido. Nenhum byte DMA é escrito nessas recusas.

Os testes da estratégia antiga de banco finito continuam explicitamente selecionando esse fallback; não representam o modo de estação padrão da 0.0.54.

### NF periódico

`test_ar9002_periodic_nf` mantém a transferência pendente por 1 ms, 250 ms e 30 segundos. Nenhuma escrita de maxCCA=-50 ou espera bloqueante ocorre antes de NF limpar. Após a conclusão tardia, restaura maxCCA e inicia a medição com NO_UPDATE_NF. Também cobre tentativa duplicada, poison, falha de escrita e regressão do relógio. Bootstrap e seus timeouts estritos continuam cobertos pelos testes existentes.

## Outras verificações

- Shims declarativos: adaptadores macOS aprovados com `-Wall -Wextra -Werror -pedantic`.
- Cabeçalhos reais MacKernelSDK, flags kernel e alvo x86_64 Darwin: **14 unidades**, zero diagnósticos. `native-header-check-0.0.54.json` é análise de API/sintaxe; não é link nem geração de Mach-O.
- Projeto/plist: fontes das configurações Debug/Release, x86_64/kext, versões 0.0.54/54, flags AES e dependências conferidos. Dez scripts shell e quatro arquivos Python analisados. SSID/BSSID/PSK vazios, estação/WPA2 e experimentos desativados no pacote. `project-check-0.0.54.json`.
- **ASan/UBSan: oito executáveis aprovados** — NF periódico, RX contínuo novo, RX contínuo por banco, RX passivo, estação, WPA2, recuperação DMA e fallback de RXORN. `sanitizers-0.0.54.json`. LeakSanitizer desativado devido aos refcounts/destrutores incompletos do mock; não é auditoria de vazamentos ou concorrência real.

## Limites e teste físico pendente

Não houve build/link Xcode ou ensaio no AR9287 nesta revisão. O produtor simulado não reproduz todas as regras de prefetch, ordenação PCI, latência de IRQ, repouso ou IOMapper do hardware real. A validação física deve iniciar após desligamento completo, confirmar o modo `held-descriptor-replenish`, testar tráfego por pelo menos cinco minutos e verificar que reposições aumentam sem crescimento rotineiro de paradas/resets.

Uma carga NF que nunca concluir continua sinalizada como pendente; não há sucesso inventado, carga conflitante de -50 ou desativação de IQ por mero atraso de 1 ms. A estabilidade e eventuais estados pendentes precisam de medição real. HT/MCS, agregação/Block ACK, HT40, roaming, regulação completa e integração nativa no menu Wi-Fi permanecem fora desta revisão.
