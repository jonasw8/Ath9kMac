# Validação 0.0.70 / 0.1.5

- Suíte de host: 103 executáveis C++ e 5 testes Python. Inclui regressões do PCI/DMA real adaptado a um modelo, cancelamento, repouso, rekey e frontend.
- 14 executáveis ASan/UBSan, incluindo novos PMF/CCMP/HT40/SME/background e regressões de controle/energia. Leaks do modelo IOKit não são aferidos, pois o mock não modela todos os refcounts.
- Headers reais MacKernelSDK: 26 unidades, zero diagnósticos; 19 imports BSD verificados como símbolos C. Sintaxe separada com shims: 14 unidades.
- O modelo de background inclui disputa com EAPOL/key install: cancela a próxima visita, mantém a instalação no canal principal e exige retorno PM=0 antes de liberar dados.
- Dois executáveis do transporte C userspace; o novo teste confere tipo real de IOUserClient, selector7/layout, geração/associação, eventos antigos, respostas inválidas e perda do provider.
- HT40 diferencial: 810 casos RF/spur/delta slope e 260 casos potência/OLPC comparados com corpos de funções Linux preservados. Os helpers de canal do harness foram ampliados para acionar as branches HT40.
- PMF: CMAC NIST e vetores CCMP/BIP independentes gerados pela biblioteca Python cryptography, adulteração de MIC/replay/anti-reinstalação.
- wpa_supplicant2.12 com OpenSSL3.5.9 estáticos: compilação e `wpas_module_tests()` aprovados. A execução chama diretamente a entrada upstream, pois o ambiente bloqueia sockets AF_UNIX; isso não simula um AP/RADIUS.
- Projetos: target/identificador do app preservados, oito fontes UI/bridge mais dois arquivos C no worker; nenhum projeto depende da pasta do outro. Upstream é preservado em Vendor e compilado numa cópia. Checksum do OpenSSL conferido pelo build.

**Não executados:** xcodebuild/link Mach-O, codesign/carga/kmutil, SwiftUI no macOS, RF/DMA físico, AP SAE/PMF, servidor RADIUS e roaming entre dois APs. Os arquivos são fontes experimentais, não prova de funcionamento físico.

**Pendências explícitas:** RX CCMP por hardware, FT/802.11r e roaming sem perda, coexistência OBSS completa, F9/contadores BSD e desempenho. O roteiro físico está em TESTING_0.0.70.md (kext) / TESTING_0.1.5.md (app).
