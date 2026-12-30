# Validação da 0.0.60

Hotfix baseado no pacote 0.0.59, SHA-256 `9aaa2aaf754c42fa4390f732f0c738a6a36ad777efa1eb65a08ed2344dfbd393`. A alteração de produção envolve a ligação C de BPF e a identidade 0.0.60/build 60. Não altera o algoritmo de tráfego/HT/DMA da base.

| Verificação | Resultado / evidência |
| --- | --- |
| Regressão com SDK real | A nova checagem aplicada à fonte 0.0.59 falha pelo símbolo exato reportado no Mac. Na fonte corrigida, o símbolo é `_bpf_tap_in`; os 18 imports BSD têm linkage C. `abi-regression-0.0.60.json`. |
| Headers reais | 14 unidades sem diagnósticos, incluindo nova checagem de ABI; `native-header-check-0.0.60.json`. Libclang com alvo x86_64 Darwin e MacKernelSDK, sem geração/link de Mach-O. |
| Suíte host | 70 executáveis C++ e três testes Python; `host-tests-0.0.60.txt`. |
| Validador do bundle | `test_kext_validation.py` executa a política shell real com saídas controladas das ferramentas da plataforma. Aceita imports C, rejeita o nome C++ reportado e variantes ifnet/mbuf, e exige imports obrigatórios. Não simula um carregamento de kernel. |
| Frontend ASan/UBSan | Um executável revalidado nesta revisão; `sanitizers-0.0.60.json`. Alocação/cópia/lista/errno/BPF/ifnet/stop cobertos. Leak checking desabilitado por refcounts incompletos dos mocks. Os 24 executáveis da 0.0.59 permanecem evidência histórica da base. |
| Símbolo host | `nm` no executável de teste confirma `bpf_tap_in` sem mangling C++; formato ELF Linux, não Mach-O. |
| Projeto/scripts | Versões plist/projeto/header 0.0.60/60, 14 fontes e configurações Debug/Release coerentes; scripts parseados, credenciais vazias, experimentos desligados. `project-check-0.0.60.json`. |
| Pacote | CRC, correspondência dos bytes, versão, modos executáveis, cobertura dos testes e ausência de credenciais verificados. |

O snapshot público Apple `config/BSDKernel.exports` consultado contém `_bpf_tap_in` e os KPIs ifnet usados. Fonte: [apple-oss-distributions/xnu](https://github.com/apple-oss-distributions/xnu/blob/main/config/BSDKernel.exports), SHA-256 `4902d52f00fe79e6cbeb3bb499e3eab6979f40274e74bb3bc328b609d9863540`. É uma cópia do main, não prova dos exports de cada binário do Sequoia. A prova local é do nome gerado; o teste final de resolução pertence ao kmutil no Mac.

Sem Xcode ou hardware nesta execução. Não houve link nativo, assinatura, carregamento ou medição de velocidade da 0.0.60. O teste seguinte é compilar/carregar no mesmo Mac e verificar o desaparecimento do erro de símbolo. Só depois se avaliam HT, RX BSD e throughput. Instruções em [notas da revisão](../RELEASE_NOTES_0.0.60.md); recursos e limites em [0.0.59](VALIDATION_0.0.59.md).
