# Validação da 0.0.68

## Resultados

- Suíte de host aprovada: **90 executáveis C++**, **cinco testes Python** e verificação da projeção regulatória. GCC/G++ 14.2, `-Wall -Wextra -Werror -pedantic`.
- **44 executáveis com ASan/UBSan** aprovados. LeakSanitizer desativado pelos refcounts incompletos dos shims; não se afirma teste de vazamentos da kext. Após o ajuste final de renegociação de janela BA, quatro cenários de protocolo/runtime foram recompilados e aprovados novamente com sanitizadores.
- **24 unidades de produção** analisadas com libclang 19 e os cabeçalhos MacKernelSDK disponíveis: zero diagnósticos. Os 18 imports BSD continuam com nomes C, incluindo `_bpf_tap_in` e `_ifnet_input`.
- **12 adaptadores** aprovados com declaration shims, sem exceptions/RTTI. Isso não é build/link Xcode.
- Projeto da kext: 24 fontes uma vez cada, Debug/Release x86_64, versão/build 0.0.68/68, credenciais vazias, experimentos legados e power save desligados, runtime control ativo. Onze scripts shell e dez arquivos Python analisados.
- Connectivity: transporte C aprovado, projeto/scheme original e bundle ID preservados, versão/build 0.1.3/4, quatro fontes Swift e três C/Objective-C de UI/bridge. Sem dependência de fonte entre projetos. ABI 1 idêntico, 136/2552 bytes; flag de PS opcional e capacidade anunciada.
- As seis tabelas AR9287 comparadas com o Linux preservam ordem/valores: 714 linhas ativas e três linhas Japan não usadas. A igualdade de tabelas não prova temporização de hardware equivalente.

## Cobertura adicionada

Rekey seguido de dado HT; ordens root/PCI de D3 e quirk RX; comparação de ambos os buffers antes da prova; falhas fora da assinatura retidas; Forget/Disconnect em quarentena; UserClient antigo terminal com resposta zerada; CTLs por domínio e NO-IR; probes/keepalive; quatro ACs em legacy/HT com EDCA/TXOP, prioridade EAPOL, PN e filas adicionais pendentes; 16 acordos BA TX independentes; janela 64 com wrap e renegociação; TIM/DTIM/AID e TSF com overflow/idade/geração; PS confirmado pelo peer, doze/wake real no modelo MMIO, saída por dados/TIM e wake falho sem liberar DMA.

As expectativas de fixtures foram ajustadas quando o contrato mudou: beacons positivos agora incluem o transmissor correto; EAPOL prioritário continua isolado e pode juntar os dados que ficaram atrás dele. Não foram removidos guardas de parada, replay, PN, key reinstall, NO-IR ou acesso MMIO para fazer testes passarem.

Relatórios incluídos: `host-tests-0.0.68.json`, `sanitizers-0.0.68.json`, `native-header-check-0.0.68.json`, `adapter-syntax-0.0.68.json`, `project-check-0.0.68.json`, `project-separation-0.0.68.json`, `ini-parity-0.0.68.json` e `pci-extraction-0.0.68.json`.

## Limites

Ambiente Linux. **Não houve compilação/link Xcode, carga kmutil ou execução da 0.0.68 no AR9287 real.** SwiftUI/AppKit/Keychain e a ABI de runtime do kernel precisam do Mac. Declarações de headers não garantem exportação de todos os símbolos na kernel collection específica.

Os modelos não reproduzem coerência/IOMMU, escalonamento nativo, refcounts completos, consumo, comportamento do AP ou todas as revisões de silício. Canais 12/13 e F9 dependem das coletas físicas. Power save fica opt-in/desligado por padrão. A paridade Linux completa permanece aberta na matriz; estes resultados não são benchmark de velocidade nem certificação RF.
