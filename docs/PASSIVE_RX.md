# Atualização 0.0.48

O modo RX passivo continua disponível e não habilita TX. A manutenção NF/IQ foi corrigida; os slots agora têm capacidade útil 4092 bytes em páginas de 4096. O novo modo de estação é uma configuração separada, com TX/enX/MLME, descrita no README e RELEASE_NOTES_0.0.48.md. As seções abaixo são o registro histórico da 0.0.47; seus trechos sobre inexistência de TX/interface/wake não descrevem o perfil de estação novo.

# AR9287: contrato da captura passiva

## Sessão contínua, reuso e manutenção (0.0.47)

O modo contínuo é um opt-in adicional: `Ath9kExperimentalAR9287ContinuousRX`. O helper `enable-continuous-rx.sh` habilita também as quatro opções RF/PHY/calibração/passive RX. O helper limitado e o de calibração desligam o opt-in contínuo. Todos são distribuídos desativados.

A sessão não termina aos 32 segundos ou ao consumir 1.024 descritores. Seu cursor de banco é separado do total acumulado de 64 bits. Em RXEOL, fim do banco ou manutenção NF, `recyclePassiveRX()` desativa IRQ, para/verifica IRQ/DMA/PCU/BME, sincroniza para CPU e drena todos os DONE restantes. Só então limpa o banco, copia a imagem validada com link final nulo e sincroniza para o dispositivo. `AR9002RXEngine::restart()` exige a prova de parada completa, ausência de falha anterior e novos gates PCI/BME-off. Preserva evidência acumulada de ISR e mantém o perfil AR9287 legacy.

A mesma memória/mapeamento permanece preparado até o encerramento. Não há alocação/remapeamento por ciclo. O PHY e a sessão IQ continuam vivos; deadlines não são reiniciados por troca de banco. O fallback conserva a event source e os domínios HIF mascarados no novo start. Se a pausa não puder provar segurança, não apaga nem reutiliza descritores e conserva memória/IOVM mesmo após nova tentativa de limpeza.

Este método cria pequenas lacunas de recepção. Não implementa o relink Linux de descritores com DMA ativo; a sincronização do mapeamento único ainda é de todo o banco. Reposição sem essas pausas exige mudar a granularidade de propriedade/sincronização. O protocolo atual prioriza a prova explícita de BME-off antes de qualquer escrita da CPU no banco.

NF é solicitado aproximadamente a cada 30 segundos sem IQ concorrente. `collect()` atualiza o histórico de cinco amostras do mesmo canal/reset; a mediana é carregada durante pausa verificada e outra medição é iniciada. O transporte NF permite só CCA0/CCA1 e bits NF de AGC, com BME desligado. Pendência tem timeout monotônico de 30 segundos; acesso inválido, valores fora dos limites AR9287 ou falha de load encerram a sessão.

IQ pode repetir sob a mesma concessão RX; o proprietário agenda outra tentativa 30 segundos após a conclusão, ou cinco segundos após um timeout recuperável. Só consulta pelo timer. Antes de iniciar, verifica NF não pendente. `IQValid` significa que as duas correções da última medição válida estão aplicadas neste canal/reset; uma nova medição pode ter `IQComplete = No` com `IQValid = Yes`. Timeout não cria validade. O caminho recuperável só continua depois de limpar DO_CAL e confirmar readback; um bit preso, erro de acesso/cleanup ou dados inválidos encerra RX. O modo limitado mantém timeout fatal.

Novos diagnósticos no README distinguem estado atual do motor de uma pausa anterior verificada. `DescriptorsConsumed = IRQDescriptorsConsumed + WatchdogDescriptorsConsumed + RecycleDescriptorsConsumed`; os contadores não confundem drenagem após stop com entrega IRQ. NF refresh e rearm não reiniciam totais, lista de BSSIDs nem o relógio da sessão.

A sessão termina por stop do serviço, energia ou erro. Não há retomada automática no wake nem outra programação RF sem power cycle. TX/ACK/CTS continuam bloqueados, sem interface de rede. Os testes físicos da 0.0.46 validaram IQ nas duas cadeias e stop; os reusos e manutenção da 0.0.47 ainda precisam de teste nativo.

