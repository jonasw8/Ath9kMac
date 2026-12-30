# 0.0.34 integration notice

The new `AR9287IntegratedINI` portable executor and `Ath9kPCIIntegratedINI`
IOKit adapter form a separately gated experimental INI/RF execution path.
The old Survey is isolated. Any write marks the instance as unrecoverable
without a physical power cycle; a software journal cannot restore opaque
RF/analog state. The optional PHY + AGC pulse does not provide Noise Floor,
IQ, regulatory TX power or RX readiness. No DMA/IRQ/TX. This is not yet the
planned `Ath9kController`/`Ath9kUserClient` architecture.

## 0.0.31 — definição atual do limite HAL/hardware

- `AR9287Calibration` fornece os campos EEPROM modal (cópias, sem ponteiros para EEPROM).
- `AR9287BoardValues` e `AR9287OLCPlan` geram valores portáveis; **não possuem acesso MMIO**. O componente PCI publica a contagem, nunca aplica as escritas por padrão.
- `AR9002RXStatus` é o parser de status do descritor RX legado (FCS, taxa, RSSI relativo, timestamp), seguido de `BeaconParser`. Nenhum deles assume que os buffers foram sincronizados sem sinalizador de DMA do sistema operacional.
- `Ath9kPCIDevice` ainda é o proprietário exclusivo do PCI; apenas lê os seis registradores RX de preflight, não cria DMA nem habilita interrupções.
- A próxima etapa física depende de RF analógico com protocolo de shift, reset/calibrações, RX/IOMemoryDescriptor/IODMACommand e stop com timeout seguro. A prova de sucesso será beacon real, não valor de readback.

# Ath9kMac architecture

## Goal

An independent, extensible macOS PCI/PCIe driver for Atheros `ath9k` hardware.
Development starts with the AR9287 (`168c:002e`), without claiming support for
other chipsets until each has passed bring-up and real-hardware tests.

## Current experimental milestone (0.0.30)

The v0.0.29 changes are **kernel MMIO adapter extraction and portable HAL
parity/rollback diagnostics**, not a working IOEthernetController. The PCI
provider is still `Ath9kPCIDevice`; the next migration must transfer device
ownership atomically (never two competing PCI personalities). The new
`AR9287LinuxRegisters` calculates only HT20/INI override values and never
programs them; `AR9287LinuxParity` gates RX readiness on regulatory, RF,
calibration, PHY and DMA prerequisites. Host tests pass but macOS Xcode and
hardware validation remain pending.


### 0.0.30 correction: safe recovery and legacy RX foundation

**Only the kernel PCI owner can make hardware state transitions.** The portable
`HardwareLifecycle` class restricts the diagnostic path to `PCIReady ->
DiagnosticArmed -> DiagnosticComplete` or the sticky `RecoveryUncertain` state.
No transition to `PHYActive` or `Receiving` is currently exposed. The live
service publishes the actual state in `Ath9kHardwarePhase`.

**Rollback is no longer assumed to be transactional.** Readback is not a
trustworthy snapshot for AR9287 gain/analog/opaque registers; those snapshots
are not replayed by the kernel, and recovery is marked uncertain. With an
uncertain recovery the driver avoids further PLL/RTC writes on teardown,
unmaps/releases resources, and warns that a physical power cycle is required.
Memory still must be freed by an unloading IOService; freeing the journal
cannot imply that the actual hardware state was restored.

`Ath9kPCIEEPROM.cpp` owns EEPROM inspection, `Ath9kPCIPower.cpp` owns PCI
cleanup; `Ath9kPCIDevice.cpp` still owns binding, BAR, MMIO callbacks and
legacy experiments. This is a meaningful **partial refactor**; a full
`Ath9kHAL`/`Ath9kController`/`Ath9kUserClient` implementation is **not yet done**.

`Hardware/RX/AR9002LegacyRX.hpp` models legacy pre-AR9300 96-byte DMA
descriptors and validates a mapped ring, physical address ranges and the
required RX stop ordering. It does not allocate macOS DMA, install IRQ or
capture hardware beacons. TX remains disallowed.

**The real PHY probe is blocked** until RF, regulatory, board and calibration
requirements are implemented. Do not treat a successful host-test simulation
of `AR_PHY_ACTIVE` as proof of device readiness. See
[RELEASE_NOTES_0.0.30.md](RELEASE_NOTES_0.0.30.md).

### Earlier 0.0.28 diagnostic

