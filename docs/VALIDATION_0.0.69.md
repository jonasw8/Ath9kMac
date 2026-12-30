# Validação — Ath9kMac 0.0.69

- **98 executáveis C++ e cinco testes Python aprovados**, além da projeção regulatória fixada. Todos os arquivos test_*.cpp constam do runner. GCC/G++ 14.2 com warnings como erros.
- **52 executáveis distintos ASan/UBSan aprovados**. Os cenários novos e o frontend alternativo foram executados novamente após a revisão final. LeakSanitizer desligado porque os shims não modelam refcounts completos; não é um teste de vazamento da kext nativa.
- **24 unidades de produção com cabeçalhos MacKernelSDK**, alvo x86_64 Darwin/libclang19, zero diagnósticos. **19 imports BSD com linkage C**, incluindo bpf_tap_in, ifnet_input e mbuf_nextpkt. Isto não é um link de kernel collection.
- **12 adaptadores** aprovados no checker de declaration shims.
- Projetos: 24 unidades da kext, Debug/Release 0.0.69/build69/x86_64; app 0.1.4/build5, target/bundle ID/scheme originais, quatro Swift + três C/Objective-C. ABI 1 idêntica, pedido136/resposta2552; nenhum caminho de fonte entre projetos.
- Plist sem credenciais, runtime control ativo, PS e TX A-MSDU desligados; frontend IONetworkInterface padrão. Onze scripts shell e dez Python analisados.
- Transporte C do app aprovado. AppKit/SwiftUI/Keychain/CLI Objective-C precisam do build/link no Mac.

## Cobertura nova

Probe wildcard/dirigido, cadência/limites, NO-IR/IQ/RF-kill, descritor TX real no modelo, Probe Responses e nome oculto com expiração; SMPS static/dynamic/action/RTS e stop antes de restrição sem PN reset; timeout BA TU por TID/direção, DELBA, descarte de ciphertext antigo, atividade antes de ACK; builder A-MSDU em duas passagens, padding, bound/malformed, encrypt/decrypt/decap reais, wrap da fila e SSN com PN em ordem, DMA direto/indireto; frontend IOKit reentrante, framing/BPF/batching, backend sem stats para reproduzir F9 sem compensação e disable durante handoff sem mbuf/ref pendentes.

Falhas encontradas durante desenvolvimento foram corrigidas e a suíte completa foi reexecutada. Não foram removidos os gates de DMA, IQ, regulatório, RF-kill, M4, replay ou anti-reinstalação.

## Limites

Ambiente Linux. **Sem Xcode/link/kmutil ou teste físico da .69 neste ambiente.** Headers/modelos não reproduzem coerência/IOMMU, escalonamento, kernel collection, AP/RF nem refcounts completos. Nenhum throughput, consumo ou uptime novo foi medido. F9 continua aguardando nova coleta; PS/A-MSDU exigem teste opt-in. A matriz lista os recursos restantes de paridade integral.

Relatórios: host-tests, sanitizers, native-header-check, adapter-syntax, project-check, project-separation, linux-reference e source-manifest, todos com sufixo 0.0.69. CHANGED_FILES_0.0.69.txt compara o pacote completo à .68.