Fontes primárias: Linux fixado abaixo, `recv.c` para link final nulo, `mac.c/ar9002_mac.c` para RXD/ISR e `calib.c/ar9002_calib.c` para NF e timeout periódico; [OpenBSD athn.c](https://github.com/openbsd/src/blob/master/sys/dev/ic/athn.c) para exemplo de repetição ADC/IQ de 30 segundos; Apple IODMACommand para sincronização/mapeamento preparado. O intervalo é política deste experimento, não equivalência integral com a manutenção Linux.

## Ordem IRQ, fallback e janela IQ (0.0.46)

A 0.0.45 confirmou 215 beacons de três BSSIDs, banco de 256 descritores esgotado em cerca de dez segundos e parada segura sem retenção. A IQ foi cancelada antes do deadline de 30 segundos. Os 204.406 callbacks sem causa reconhecida não comprovam IRQ funcional.

O Linux `ath_isr()` lê/reconhece ISR por `ath9k_hw_getisr()` antes de chamar `ath9k_hw_kill_interrupts()`. Nosso adaptador fazia o inverso. A nova transação `claimAndMask()` reconhece primeiro e mascara IER depois, somente se houver causa RX. A hipótese é que desligar IER antes da leitura de HIF escondia MAC_IRQ, deixando ISR pendente para o rearm seguinte. O modelo reproduz essa dependência; a confirmação física está pendente.

Callbacks sem causa retornam sem drenar DMA, consultar IQ ou rearmar MSI. Após 64 consecutivos, desativa-se a event source e mascaram-se/verificam-se os cinco domínios legacy; a sessão continua pelo watchdog. Nesse modo o proprietário RX pode ler/limpar ISR diretamente no MAC acordado, com HIF mascarado. Falha de acesso/máscara ainda causa parada. Callbacks já enfileirados em fallback só atualizam a contagem de espúrios. Não há reinício IRQ automático.

`IRQServiceMode`, `IRQPollingFallback`, `IRQCalls`, `IRQEvents`, `IRQSpurious`, `IRQUnclaimedStreak`, `IRQOwned` e `IRQObservedISR` identificam entrega e reconhecimento. `IRQDescriptorsConsumed` e `WatchdogDescriptorsConsumed` separam a origem da drenagem; `ObservedISR` acumula ambos, enquanto `LastISR` é apenas a última amostra. `LastAsyncCause/LastSyncCause` registram HIF. `IRQOwned` permanece zero se a captura depender somente do timer.

IQ só é consultada pelo timer de 20 ms, nunca pelos callbacks IRQ. O deadline segue em 30 segundos após início; o limite global da captura segue em 32 segundos. O banco de 1.024 descritores aumenta a chance de manter RX durante essa janela, sem garantir que haja amostras adequadas. `IQTimerPolls` registra as consultas. O snapshot acrescenta acumuladores brutos I/Q/correlação das duas cadeias; DO_CAL deve limpar e dados válidos devem gerar as duas correções antes de declarar IQ completa. O bitmap de validade tem agora 21 posições.

Os erros de descritor separam CRC, PHY, decriptação, MIC, FrameOK ausente, comprimento/encadeamento, corrupção/taxa e outros. Categorias de bits podem se sobrepor; o total conta cada descritor rejeitado apenas uma vez. `RateCounts` guarda códigos brutos dos frames válidos, sem convertê-los em Mbps nem tratá-los como evidência de amostra IQ.

Referência primária da ordem: [Linux main.c, ath_isr](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/main.c).

## Banco IRQ legacy do AR9287 (0.0.45)

O log físico da 0.0.44 mostrou `PrerequisiteMask=0`, 714 linhas INI, AGC/NF concluídos e falha RX em `0x40D4`. Esse endereço estava na máscara e no readback obrigatório do banco prioritário que havíamos importado do fluxo AR9300. O Linux `ath9k_hw_init_interrupt_masks()` só reinicializa o banco `AR_INTR_PRIO_*` na condição AR9300 2.0 ou posterior. O HAL legacy AR5416/AR928x usa os controles MAC/HIF comuns.

O proprietário AR9287 agora mascara e verifica cinco controles: IER (`0x0024`), ASYNC_ENABLE (`0x403C`), SYNC_ENABLE (`0x402C`), ASYNC_MASK (`0x4030`) e SYNC_MASK (`0x4034`). Não lê nem escreve `0x40C4`, `0x40C8`, `0x40CC` ou `0x40D4`; esses endereços também foram retirados da lista de escrita permitida pelo adaptador. Essa escolha de registradores é independente de a interrupção PCI usar MSI ou INTx. O suporte MSI mantém o controle legacy `AR_PCIE_MSI=0x4094`. Na 0.0.45 a captura física funcionou pelo watchdog com MSI configurado, mas nenhum callback teve causa reconhecida; isso ainda não valida entrega IRQ.

Não foi removida a verificação de parada: IER/HIF conhecidos devem confirmar máscara, RXE deve limpar, PCU deve ficar idle, a observação DMA deve ser válida e BME deve estar desligado. Somente a exigência sobre o banco de outra geração foi removida. Um IER que ignora a desativação continua causando erro, parada não verificada e retenção de buffers.

Os novos diagnósticos conservam a primeira falha mesmo que a limpeza apresente outro erro: etapa, operação, offset, leitura observada, alvo, máscara e validade dos valores. Também distinguem falha de início de falha surgida no stop e publicam as verificações individuais de IRQ, DMA, PCU e BME. `StartGate` identifica os pré-requisitos da passagem ao RX; `BusMasterAttempted` e `DMAStartAttempted` indicam até onde a tentativa chegou.

Os testes simulam o banco prioritário como não implementado: escritas ignoradas e leituras não zero ou padrões inválidos. Confirmam ausência de acesso a ele durante início, interrupção e parada, tanto em MSI quanto em INTx; erros em registradores legacy válidos continuam bloqueando o fluxo. O modelo que executa o adaptador macOS também preserva sentinelas nesse banco e confirma que sua lista de escrita recusa esses endereços.

Referências primárias: [Linux hw.c, inicialização das máscaras](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/hw.c), [FreeBSD ar5416_interrupts.c, controles legacy](https://github.com/freebsd/freebsd-src/blob/main/sys/dev/ath/ath_hal/ar5416/ar5416_interrupts.c) e [QCA ar5416reg.h, MAC/HIF e MSI legacy](https://github.com/qca/open-ath9k-htc-firmware/blob/master/target_firmware/wlan/ar5416reg.h).

## Registro MSI e PCI Command (0.0.44)

O `IOPCIMessagedInterruptController::registerInterrupt()` da Apple chama `enableDeviceMSI()`, que ativa tanto Bus Master (`0x0004`) quanto INTx Disable (`0x0400`). Isso pode ocorrer mesmo com a event source desativada. Na 0.0.43 o efeito acontecia antes da entrada INI e fazia o guardião correto de BME-off recusar a inicialização.

A 0.0.44 verifica RX/TX inativos antes do registro e desliga BME em todos os resultados de criação/anexação da IRQ, antes da INI. Mantém os outros bits PCI e a configuração MSI. O comportamento do sistema é reproduzido nos testes: `0x0002 → 0x0406 → 0x0402`. O último valor mantém memory decode e INTx Disable, com BME desligado. BME só é reativado pelo proprietário RX na sua sequência de início, após verificar os recursos e os pré-requisitos.

`Ath9kPassiveRXPCICommandBeforeIRQ`, `AfterIRQ` e `AfterQuiesce` conservam essas amostras; `Ath9kPassiveRXPCIQuiescedForINI` registra a verificação. `Ath9kIntegratedINIPrerequisiteMask/PrerequisiteBlocker/PCICommandAtEntry` identificam o que impediu a preparação, e o estado BME é lido do PCI Command físico. Se não for possível verificar BME desligado ou RX/TX inativos, não se entra na INI; os buffers/mapeamento são retidos e um power cycle é exigido.

Fonte primária: [Apple IOPCIMessagedInterruptController.cpp](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIMessagedInterruptController.cpp), `registerInterrupt()` e `enableDeviceMSI()`. O log físico da 0.0.44 confirmou a sequência PCI e a liberação da INI após essa correção. `InitialRTCAwake = No` sozinho não indica uma falha de power-on.

## Propriedade e sequência

`Ath9kPCIPassiveRX.cpp` é o proprietário exclusivo do DMA. Antes de entrar no gate do workloop, aloca memória, prepara `IOMemoryDescriptor` e `IODMACommand`, consulta o `IOMapper` do dispositivo e obtém segmentos IOVM de 32 bits. Não converte endereços virtuais ou físicos de CPU em endereços PCI. Há 1.024 descritores em slots de 128 bytes e 1.024 buffers de 2048 bytes (2.228.224 bytes de banco DMA); cada região usada deve caber em um segmento mapeado. Os slots não atravessam páginas de 4 KiB. O último link é zero.

Somente recursos preparados com IRQ anexada autorizam a preparação AGC/NF a manter o PHY ativo. Caso contrário o comportamento da 0.0.42 é preservado: AGC/NF, IQ adiada e PHY desligado. Erros de preparação sempre desligam o PHY, mesmo com a nova opção habilitada.

Sob o mesmo workloop, o controlador verifica filas TX inativas, PHY ativo e BME desligado; mascara interrupções; bloqueia RX e ACK/CTS; configura endian/burst/FIFO/modo station/filtro de beacon; limpa causas pendentes e programa RXDP. Só então ativa Bus Master, RXE, roteamento IRQ e libera RX_ABORT/RX_DIS. A lista de escrita permite apenas registradores RX/HIF; não permite filas TX. As escritas IQ com BME ativo têm uma lista separada de três registradores. O transporte da preparação INI continua recusando BME ativo.

A IRQ e o watchdog de 20 ms drenam no máximo 32 descritores por chamada. A sincronização DMA para CPU precede leitura de DONE, comprimento, FCS e bytes. Somente depois do primeiro frame DONE/FCS válido o proprietário chama `startIQOnRX()` com a concessão de DMA ativa e o histórico NF deste canal/reset. O deadline global de 32 segundos não é estendido por interrupções. No modo limitado não há escrita da CPU no banco após transferir sua propriedade. No modo contínuo, escrita e sync CPU→dispositivo só ocorrem após parar/verificar DMA/PCU/IRQ/BME, conforme o protocolo acima.

A captura publica até 16 BSSIDs distintos, contagem de beacons por BSSID e erros. `AdvertisedChannel` pode estar ausente ou divergir da frequência sintonizada; o anúncio não altera RF. RSSI bruto é um indicador de hardware de 8 bits, não uma potência dBm. SSIDs não ASCII são substituídos por `?` na exibição.

## Encerramento

No modo limitado, consumo dos 1.024 descritores ou 32 segundos encerram a sessão. No contínuo esses eventos não encerram RX; erro, parada do serviço ou transição de energia encerram ambos. O procedimento desativa a event source, cancela o timer, cancela IQ pendente, mascara IER/HIF, bloqueia PCU/ACK/CTS e emite RXD. Verifica RXE limpo, estado RX idle e observação DMA sem a condição de travamento legacy. Em qualquer resultado tenta desligar BME e verifica o PCI Command físico; depois desativa PHY.

O limite de espera pela parada é 10 ms mais 100 us de drenagem. Sem confirmação de parada, o driver marca cleanup failure e preserva memória wired e mapeamento IOVM. Eles não são liberados quando há possibilidade de escritas DMA pendentes. É uma retenção limitada deste experimento até power cycle. A IRQ é desvinculada antes de liberar o workloop ou BAR. O notificador de energia é removido fora do gate para não bloquear um callback que espera o mesmo gate.

Após qualquer programação RF, a política anterior de power cycle continua aplicável. Não há rollback de registradores analógicos nem reinício automático após wake.

## Limites desta etapa

O modo limitado usa banco finito e pode terminar antes de IQ completar; isso cancela IQ e mantém `IQComplete = No`. O contínuo reutiliza o banco por stop/rearm, sem reiniciar a janela IQ, mas ainda tem pausas de recepção. Watchdog pode receber frames mesmo que a entrega IRQ esteja incorreta: por isso `IRQOwned/IRQObserved` é uma evidência independente.

Faltam reposição de descritores sem parar DMA, varredura de canais, recuperação de erros em produção, retomada após wake, integração de rede macOS, associação, chaves, TX e controle regulatório para TX. Esta versão mantém TX proibido e não cria uma conexão Wi-Fi.

## Fontes primárias

Linux ath9k fixado em `2687c848e57820651b9f69d30c4710f4219f7dbf`:

- [mac.c: RXD, interrupções e filtro PCU](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/mac.c)
- [ar9002_mac.c: RX legacy, ISR W1C e descritores](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/ar9002_mac.c)
- [recv.c: ordem de início e link final](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/recv.c)
- [hw.c: DMA/FIFO e MSI](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/hw.c)
- [ar9002_calib.c: IQ depois de RX](https://kernel.googlesource.com/pub/scm/linux/kernel/git/torvalds/linux/+/2687c848e57820651b9f69d30c4710f4219f7dbf/drivers/net/wireless/ath/ath9k/ar9002_calib.c)

Apple: [IODMACommand.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IODMACommand.h), [IOMapper.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IOMapper.h), [IOBufferMemoryDescriptor.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IOBufferMemoryDescriptor.h), [IOInterruptEventSource.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IOInterruptEventSource.h), [IOPCIDevice.h](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOKit/pci/IOPCIDevice.h) e [RootDomain.h](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/pwr_mgt/RootDomain.h).