An independent `Ath9kExperimentalPHYProbe` opt-in now adds a **one-shot**
`AR_PHY_ACTIVE=1` pulse after the full 714-row survey, chains and channel
synthesizer. It reads `0xC968`, an RX-gain and a mode register while PHY is
on, then forces it off **before** rolling back the complete journal. The
survey and PHY-probe flags must both be set, and all default to false.
The HAL records the first failed journal restoration offset and readback,
addressing the physical 0.0.27 observation of 720/721 restored. Neither a
PHY pulse nor the sampled C968 value satisfies a PHY calibration gate,
passive RX readiness, or Linux initialization parity. See `LINUX_PARITY.md`.

### Previous 0.0.27 diagnostic baseline

The AR9287 integrated `FullBringup` writes the portable 714-entry HT20 INI
sequence, 2x2 RX/CAL/TX masks and 2412-MHz synthesizer **only when explicitly
enabled**. The default strict policy aborts on the first unexpected non-analog
MMIO readback. The independent, opt-in `Ath9kExperimentalINISurvey` mode
counts **all eligible INI readback mismatches by stage** and retains only
eight sampled discrepancies for IORegistry; the eighth sample does **not**
stop the transaction. All callback failures and critical-control mismatches
remain fatal. The survey always rolls back, even if it reaches the end.
Pre-write `0x9968`/`0xA968`/
`0xB968`/`0xC968` samples and a deferred read-only pass over final,
non-overridden INI values help distinguish changing register behavior from
errors in the table. The deferred pass records totals and up to eight samples.

The restoration routine still attempts **every** journal write, including
ones whose readback was unusable (tracked per journal entry, not limited to
the eight diagnostic samples). It counts those restores separately as
`RestoredWithoutReadback`; a successful callback is not proof that a radio
register returned to its previous electrical state. A partial recovery
retains the journal for a retry at `stop()`. The 0.0.27 experiment never
enabled PHY_ACTIVE, PCI bus mastering, DMA, IRQs or wireless transmission. The
boot-required `OSBundleRequired=Network-Root` designation is removed.

The portable `Hardware/Ath9kHAL.hpp` is now the call boundary between the
macOS diagnostic PCI provider and the AR9287 INI/rollback routines. The
`PassiveRXReadiness` gate remains **false**: this milestone is an enhanced
diagnostic run, *not* a working RX or PHY. `Ath9kPCIDevice` still owns PCI;
introducing a second matching `IOEthernetController` now would be unsafe.
The portable `Hardware/80211/BeaconParser.hpp` is host-tested against valid,
hidden, malformed and oversized beacon information elements; it does not
accept DMA buffers or claim to have received an actual RF frame.

## Architecture decisions after the 0.0.27 hardware survey

**Functional target: passive 802.11 RX on one fixed channel.** The present
write/readback-only milestone cannot establish that the RF path can receive
frames. The next meaningful hardware acceptance criterion is a validated
beacon decoded from RX DMA, showing a sanitized BSSID, SSID (which may be
hidden), channel and per-frame RSSI/noise metadata. This is a new milestone,
**not implemented in 0.0.27**. Reproducing a zero readback at `0xC968` with
PHY inactive does not prove that PHY activation will fix its read semantics.

### Planned PCI, HAL, network and userspace ownership

| Module | Owner and responsibilities |
| --- | --- |
| `Ath9kHAL` | Portable family dispatch, reset, INI, RF, PHY/channel/calibration, RX descriptor formats and hardware state gates; receives checked bus/OS callbacks, does not own IOKit objects. |
| `BeaconParser` | Portable, bounded management-frame parser for a future RX-only diagnostic; sanitizes SSID and never owns DMA/MMIO. |
| `Ath9kController` | Future `IOEthernetController` PCI service; sole owner of `IOPCIDevice`, BAR mappings, MMIO synchronization, interrupt source, DMA allocations, lifecycle and Ethernet presentation when operational. |
| `Ath9kUserClient` | Restricted control/telemetry boundary between the future app and kernel: scans, channel/association requests and validated key installation; never raw register writes or arbitrary DMA addresses. |
| Userspace Wi-Fi service | Network selection, STA connection policy, authentication, WPA2 handshake, roaming and UI. The kernel still handles time-critical 802.11 RX/TX state, status and hardware acknowledgement behavior. |

