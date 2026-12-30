# Nome da interface e nome do serviço

Data: 11/11/2026.

O frontend já retornava `Ath9k WLAN Adapter` em `newModelString()`, mas o nome de modelo sozinho não era o campo usado na descoberta observada. Foi acrescentado `Product Name` diretamente à interface e ao controlador antes de registrar a interface. O `IOModel` continua coerente com esse nome.

No código público Apple configd, `SCNetworkInterface.c:update_interface_name` procura `kIOPropertyProductNameKey` (`Product Name`) no nó da interface e nos seus pais. O fluxo Ethernet PCI e o fallback de provedores usam essa função. `SCNetworkService.c` cria o nome de serviço a partir da interface quando ainda não há nome definido e mantém um `UserDefinedName` nos ajustes persistentes.

Referências consultadas:

- https://github.com/apple-oss-distributions/configd/blob/main/SystemConfiguration.fproj/SCNetworkInterface.c — conteúdo conferido, SHA256 `71f773081e1df3b5d8f61dc99674fe513d9fdec52d444010c3c0783b608ba8ef`.
- https://github.com/apple-oss-distributions/configd/blob/main/SystemConfiguration.fproj/SCNetworkService.c — SHA256 `bc1b6658a96749dadcd348d0520a05036f67d6e168d6ba9feba7c1ee15457c1e`.
- O projeto Ath10kMac de referência também publica `Product Name` na interface; não foi necessário portar lógica de rádio para esta alteração.

O nome inicial fornecido pela kext e a preferência persistente do serviço são etapas distintas. O helper de ativação cobre a migração do cadastro antigo e cria serviços novos com o nome exato solicitado. O prefixo BSD continua `en`; a classe de matching e o bundle identifier continuam os mesmos para preservar a identidade do hardware.

Verificações locais: `sh -n` nos scripts, compilação de sintaxe do adaptador com declarações IOKit, análise de APIs das 14 unidades com cabeçalhos reais, versões/projeto/plist e quatro fixtures do trecho AWK real de seleção de serviço (nome genérico com espaços, desativado, preferência pelo nome final e exclusão de en40 ao procurar en4). Não houve execução de networksetup nem confirmação visual no Mac. A validação funcional e os limites da base constam em `VALIDATION_0.0.51.md`.
