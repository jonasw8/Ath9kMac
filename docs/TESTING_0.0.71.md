# Testar a recuperação da 0.0.71

Use o mesmo Ath9k Connectivity **0.1.5**, em projeto separado. Não é necessário recompilar ou substituir o app por causa desta correção.

## Primeiro: capturar o erro atual

Com a versão que apresentou o bloqueio ainda carregada, execute na pasta do projeto da kext:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-radio-erro.txt"
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-controle-erro.txt"
```

Anote se a falha ocorreu na primeira conexão, durante o tráfego, após uma busca, ao reconectar ou depois do repouso. A mensagem `radio-requires-power-cycle` é uma proteção genérica: os campos de falha, parada e reset permitem identificar a causa anterior. Colete antes do desligamento, pois o estado anterior será perdido.

## Compilar e começar com hardware limpo

Na nova pasta da kext, compile:

```sh
sh scripts/build-macos.sh
```

Feche o app. Como a versão antiga já deixou o rádio bloqueado, faça o desligamento completo/power cycle que você já utiliza no desktop. Não force unload nem liberação de buffers com DMA retida. Após ligar no macOS, confira se uma cópia antiga não foi carregada automaticamente antes de carregar a nova.

```sh
sudo kmutil load -p "$PWD/build/Release/Ath9kMac.kext"
kmutil showloaded | grep 'br.com.jonasw8.driver.ath9kmac'
```

A versão carregada deve ser **0.0.71**. Um build bem-sucedido não substitui essa conferência. Abra o Connectivity 0.1.5.

## Sequência curta

1. Mantenha o JONAS no canal 1/20 MHz. No primeiro teste, deixe HT40, hardware CCMP TX e autenticador externo desmarcados. Conecte com WPA2 e verifique DHCP, gateway e tráfego por dez minutos.
2. Com tráfego em andamento, desconecte e reconecte pelo app três vezes. Verifique nova associação/handshake, retorno do IP e ausência de `radio-requires-power-cycle`.
3. Conectado, execute uma busca em segundo plano; depois teste Cancelar e Desconectar. Verifique retorno ao canal principal ou idle, conforme a ação, sem link falsamente ativo.
4. Só após a sequência anterior, teste novamente os recursos opcionais utilizados antes da falha. Repouso/retorno é um caso separado: esta correção não acrescenta uma exceção TX à parada de energia.

Colete após o teste ou imediatamente após uma nova falha:

```sh
sh scripts/collect-rf-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.71-radio.txt"
sh scripts/collect-control-diagnostics.sh > "$HOME/Desktop/ath9k-0.0.71-controle.txt"
```

O caso corrigido pode publicar `Ath9kRXDMAResetReason=tx-pending-after-quiet-abort` ou `rx-0x1c0-and-tx-pending-after-quiet-abort`, acompanhado de prova de reset válida e incremento dos contadores controlados. Uma parada normal não precisa provocar reset de recuperação nem aumentar esses contadores. Se a prova falhar, buffers retidos e bloqueio continuam sendo o resultado esperado; envie os dois arquivos antes de um novo power cycle.