`Ath9kPCIDevice` remains the **temporary PCI diagnostic provider** while
the refactor proceeds. `Ath9kController` must eventually replace it as the
single matching PCI service rather than competing for the same AR9287.
Do not instantiate a partially implemented `IOEthernetController` merely to
claim a network interface; attach only after the RX/TX data plane is ready.
The HAL must not depend on macOS `IOEthernetController`, `IOUserClient` or
`IOPCIDevice` headers. Platform callbacks wrap its portable methods.

**MLME decision:** upper STA control and policy live in userspace; the kernel
retains timing-sensitive operations and validated management/data frame
transport. This deliberately differs from Linux mac80211 STA MLME (typically
kernel-side); it needs an explicit request/response protocol with timeouts,
disconnect cleanup and daemon-crash recovery before WPA is exposed. A network
interface must not report link up merely because the radio saw beacons.

**WPA2 security decision:** prefer the AR9287 hardware key cache for verified
AES-CCMP keys installed through the restricted user client after the 4-way
handshake. A key-cache capability test and replay counter/packet-number
handling are mandatory before enabling encrypted traffic. Validate key type,
length, index, MAC binding and lifecycle; never log or expose key material in
IORegistry. Erase keys on disconnect, sleep, reset, daemon loss and `stop()`.
This is **not** a claim that hardware crypto, WPA2 or WPA3 is implemented.

### Passive-RX implementation gates, in dependency order

1. **Finish the AR9287-specific hardware sequence**: INI write policies by
   register class (non-readable registers remain unverified), channel/RF
   programming, EEPROM board parameters and state checks. Follow the actual
   Linux AR9002 reset/init order; INI success alone does not imply RF lock.
2. **Activate and calibrate the baseband** with bounded waits and measured
   status, including the required noise-floor and ADC/IQ calibration stages
   in their hardware-correct order. Some calibrations require an active PHY,
   so do not assume they can all run before `AR_PHY_ACTIVE_EN`.
3. **Prepare a quarantined RX-only path**: allocate and validate a bounded
   DMA descriptor ring, buffers and interrupt handler while Bus Master is
   still disabled. Establish safe teardown/timeout behavior and explicit
   buffer ownership before touching RX enable.
4. **Enable Bus Master only for this RX experiment**, then start RX while
   all TX queues, frame injection and autonomous transmit responses are
   disabled. An interrupt must not access released or unmapped buffers.
5. **Accept beacons as the test result**: validate descriptor completion,
   frame length, frame-control subtype and information-element bounds;
   extract BSSID, bounded SSID and signal metadata. Rate-limit logging,
   count malformed frames and define a time-limited capture window.
6. **Stop in reverse order**: halt RX/interrupts, revoke Bus Master, free
   DMA safely, disable PHY and power down. Any failure aborts to this path.

No active scan, authentication, association, WPA negotiation, data TX,
promiscuous injection or regulatory TX authorization belongs in this
passive-RX milestone. Beacons are a functional receive proof, but alone do
not demonstrate calibrated TX power, association or a production Wi-Fi link.

### Source refactor required before RX DMA work

1. Preserve 0.0.26 as the **previous diagnostic baseline** and keep its
   existing host tests running while extracting pure logic from the large
   `Ath9kPCIDevice.cpp`.
2. Move chip-family state transitions and descriptor-facing logic into
   `Ath9kHAL` with platform-neutral bus callbacks. Keep PCI/MMIO validation
   and rollback journal ownership explicit at the boundary.
3. Consolidate legacy `maybeTest*` diagnostics behind the new HAL to remove
   duplicate read/write/restore callbacks incrementally, with regression
   tests for each migrated stage.
4. Introduce the single-service `Ath9kController` network layer and
   `Ath9kUserClient` request protocol only after the HAL migration compiles
   and loads on the AR9287 Mac. Do not enable DMA or PHY merely as a
   side effect of the refactor.

## Boundaries

1. **macOS** owns `IOPCIDevice`, IOKit life cycle, interrupts, DMA memory,
   network interface and future `IOUserClient` communication.
2. **Core** owns the PCI chip catalog, supported-device gating and derived
   capabilities. It is platform-independent and host-testable.
3. **Hardware** selects family operations using `FamilyOps`; AR5008/AR9001,
   AR9002, AR9003 and AR9004 have distinct dispatch identities. AR9004
   delegates shared MAC/PHY operations to AR9003, matching the Linux approach.
4. **Chip-specific** tables, calibration and RF deviations belong in model
   implementations, not in the network controller or IOUserClient.
