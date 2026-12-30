# Validação da 0.0.50

Data: 11/11/2026. Ambiente de teste Linux; sem Mac/AR9287 disponíveis.

## Referências e escopo

- Base 0.0.49: SHA256 `6e8e9663d77a0b1371d84f04ac92ad5dcda87c86b8ec826e2d163d8bdadf1123`; 225 arquivos conferidos byte a byte com o pacote entregue antes da edição.
- IOBSD.h do MacKernelSDK real: `kIOBSDNameKey` corresponde a `BSD Name`.
- Linux ath9k commit `2687c848e57820651b9f69d30c4710f4219f7dbf`: `recv.c:ath_stoprecv`, `hw.c:ath9k_hw_setrxfilter`, `mac.c:ath9k_hw_stopdmarecv` e bits de `reg.h`. Não foi copiado o retorno permissivo de DMA travado; a verificação de parada continua exigindo prova local de idle.
- IEEE 802.11i D7.0 I.7.4, MPDU 1, conforme os dados de teste publicados pelo projeto FreeBSD em `tools/regression/net80211/ccmp/test_ccmp.c`, commit `b3e7694832e81d7a904a10f525f8797b753bf0d3`: https://cgit.freebsd.org/src/tree/tools/regression/net80211/ccmp/test_ccmp.c?id=b3e7694832e81d7a904a10f525f8797b753bf0d3 . Chave/frame artificiais do vetor, sem dados do usuário.

## Resultados

- Suíte completa: 47 executáveis C++ e dois testes Python aprovados.
- Stop RX: regressão exige filtros fechados antes de RXD, além dos 104 pontos de falha startup e 104 restart já existentes. DMA/PCU/BME/IRQ não comprovados continuam bloqueando liberação/reuso.
- Parser de interface: executa o arquivo AWK real com `BSD Name`, compatibilidade com grafia antiga, enX de vários dígitos, nomes inválidos e propriedade ausente. O teste não executa networksetup nem modifica rede.
- CCMP: IEEE MPDU completo independente e RFC3610; testes existentes de MIC/PN/replay/reinstalação. Novo vetor completo passa sem alterar as fórmulas de AAD/nonce/AES da base.
- Adaptador WPA2: GTK broadcast do AP aceito, MIC de grupo incorreto rejeitado, outro BSS excluído sem alterar contadores MIC/replay e contadores de link/autorização preservados.
- Análise por libclang: 14 unidades, zero warnings/erros, com cabeçalhos reais MacKernelSDK, alvo x86_64 Darwin e flags kernel. Relatório em `native-header-check-0.0.50.json`.
- Scripts e projeto: sintaxe shell/Python, versões 0.0.50, 14 fontes existentes no target, ausência da dependência inválida e perfil distribuído sem credenciais conferidos.

ASan/UBSan: seis executáveis aprovados (RX engine, CCMP, adaptadores RX passivo, contínuo, estação e WPA2), incluindo a extensão de broadcast GTK/MIC. Compilação com -O1, -g, -fsanitize=address,undefined, -fno-omit-frame-pointer e interrupção no primeiro erro. LeakSanitizer desativado porque o mock IOKit não modela todas as destruições/refcounts; não representa auditoria de vazamentos ou concorrência nativa.

Não houve build/link Xcode, carga kmutil ou teste físico da 0.0.50. As alterações de filtros/crypto precisam de validação de RX/TX real. O log da 0.0.49 mostrou progresso até autorização/TX, mas zero Ethernet RX e timeout em parada; não comprova internet.
