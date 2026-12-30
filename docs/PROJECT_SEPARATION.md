# Separação dos projetos

Ath9kMac.xcodeproj compila apenas a kext. Ath9k Connectivity.xcodeproj está no pacote do app, criado a partir do template Xcode enviado pelo usuário. Os dois podem residir em pastas/repositórios diferentes. Não há subproject, workspace conjunto ou caminhos de source/header para o outro projeto.

A separação original manteve o código/ABI idênticos à distribuição integrada 0.0.65. As kexts 0.0.66 e 0.0.67 acrescentam as correções descritas nas notas próprias, preservando os projetos independentes, os 21 fontes de produção no target e o ABI 1. Ath9k Connectivity 0.1.2 continua compatível sem recompilação por causa desta revisão.

No pacote da kext, App/ e Tools/ foram retirados, o build-connectivity.sh saiu e o teste/shims C do transporte userspace foram movidos para o pacote Connectivity. O collect-control-diagnostics.sh aceita opcionalmente como argumento o caminho explícito de ath9kctl; ele não procura uma pasta irmã. Shared/Ath9kControlABI.h permanece no projeto da kext e uma cópia idêntica fica no app.

O pacote Connectivity usa o projeto/target/bundle identifier/Assets enviados, com interface SwiftUI, NSStatusItem/NSPopover, bridge Objective-C, cliente C e Keychain. A assinatura local é ad hoc. Os projetos não incorporam binários um do outro.

O registro CHANGED_FILES_0.0.65.txt descreve o pacote integrado anterior. CHANGED_FILES_PROJECT_SPLIT.txt registra as mudanças desta separação. O histórico de validação da 0.0.65 integrada inclui o teste C que agora foi movido; os testes atuais da kext não dependem dele.

A validação estrutural, comparação de produção/ABI, testes do transporte e testes de host não substituem compilação SwiftUI/AppKit e ensaio no Mac.

A 0.0.68/Connectivity 0.1.3 mantém essa separação. O target da kext agora contém 24 unidades (extração de bringup/diagnósticos e PS); a ABI continua 1, com flag opcional de power save e capacidade anunciada, sem mudar os tamanhos. O app novo mantém perfis antigos e verifica capacidade antes de pedir PS.