5. **EEPROM** decoding is selected by layout: default, 4K, AR9287, AR9300.
   Validate EEPROM and regulatory information *before* enabling transmission.
6. **Wi-Fi** scan, authentication, association, security, aggregation and
   Ethernet conversion will be shared above the hardware operations layer.

## Hardware-specific versus common code

| Common | Family / chip-specific |
| --- | --- |
| PCI probing and IORegistry diagnostics | Chip revision and reset sequence |
| High-level TX/RX queue ownership | DMA descriptor formats and EDMA |
| Scan and association state machines | MAC/PHY register programming |
| WPA2 state and key lifecycle | Hardware key-cache programming |
| Channel selection policy | PLL, RF calibration and init tables |
| Sleep/wake state machine | Actual hardware power transitions |
| Regulatory enforcement | EEPROM decoding and board power limits |

## Safety and feature-gating rules

- The `IOPCIMatch` personality includes only **enabled** PCI device IDs.
- `ChipProfile::enabled` is not a declaration that Wi-Fi operation works. The
  `HardwareInitialized` property remains false until bring-up is real.
- EEPROM, antenna chains, calibration and permitted regulatory channels must
  be verified on the actual board; the catalog contains silicon maxima only.
- Do not access MMIO after sleep begins or after PCI teardown.
- Version 0.0.20 enables PCI Memory Space Enable only when necessary using
  `IOPCIDevice::setMemoryEnable(true)`, then reads AR9287 `AR_SREV` through a
  read-only BAR0 mapping. The original memory-decode state is restored on
  stop, after releasing MMIO. The AR9287 EEPROM controller is accessed via
  read-trigger + status polling with fixed timeouts, only after valid SREV.
  The AR9287-specific `AR9287Calibration` module interprets packed modal,
  per-chain pier, spur, power-target, and CTL records only after checksum
  verification; it performs no RF register writes or power-limit enforcement.
  `AR9002Reset` prepares the PCIe warm-reset steps and expected PLL value,
  but only **reads** RTC status and, if awake, the PLL/reset registers. The
  plan remains read-only unless the experimental warm reset is enabled.
  The separate `AR9002PowerOn` module provides an opt-in, whitelist-restricted
  RTC power-on step and best-effort shutdown on stop. Version 0.0.10 adds a
  separately opted-in `AR9002WarmReset` module, enabled only after a successful
  RTC power-on and guarded by an AR9287 EEPROM/PCI/sync-cause preflight.
  Version 0.0.11 adds `AR9002PLL`, an independently gated stage available
  only after successful warm reset. It writes just `AR_RTC_PLL_CONTROL`
  (`0x142c`) and `AR_RTC_SLEEP_CLK` (`0x02`), waits 100 us, verifies
  readbacks and checks RTC/reset state. Before writing, it captures the
  old two register values, permitting only exact-value rollback after
  partial failures and at `stop()`. All PCI personality feature
  flags default to **disabled**. Version 0.0.12 adds the AR9287 PHY mode
  table under a **chip-specific** header, preserving mode-dependent HT20
  and HT40 columns while sharing a portable row/validation layer. Six
  PHY registers are inspected through the **existing read-only BAR0**
  mapping only after PLL success and 2x2 EEPROM mask validation. It does
  not assume any uninitialized register already matches Linux's table.
  Version 0.0.13 adds the complete AR9287 common, RX-gain and TX-gain INI
  tables plus the separate Japan-only CCK FIR profile. Reusable, portable
  register/value data primitives live in `Hardware/Common/INIRegisterTable`;
  the AR9287 values and ordering remain in chip-specific `AR9287INITables`.
  A second seven-register digital MMIO snapshot is allowed only after the
  first PHY snapshot and verified EEPROM/PLL. Version 0.0.14 adds
  `AR9287PHYWrite`, an independently opted-in, *single-register* PHY-select
  write at `0x9800` using Linux ath9k's first `process_ini` operation. The
  exact original value is saved and restored immediately after readback;
  a failed restoration remains armed for one more attempt at `stop()` before
  PLL/RTC cleanup. Common/gain tables are staged data and are **not
  programmed**. Version 0.0.15 adds separately opted-in `AR9287ADDAC`
  selector transitions (`AR_PHY(0)=7`, `AR_PHY_ADC_SERIAL_CTL=1` then `0`),
  immediately verified and restored to snapshotted originals. The Linux
  AR9287-specific branch has no legacy `iniAddac` table; no analog-table
  writes are issued. It is enabled only after the 0.0.14 write test has
  succeeded and both original registers have been restored. A separate
  stop-time rollback guard remains armed until both restores are verified.
  Version 0.0.16 adds `AR9287INIModeWrite`, a **sixth independently gated**
  experiment after successful ADDAC restoration. Only three fixed digital
  2G/HT20 mode entries (`0x9804`, `0x9820`, `0x9824`) are written in table
  order. Each original is snapshotted and verified on restoration in reverse
  order, with additional recovery at `stop()`. It does not program the full
  43-row mode table or any common/RX-gain/TX-gain, analog or calibration
  tables. These brief experimental writes must not be treated as a working
  PHY configuration. Version 0.0.17 adds a **seventh, independently gated**
  follow-up which requires a successful three-entry restore, then snapshots,
  temporarily writes and restores six fixed 2G/HT20 entries (`0x9804`,
  `0x9820`, `0x9824`, `0x9828`, `0x9834`, `0x9838`). Its restore token
  tracks the active sample count and remains armed on incomplete restoration
  for a retry during `stop()`. No entire INI table or radio is initialized.
  Version 0.0.18 builds the full 2G/HT20 table **planning view** via
  `AR9287INIBulkPlan`: 43 mode, 258 RX gain, 45 TX gain, 365 common in
  Linux `ar5008_hw_process_ini` order, followed by a separately tagged
  3-row normal CCK FIR profile (714 planned rows, 711 in the main sequence).
  It validates silicon, EEPROM masks, BAR bounds and read-only prerequisites,
  fingerprints ordered rows and reports sensitive register ranges. A separate
  **host-test-only** fake-bus journal exercises write/readback and reverse
  restoration after failures; its code is excluded from the macOS kext.
  The real driver gains no bulk MMIO write path, and a generic register
  rollback would not guarantee reversal of MAC/analog side effects.
  Version 0.0.19 adds an address-only audit of those 714 entries (46 in the
  analog-shift range, 217 MAC/control, 451 PHY/gain). Neither the category
  nor the planning view implies that a register can safely be written.
  A separately gated `Ath9kExperimentalINIDigital` eighth experiment
  extends the sample-mode writer from 6 to 9 total register values:
  `0x9840`, `0x9844`, and `0x9850` are the three newly tested addresses.
  This test requires the original three-row and extended six-row phases
  to restore successfully, plus full-plan read-only validation and PCI
  Bus Master disabled. Each permitted value has a readback and the
  originals are restored in reverse order. It **never** submits the
  complete 714-row plan, nor any analog, MAC/control, RF or DMA command.
  Portable fault-injection tests and real AR9287 9/9 readback/restoration
  passed. Even exact readback/restoration is not proof that transient
  hardware side effects were reversed.
  Version 0.0.20 adds `AR9287ChannelPlan` (read-only 2412 MHz/HT20
  synthesizer calculation and register snapshots), `AR9287RFPlan` (EEPROM
  pier/target/CTL coverage audit), and `AR9287BringupPlan` (20 ordered
  stages and a 714-row write-free traversal of the 2G/HT20 INI plan).
  The IORegistry distinguishes completed, optional but pending, planned,
  and unimplemented phases. No channel tuning, general INI write path,
  regulatory TX authorization, noise-floor calibration or RF setup is
  implemented. Channel 14 is rejected for HT20. Host tests pass; physical
  AR9287 verification of version 0.0.20 is pending.
  Analog/radio sequencing, channel-specific hardware work and
  calibrated regulatory power limits are still missing.
  Never write arbitrary BAR0 addresses or EEPROM, change Bus Master Enable,
  install interrupts, run DMA, or claim a configured PHY. Readback is not
  proof of PLL lock. Sleep/wake MMIO management is not yet
  implemented; this is not an operational Wi-Fi driver.
