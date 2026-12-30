# Ath9kMac

**1.0.0 · build 138** · macOS Intel (`x86_64`) · Atheros PCI / PCIe

[Baixar a kext / Download kext][driver] · [Ath9k Connectivity][app] · [Hardware](#hardware) · [English](#english)

## Português

Ath9kMac é uma extensão de kernel para usar placas Wi-Fi Atheros da família [ath9k][ath9k] no macOS. O driver usa IOKit, adapta partes do código de rádio do Linux e opera em modo estação.

**Use o [Ath9k Connectivity 1.0.0][app] para escolher a rede Wi-Fi.** O macOS exibe a conexão como uma interface Ethernet (`en0`, `en1`, `en2` etc.). A busca de redes, a senha e a troca de rede ficam no menu **9K** do aplicativo. O menu Wi-Fi nativo do macOS não controla esta placa.

A kext oferece busca de redes, associação e reconexão. Nos modelos 802.11n, a placa e o roteador negociam a largura do canal e a agregação de quadros. A disponibilidade de 5 GHz varia por modelo.

### Instalação

1. Confira o ID PCI da placa na [tabela de hardware](#hardware). A versão 1.0.0 é para Macs Intel com placas PCI ou PCIe. Adaptadores USB e Apple Silicon ficam fora do escopo.
2. Em [Releases → Assets][driver], baixe `Ath9kMac-1.0.0-kext.zip` e extraia `Ath9kMac.kext`. Os links **Source code** contêm os fontes para compilação.
3. Guarde uma cópia da configuração que já inicializa o sistema. Se usa OpenCore, siga a [configuração abaixo](#opencore). Mantenha apenas um driver ativo para a mesma placa.
4. Baixe o [aplicativo][app] separadamente, copie `Ath9k Connectivity.app` para **Aplicativos** e reinicie o Mac após configurar a kext.
5. Abra o aplicativo, clique em **9K** e selecione a rede. Se necessário, informe o país de uso em **Ajustes → Rádio**. Verifique se a interface da Ath9kMac obteve um endereço IP.

A kext é distribuída **sem assinatura**. O carregamento depende da configuração do sistema. O alvo de compilação é macOS 11.5. A compatibilidade precisa ser verificada em cada versão do macOS.

### Validação da 1.0.0

Na **AR9287 PCIe (`168c:002e`)**, o teste físico em 2,4 GHz, canal 1 e largura de 20 MHz confirmou tráfego nos dois sentidos e acesso HTTPS. Durante uma hora de monitoramento, a placa concluiu três atualizações de calibração IQ, uma delas na segunda tentativa, sem queda de link detectada.

Os 15 IDs abaixo têm cobertura em simulação. A validação em hardware das demais placas, a retomada após repouso e o desempenho sob diferentes cargas dependem de testes adicionais.

## English

Ath9kMac is a macOS kernel extension for Atheros PCI and PCIe Wi-Fi adapters in the [ath9k][ath9k] family. It uses IOKit and adapts portions of the Linux ath9k radio code for station mode.

**Use [Ath9k Connectivity 1.0.0][app] to manage Wi-Fi networks.** macOS lists the adapter as an Ethernet interface (`enX`). Scan, enter the network password and switch networks from the app’s **9K** menu. Native AirPort integration, USB adapters and Apple Silicon are outside the scope of this release.

The driver supports network scanning, association and reconnection. On 802.11n adapters, the card and access point negotiate channel width and frame aggregation. Check the table for 5 GHz support.

### Installation

1. Match your PCI ID against the [hardware table](#hardware). The build targets Intel Macs and macOS 11.5. Compatibility varies by macOS version and adapter.
2. Download `Ath9kMac-1.0.0-kext.zip` from [Releases → Assets][driver] and extract `Ath9kMac.kext`. The **Source code** downloads contain the project files.
3. Back up your working boot configuration. For OpenCore, use the [settings below](#opencore). Keep only one driver active for the adapter. The kext is **unsigned** and loading depends on your system configuration.
4. Download the [companion app][app] separately, copy `Ath9k Connectivity.app` to **Applications** and restart your Mac after configuring the kext.
5. Open **9K** in the menu bar, select a network and check that the Ath9kMac interface receives an IP address. Set the correct country in the radio settings if automatic detection fails.

### Hardware validation

The **AR9287 PCIe (`168c:002e`)** passed bidirectional traffic and HTTPS checks on channel 1 at 20 MHz. During a one-hour calibration test, all three IQ updates completed, one after a retry, with no observed link loss. All 15 IDs have simulation coverage. Other adapters, sleep and wake, and performance across different workloads still need physical testing.

## Hardware

As bandas e larguras disponíveis dependem do módulo, da EEPROM ou OTP e das regras do país. A AR2427 opera sem 802.11n. O modo cliente DFS vem desativado.

Available bands and channel widths depend on the module, EEPROM or OTP data and local regulations. The AR2427 operates without 802.11n. DFS client mode is off by default.

| PCI ID | Chip | Família / Family | GHz |
|---|---|---|---|
| `168c:0023` | AR5416 | AR5008 | 2.4 / 5 |
| `168c:0024` | AR5418 | AR5008 | 2.4 / 5 |
| `168c:0027` | AR9160 | AR5008 | 2.4 / 5 |
| `168c:0029` | AR9280 PCI | AR9002 | 2.4 / 5 |
| `168c:002a` | AR9280 PCIe | AR9002 | 2.4 / 5 |
| `168c:002b` | AR9285 | AR9002 | 2.4 |
| `168c:002c` | AR2427 | AR9002 | 2.4 |
| `168c:002d` | AR9287 PCI | AR9002 | 2.4 |
| `168c:002e` | **AR9287 PCIe** | AR9002 | 2.4 |
| `168c:0030` | AR9300 | AR9003 | 2.4 / 5 |
| `168c:0032` | AR9485 | AR9004 | 2.4 |
| `168c:0033` | AR9580 | AR9004 | 2.4 / 5 |
| `168c:0034` | AR9462 | AR9004 | 2.4 / 5 |
| `168c:0036` | AR9565 / QCA9565 | AR9004 | 2.4 |
| `168c:0037` | AR1111 | AR9004 | 2.4 |

## OpenCore

Copie `Ath9kMac.kext` para `EFI/OC/Kexts/`. Em `EFI/OC/config.plist`, crie ou atualize uma única entrada em **Kernel → Add**. Valide a configuração antes de reiniciar.

Copy `Ath9kMac.kext` to `EFI/OC/Kexts/`. In `EFI/OC/config.plist`, add or update a single **Kernel → Add** entry. Validate the configuration before restarting.

| Campo / Field | Valor / Value |
|---|---|
| `Arch` | `x86_64` |
| `BundlePath` | `Ath9kMac.kext` |
| `Enabled` | `true` (Boolean) |
| `ExecutablePath` | `Contents/MacOS/Ath9kMac` |
| `PlistPath` | `Contents/Info.plist` |

[Documentação do OpenCore / OpenCore documentation][opencore]

## Compilação / Build

Use o Xcode completo com os cabeçalhos de kernel do SDK do macOS. Execute o comando na pasta que contém `Ath9kMac.xcodeproj`, `Ath9kMac/`, `Shared/` e `scripts/`. A compilação da kext é independente do aplicativo.

Run this command from the project root with full Xcode and macOS SDK kernel headers. Keep the project, source, shared headers and scripts together. The companion app builds separately.

```sh
sh scripts/package-macos.sh
```

| Produto / Output | Caminho / Path |
|---|---|
| Kext | `build/Release/Ath9kMac.kext` |
| ZIP | `build/Ath9kMac-1.0.0-kext.zip` |

O [workflow](.github/workflows/release.yml) compila e valida a kext. Em **Actions → Release Ath9kMac → Run workflow**, deixe a tag em branco para testar. Envie a tag `v1.0.0` para publicar ou informe uma tag existente para tentar novamente.

The [workflow](.github/workflows/release.yml) builds and validates the kext. Leave the tag blank in **Run workflow** for a build-only run. Push `v1.0.0` to publish or enter an existing tag to retry publication.

## Diagnóstico / Diagnostics

Após a conexão, espere ver `Ath9kStationLink = Yes` e `Ath9kFamilyDMAActive = Yes`. Se o comando não mostrar a placa, confira o ID PCI e a entrada da kext no carregador de inicialização.

After connecting, both link and DMA should report `Yes`. If the command returns no device, check the PCI ID and the bootloader entry.

```sh
ioreg -r -l -w 0 -c Ath9kPCIDevice | grep -E '"Ath9k(DriverVersion|Chipset|StationLink|FamilyDMAActive)"'
```

Ao abrir uma issue, inclua o ID PCI, as versões do macOS, da kext e do app, a banda e os passos para reproduzir o problema. Oculte senhas, nomes de redes e endereços de dispositivos.

When reporting an issue, include the PCI ID, macOS, kext and app versions, Wi-Fi band and steps to reproduce. Redact passwords, network names and device addresses.

## Créditos / Credits

[Linux ath9k][ath9k] · [tiny-AES-c][aes] · [wireless-regdb][regdb]

Os avisos de terceiros estão em `LICENSE-ATH9K`, `LICENSES/` e nos arquivos de origem de cada componente.  
Third-party notices are in `LICENSE-ATH9K`, `LICENSES/` and the individual components’ source files.

[driver]: https://github.com/jonasw8/Ath9kMac/releases/latest
[app]: https://github.com/jonasw8/Ath9k-Connectivity/releases/latest
[ath9k]: https://github.com/torvalds/linux/tree/master/drivers/net/wireless/ath/ath9k
[opencore]: https://github.com/acidanthera/OpenCorePkg/tree/master/Docs
[aes]: https://github.com/kokke/tiny-AES-c
[regdb]: https://git.kernel.org/pub/scm/linux/kernel/git/wens/wireless-regdb.git/

## License

Ath9kMac is licensed under the GNU General Public License
version 2 only (GPL-2.0-only).

Third-party components retain their respective licenses
and copyright notices.

See [LICENSE](LICENSE) and [LICENSE-ATH9K](LICENSE-ATH9K)
for more information.
