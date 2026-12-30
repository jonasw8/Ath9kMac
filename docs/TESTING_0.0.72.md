# Testar 0.0.72 / Connectivity 0.1.5

Os diagnósticos recebidos já registram a falha da 0.0.70; não é necessário repeti-la para começar este teste. O app permanece na **0.1.5**, em projeto separado.

## Compilar e carregar

Na nova pasta do projeto:

```sh
sh scripts/build-macos.sh
```

Feche o app. Como a versão antiga já deixou DMA retida, faça o desligamento completo com retirada de energia usado nos seus testes. Não force unload/liberação de buffers da sessão bloqueada. Após iniciar no macOS, confirme que uma versão antiga não foi carregada automaticamente e carregue a nova:

```sh
sudo kmutil load -p "$PWD/build/Release/Ath9kMac.kext"
kmutil showloaded | grep 'br.com.jonasw8.driver.ath9kmac'
```

A versão carregada deve ser **0.0.72**. Abra o Connectivity 0.1.5.

## Teste de estabilidade

1. Mantenha o mesmo AP/canal 1/20 MHz. A coleta anterior já estava sem HT40, hardware CCMP TX e autenticador externo; mantenha essas opções desligadas no primeiro teste.
2. Conecte por WPA2, confirme DHCP e navegação. Alterne transferência de dados e períodos sem tráfego. Como o intervalo RX registrado na coleta anterior superou uma hora, mantenha este teste por pelo menos 90 minutos. Velocidade não é o critério desta correção.
3. Depois, teste Buscar redes, Cancelar e Desconectar/Reconectar. A correção TX da 0.0.71 está incluída. Teste repouso separadamente e anote em qual ação surgiu uma falha.
4. Colete mesmo se funcionar. Não é necessário provocar divergências para o teste ser válido; contadores zerados significam que o caso não ocorreu.

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.72-radio.txt"
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.72-controle.txt"
```

Se cair, colete imediatamente, antes de desligar/recarregar. Informe a ação e quanto tempo permaneceu conectado.

## Contadores novos

| Chave `Ath9kPassiveRXSnapshot…` | Significado |
| --- | --- |
| AttemptLimit | Máximo de três aquisições por chamada |
| Retries | Tentativas adicionais após uma imagem contraditória |
| Recovered | Chamadas que adquiriram imagem válida após retry |
| Deferred | Chamadas que voltaram a InProgress após divergência, sem usar metadados/payload não adquiridos |
| Exhausted | Chamadas que esgotaram as três aquisições com imagem sem DONE; falha preservada |
| LastIndex / LastProbe / LastImage / LastAttempts | Último descritor divergente, seus status e número de tentativas; são evidência histórica |

Retries/Recovered podem crescer com a conexão ativa. Deferred não autoriza entrega ou reposição por si só. Exhausted, poison ou leitura curta continuam podendo bloquear o rádio. Um `RXDMAResetProofVerified=Yes` de um reset anterior não substitui a prova de parada atual.