- Stop DMA and interrupts before freeing any buffers.
- Do not expose an operational Ethernet/Wi-Fi interface during an
  identification-only milestone.
- AR9271 and other `ath9k_htc` USB devices need a separate transport/firmware
  subsystem and are out of scope for the initial PCI/PCIe implementation.

## Hardware milestones and next work

1. **0.0.4**: Validated PCI memory decode, BAR0 and SREV on the AR9287.
2. **0.0.5–0.0.6**: Read and validate the AR9287 EEPROM *base header* using a
   host-tested isolated parser. On 0.0.6, align image size and checksum limits
   with Linux and expose raw header diagnostics to investigate the first board's
   `invalid-length`. Modal RF calibration, per-channel power targets and real regulatory
   enforcement still need separate work before any transmission.
3. **0.0.7**: Interpret full AR9287 modal and calibration tables (read-only),
   CCK/OFDM/HT20/HT40 targets, and CTL edge records; verify decoded values
   against the actual AR9287 before attempting any RF setup. The final odd
   padding byte is **not** read (727-byte packed layout / 363 words).
4. **0.0.8**: Read RTC/reset/PLL status, prepare an AR9002 PCIe warm-reset
   plan and compute the default 2.4 GHz PLL value. Test real-hardware state
   without performing any reset, wake, or PLL write. Reserve actual reset
   execution for an explicit, bounded and recoverable hardware bring-up step.
