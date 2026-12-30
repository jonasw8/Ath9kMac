# Testes no Mac — kext 0.0.68 + Connectivity 0.1.3

Os pacotes contêm fontes e projetos Xcode separados. Compilação, link, carga, rádio real, Keychain/SwiftUI e callbacks IOPM precisam ser verificados no Mac. Os testes de host não substituem essa etapa.

## Primeiro ensaio

Use o roteador no canal 1/20 MHz já configurado e a opção **Economizar energia desligada**. Compile dentro de cada projeto:

```sh
# Pasta Ath9kMac
sh scripts/build-macos.sh
sh scripts/load-built-kext.sh
kmutil showloaded | grep -i ath9k
```

Confirme `0.0.68`, sem outra cópia carregada. Na pasta do Connectivity:

```sh
sh scripts/build-app.sh
open "build/Release/Ath9k Connectivity.app"
```

Selecione BR, busque redes, conecte e confirme associação, IP e navegação separadamente. Faça três desconexões/reconexões, três buscas completas e um cancelamento. A busca ainda é foreground e pausa a conexão; retorna com novo handshake. Não exige ajuste de potência nem teste de velocidade.

## Casos das correções

| Caso | Procedimento | Resultado esperado |
| --- | --- | --- |
| Pairwise/GTK rekey | Em um AP de teste, deixe ocorrer renovação de chave; mantenha ping/tráfego durante e depois. | M4 confirmado reabre a porta e o primeiro dado HT funciona; sem parada por tabela de taxas vazia, PN/replay incorretos ou reset desnecessário. |
| Repouso | Faça dez ciclos de repouso/retomada, alguns com tráfego. | D3 só após quiescência; wake faz nova preparação/IQ/associação. Sem retenção permanente para a assinatura conhecida. Erro desconhecido continua sendo erro real. |
| Teardown/recarga | Com o app aberto, descarregue a kext pelo fluxo de teste e carregue a nova cópia. | UI mostra adaptador indisponível sem manter link/IP antigos; consulta seguinte reabre o provider. Uma conexão não é repetida automaticamente. |
| Forget | Conecte com senha salva, clique Esquecer e depois tente conectar sem digitar senha. | Perfil/senha removidos e nova senha solicitada. A ausência de PMK em CPU é coberta no host; não exponha chaves em logs para verificá-la. |
| Canais/CTL | Faça busca completa com país BR; preserve diagnóstico dos canais recusados. | A busca termina nos canais cujos planos passam. 12/13 continuam condicionais à placa/política; não altere EEPROM ou potência para contornar recusa. |

Rekey/CSA dependem de um AP que ofereça esses controles. Mudança de canal, RF-kill e testes longos ficam para depois do primeiro ciclo estável.

## WMM e BA

Com HT20, use tráfego entre o Mac e uma máquina da LAN, depois algum tráfego de voz/vídeo/BE com DSCP quando disponível. Observe `Ath9kWMMFourACConfigured`, `Ath9kWMMAC0…3Submitted/Completed`, `Ath9kTXBAActiveTIDs`, `Ath9kRXBAActiveTIDs` e `Ath9kBAMaximumWindow`. **Nem toda aplicação marca DSCP**; uma AC vazia não prova falha. Uma janela anunciada de 64 também não prova um agregado de 64 MPDUs: o lote local continua limitado a 16.

Legacy pode negociar WMM sem HT/BA. U-APSD e TSPEC não são anunciados. Prioridade/latência e throughput não foram medidos fisicamente nesta revisão.

## Economia de energia experimental

Depois do ensaio inicial, desconecte, marque **Economizar energia (experimental)** e reconecte. O perfil anterior continua legível, e o padrão continua desligado. O CLI oferece `--power-save` em connect. Verifique períodos ociosos seguidos de tráfego de entrada e saída, tráfego multicast/broadcast e repouso do sistema:

```sh
ioreg -r -l -c Ath9kPCIDevice | grep -E 'Ath9kStation(PowerSave|RadioDozing|TIM|DTIM)'
```

Espere TIM válido, entradas/saídas confirmadas e contadores de doze/wake, sem crescimento de falhas. Uma consulta pode observar o rádio acordado entre períodos de doze. Não há promessa de redução mensurada de consumo. Se houver regressão, desmarque e reconecte; preserve o primeiro diagnóstico da falha antes de repetir o ensaio.

## Coleta do F9

Na pasta Ath9kMac, com a interface real do adaptador (no seu computador normalmente en4), execute:

```sh
python3 scripts/collect-rx-accounting.py --interface en4 --seconds 15 --output ath9k-0.0.68-rx.json
```

Navegue ou transfira um arquivo da LAN durante os 15 segundos. O JSON compara entrega do driver/frontend, ifnet_stat publicado e netstat, preservando identidade/geração e intervalo de coleta. Não captura pacotes nem credenciais. As leituras são sequenciais; estatísticas publicadas podem ter atraso. F9 só pode ser encerrado após analisar esses resultados no Sequoia.

Para estado do rádio/controle, use nomes distintos por momento:

```sh
sh scripts/collect-control-diagnostics.sh > ath9k-0.0.68-controle.txt
sh scripts/collect-rf-diagnostics.sh > ath9k-0.0.68-radio.txt
```

Se houver retenção com exigência real de power cycle, conserve os logs e faça o desligamento completo antes de outro ensaio. Não descarte mapeamentos nem tente limpar um erro de DMA apenas reabrindo o app.
