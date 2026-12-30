# Validação — 0.0.51

Data: 11/11/2026. Ambiente Linux, GCC/G++ 14.2; sem Mac nem AR9287 disponíveis.

## Base e referências

- Base entregue 0.0.50, SHA256 `cea0c97c7e0abd63a286c5843b702699009280b0a9356c1d46bd1dcf6b66b739`: seus 233 arquivos foram conferidos byte a byte antes da edição.
- Linux ath9k commit `2687c848e57820651b9f69d30c4710f4219f7dbf`, `mac.c:ath9k_hw_stopdmarecv`, `recv.c:ath_stoprecv`, `calib.c:ath9k_hw_loadnf` e sequência de reset/PLL em `hw.c`. O retorno Linux é combinado com o sinalizador de reset; a revisão não traduz a assinatura de DMA preso como idle.
- A assinatura reproduzida nos modelos vem do diagnóstico físico da 0.0.50: RXE/RXD em 0x24 e DMA em 0x281c0. Dados de rede, credenciais e tráfego reais não são incluídos nos testes ou no ZIP.

## Resultados locais

- `scripts/run-host-tests.sh`: 48 executáveis C++ e dois testes Python aprovados. Inclui regressões RF/potência, IEEE CCMP, WPA2 e adaptadores macOS reais contra PCI/DMA simulados.
- Novo adaptador de recuperação: três intervalos NF com TX em voo preservam link, BME e banco; assinatura exata é reconhecida, buffers continuam mapeados, reset precisa de prova física simulada e uma nova INI/NF/generação permite RX novamente sem novas alocações DMA.
- Caso de repouso entre prova de reset e callback INI: cancela a continuação antiga; wake passa pela inicialização operacional com nova geração.
- Oito casos negativos mantêm ambos os mapeamentos: reset que não limpa RXE/DMA, leitura poison, BME preso, TX preso, limite de tentativas, identidade inválida após reset, timer indisponível e outra assinatura DMA. Não há rearm com evidência incompleta.
- Os 104 pontos de falha de startup e 104 de restart do RX engine continuam cobertos. A assinatura 0x1c0 tem teste separado de classificação rápida, sem falso sucesso de stop.
- Análise de APIs com libclang/cabeçalhos reais MacKernelSDK, alvo x86_64 Darwin e flags kernel: 14 unidades, zero warnings/erros. Relatório em `native-header-check-0.0.51.json`; não é build/link Mach-O.
- Scripts/plist/projeto: versões, 14 fontes existentes, sintaxe shell/Python, dependências preservadas e perfil distribuído sem credenciais conferidos.

ASan/UBSan: seis executáveis aprovados após os ajustes finais (RX engine e adaptadores passivo, contínuo, estação, WPA2 e recuperação DMA), incluindo o callback INI adiado e os oito casos negativos. Flags -O1, -g, -fsanitize=address,undefined, -fno-omit-frame-pointer e interrupção no primeiro erro. LeakSanitizer fica desativado porque os mocks IOKit não modelam destruição/refcount de todos os objetos. Não é auditoria de vazamentos, concorrência ou DMA físico.

## Limite de evidência

O log da 0.0.50 comprovou recepção CCMP/Ethernet, mas terminou com link inativo e sem IPv4. A implementação 0.0.51 ainda precisa de compilação/carga no Mac e ensaio de mais de 60 segundos. Modelos de reset não garantem que a placa física aceite o mesmo reset nem que o problema deixe de ocorrer. Recuperações frequentes e velocidade precisam de medição; HT/agregação/roaming continuam fora do perfil.