5. **0.0.9**: Implement the gated PCIe AR9287 power-on RTC transition using
   a separate, restricted writable MMIO map, a 100 ms deadline, and a
   best-effort shutdown path. Confirmed `RTC_STATUS=ON` in 215 polls on the
   AR9287 on 2026-11-08; no MAC warm reset occurred in this version.
6. **0.0.10**: Implement an independently enabled PCIe AR9002 MAC warm
   reset only after validated AR9287 RTC Power-On. Require pre-reset `RTC=ON`,
   no active reset, and no PCIe sync timeout flags; assert the MAC warm bit
   for 100 us, then deassert and wait a bounded 100 ms. On error, try to
   deassert reset controls, preserving the RTC power-off path in `stop()`.
   Confirmed on AR9287: `warm-reset-complete`, RTC on, one poll.
7. **0.0.11**: Add a gated 2.4 GHz/20 MHz AR9287 PLL-divider write and
   derived-clock selection, with register readback and exact-value rollback.
   Confirmed on AR9287: `pll-registers-verified`, PLL 5164 and clock 2.
8. **0.0.12**: Preserve complete AR9287 1.1+ 2G/HT20 and 2G/HT40 mode
   rows and default CCK FIR separately. Host-test revision, masks, table
   bounds and six read-only PHY registers. Real AR9287 validation succeeded.
9. **0.0.13**: Stage full AR9287 revision 1.1+ common (365), RX gain (258),
   TX gain (45) and 2484 MHz CCK FIR (3) tables in model-specific code,
   with portable INI register primitives. Host-test their fingerprints and
   perform seven additional safe read-only digital register samples.
   **Do not write an incomplete mode/common/gain profile to PHY.**
10. **0.0.14**: After real-hardware 0.0.13 INI preflight validation, add a
    *fourth* disabled-by-default gate and test just `AR_PHY(0)=7` with a
    pre-write snapshot and verified immediate restoration. Require RTC,
    reset, PLL, EEPROM, calibration, chain masks, read-only INI and PCI
    checks. No bulk INI writes, RF calibration or transmission.
11. **0.0.15**: After the real AR9287 validated the 0.0.14 selector write,
    test the Linux external/internal ADDAC selector transition with an
    independent opt-in, fixed write allowlist, two snapshots and exact
    reverse-order restore. AR9287 must not import legacy AR5416 ADDAC rows.
    Real AR9287 test succeeded on 2026-11-08.
12. **0.0.16**: Use three explicit AR9287 2G/HT20 mode-table entries in a
    guarded write/readback/restore test, after ADDAC success, without bulk
    table application, transmitter enable, DMA, or operational PHY status.
    Real AR9287 write/readback/restoration verification succeeded.
13. **0.0.17**: Guarded follow-up of six 2G/HT20 mode-table rows in an
    independent opt-in, after success of the three-row experiment. Verify
    immediate recovery, including additional write-failure paths. Actual
    AR9287 testing succeeded (6/6 writes verified and restored).
14. **0.0.18**: Compile and preflight the complete 2G/HT20 mode/RX/TX/common
    table plan plus a separately staged normal CCK FIR profile. Publish a
    read-only table fingerprint, sizes and sensitive-address diagnostics.
    Exercise a per-write snapshot journal and error rollback on a fake MMIO
    bus only; do not add a bulk-write option to the real kernel extension.
15. **0.0.19**: Audit all 714 planned entries by address family and expose
    counts without writes. Add an eighth opt-in for a nine-entry mode-table
    snapshot/write/verify/restore experiment (six previous rows plus three
    new exact-value rows); host-test fault recovery before an AR9287 trial.
    Do not add general digital, analog or full-table writes.
