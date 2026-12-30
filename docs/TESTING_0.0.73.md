# Testar WPA3/SAE com kext 0.0.73 e app 0.1.6

## Carregar

1. Feche o Connectivity 0.1.6 para encerrar o autenticador e seu UserClient.
2. Na pasta nova da kext, compile `sh scripts/build-macos.sh`.
3. Descarregue a cópia 0.0.72 pelo procedimento habitual e carregue `build/Release/Ath9kMac.kext`. Confirme que `kmutil showloaded` informa **0.0.73**. Se a parada anterior estiver em quarentena/DMA retida, preserve os logs e use o desligamento completo já adotado nos testes; não force liberação de mapeamentos.
4. Abra o mesmo **Connectivity 0.1.6** e tente WPA3-Personal/SAE. Mantenha canal 1/20 MHz e, no primeiro ensaio, HT40/CCMP TX hardware desligados. PMF continua obrigatório para SAE.

## Progressão esperada

Busca/preparação dos canais, conclusão entregue ao autenticador, seleção do BSS, preparação do canal escolhido, IQ válida, troca SAE, associação e handshake/chaves/porta autorizada. A preparação de canais ainda provoca mudanças transitórias de estado. O critério é avançar para associação/autorização, não permanecer num ciclo de scans.

Os pedidos Commit e Confirm não devem gerar associações/resets novos entre si. A sessão WPA3 exige novo handshake; a correção não reutiliza a chave do perfil WPA2 anterior.

## Coletar após a tentativa

Na pasta da kext, mesmo se conectar:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.73-radio.txt"
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.73-controle.txt"
```

Se continuar desconectando, colete antes de recarregar/desligar. Na pasta separada do app, gere também `sh scripts/collect-auth-diagnostics.sh > "$HOME/Desktop/ath9k-sae.txt"`. Não envie a configuração privada `network.conf`.

## Contadores

| Chave | Interpretação |
| --- | --- |
| Ath9kExternalScanDoneEvents | Conclusões enfileiradas ao autenticador; deve crescer ao concluir buscas da sessão externa |
| Ath9kExternalScanSerial | Último serial de conclusão consumido pelo publicador de eventos |
| Ath9kExternalAuthRequests | Pedidos válidos recebidos pelo driver; não comprovam transmissão pelo ar |
| Ath9kExternalAuthPreparationPending | Há um quadro aguardando preparo/IQ para entrar na fila |
| Ath9kExternalAuthFramesQueued | Quadros de autenticação inseridos na fila; não significa ACK/aceitação pelo AP |
| Ath9kExternalAuthResponses / LastAuthStatus | Respostas recebidas do BSSID selecionado e último status informado; a verificação SAE é feita no autenticador |
| Ath9kExternalAssociationResponses / LastAssociationStatus | Respostas de associação e último status |

ScanDone sem AuthRequests indica que o autenticador ainda não escolheu/iniciou a autenticação. AuthRequests com preparação pendente aponta para preparo/IQ; FramesQueued sem respostas requer investigar transmissão/recepção e AP. Esses contadores orientam a análise, sem substituir o handshake real ou a autorização da porta.
