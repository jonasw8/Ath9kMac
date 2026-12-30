# Validação da correção 0.0.49

Data: 11/11/2026. Correção limitada a metadados, helpers de build/carga e documentação.

- Base: ZIP 0.0.48 entregue, SHA256 `9230caac17132acd44312d66d012e660386b974e87e4e70903ac7db11a9b4067`; seus 221 arquivos foram conferidos byte a byte contra a cópia local antes da extração desta revisão.
- `com.apple.kpi.networking` removida do Info.plist. Comparação com a base confirma a preservação das outras seis dependências, incluindo IONetworkingFamily e bsd.
- Versões do plist e configurações Debug/Release coerentes em 0.0.49; projeto continua com 14 unidades existentes no target.
- Scripts shell analisados por `sh -n`; guard nativo cobre tanto o Info.plist fonte antes do build quanto o Info.plist do bundle antes da carga.
- Fontes C/C++/headers, tabelas e vetores de teste idênticos aos da 0.0.48. A suíte funcional anterior de 47 executáveis C++ e um teste Python não foi repetida para esta alteração de metadados; seus resultados permanecem nos relatórios da 0.0.48.
- ZIP conferido por CRC e por comparação de todos os arquivos arquivados com as fontes. SSID/BSSID/PSK distribuídos vazios; estação e experimentos desligados.

Não houve build/link Xcode nem execução real de PlistBuddy, kmutil ou hardware neste ambiente Linux. A validação estrutural não demonstra resolução completa dos símbolos pelo kernel. O resultado necessário no Mac é a carga bem-sucedida, seguida do diagnóstico operacional da estação.