16. **0.0.20**: Prepare channel-1 HT20 synthesizer/readback snapshots,
    audit 2412 MHz calibration/CTL coverage and preview an integrated
    20-stage PHY/INI bring-up without hardware writes. Walk all 714
    entries with bounds and sensitive-range checks; publish precise
    diagnostic states and add failure-path host tests.
17. **0.0.21**: Expand synthesizer readiness/chainmask 2x2 snapshot tests
    without claiming that the complete PHY is initialized.
18. **0.0.22**: Add the gated 714-row integrated INI/chainmask/synth
    transaction with a journal, rollback and PHY/TX held off.
19. **0.0.23–0.0.25**: Diagnose physical readback differences (`0x9864`
    dynamic CCA field, then `0xC968` returning zero after a delay) without
    bypassing strict failures.
20. **0.0.26**: Add a separately opted-in, eight-mismatch INI Survey,
    neighbor sampling and a deferred read-only INI comparison, retaining
    strict as the default and mandatory rollback for Survey.

Future work, dependent on the real AR9287 survey and the architecture gates
documented above:

1. Refactor PCI diagnostics into the portable `Ath9kHAL` contract while
   preserving existing hardware observations and recovery.
2. Validate PHY/RF activation and a bounded **RX-only beacon capture** on
   channel 1, with IRQ/DMA restricted to reception and no TX.
3. Implement full RX/TX networking, network controller integration,
   userspace connection policy, `IOUserClient`, secure key installation,
   scan/association and WPA2 in separate verified milestones.
4. Validate sleep/wake, regulatory limits, stability and throughput, then
   test another `ath9k` family device independently.

Linux source references: `ath9k/hw.c`, `ath9k/eeprom.c`,
`ath9k/eeprom_9287.c`, `ath9k/pci.c`, `ath9k/reg.h`,
`ath9k/ar9002_phy.c`, `ath9k/ar9002_hw.c`, `ath9k/ar9002_initvals.h`,
`ath9k/ar5008_phy.c`, `ath9k/ar9003_mac.c`.

### AR9004 coverage plan

The Linux Wireless product classification lists AR9485, AR9462, AR9565,
AR9580, AR9590, AR9592 and AR9550 under AR9004. The currently catalogued PCI
IDs are `0032` (AR9485), `0033` (AR9580-class), `0034` (AR9462), `0036`
(AR9565) and `0037` (AR1111 variant). These IDs are **not enabled**.
Models that share PCI IDs require revision/subsystem identification; AR9550
and other SoC/AHB products need a separate transport path from PCIe.

AR9004 must *not* be implemented by duplicating the AR9003 HAL. Keep shared
MAC/PHY and DMA descriptors in AR9003; put PLL/calibration, antenna, Bluetooth
coexistence and board quirks in device-specific modules as appropriate.

The Ath10kMac 0.0.91 project is an **architecture reference**, not a source
of portable ath9k WMI/HTT/BMI firmware logic.

### 0.0.33 — separação entre executor portável e autorização física

`AR9287OperationalStages` (controle de dependências), `AR9287BoardExecutor` (masked RMW digital), `AR9287AnalogPlan` (RF2G3/TOP2/OLC) e `AR9002AGCExecutor` (AGC e timeout) não recebem diretamente uma `IOPCIDevice`. Os executores recebem callbacks e são testados sem IOKit. No kernel a **única** nova capacidade de escrita é o experimento opt-in RTC/warm reset/PLL já existente, agrupado por `Ath9kExperimentalAR9287Stage1`. A execução de valores de placa/analógicos/AGC não foi ligada ao BAR0 até existir sequência RF com recuperação e calibrações completas. `Ath9kAR9287Stage1DiagnosticComplete` não pode conceder `HWPhase::PHYActive`, e Bus Master e TX permanecem desativados.


## AR9287 0.0.35 bounded calibration

The explicit `AR9287IntegratedINI` transaction invokes `AR9002PHYCalibrator` only when separately authorized. It verifies `AR_PHY_ACTIVE` bit 0 on enable, performs AGC/NF-start/IQ or reports a precise stage, then turns the PHY back off. It never enables PCI Bus Master or releases PCU RX/TX. Successful operations are **not** a persistent operational PHY, and hardware analog writes require cold reset before any repeated experiment.
