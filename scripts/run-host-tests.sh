#!/bin/sh
set -eu

PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
python3 "$PROJECT_DIR/tests/test_cycles.py"
python3 "$PROJECT_DIR/tests/test_eventos.py"
python3 "$PROJECT_DIR/tests/test_historico.py"
python3 "$PROJECT_DIR/tests/test_compare_stability.py"
python3 "$PROJECT_DIR/tests/test_physical_checks.py"
BUILD_DIR=$(mktemp -d)
trap 'rm -rf "$BUILD_DIR"' EXIT HUP INT TERM
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -I"$PROJECT_DIR/Ath9kMac/Hardware/80211" "$PROJECT_DIR/tests/test_release_028.cpp" -o "$BUILD_DIR/release28"
"$BUILD_DIR/release28"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -I"$PROJECT_DIR/Ath9kMac/Hardware/80211" "$PROJECT_DIR/tests/test_rc1.cpp" -o "$BUILD_DIR/rc1"
"$BUILD_DIR/rc1"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_chip_catalog.cpp" \
    "$PROJECT_DIR/Ath9kMac/Core/ChipCatalog.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/FamilyOps.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR5008/AR5008Ops.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR9002/AR9002Ops.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR9003/AR9003Ops.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR9004/AR9004Ops.cpp" \
    -o "$BUILD_DIR/test-chip-catalog"

"$BUILD_DIR/test-chip-catalog"
"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -I"$PROJECT_DIR/Ath9kMac/Hardware/80211" \
    "$PROJECT_DIR/tests/test_ht_bancada.cpp" -o "$BUILD_DIR/ht-ba"
"$BUILD_DIR/ht-ba"
echo "Ath9kMac: PCI families, legacy/AR9300 board identity and EDMA descriptor status tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_mmio_revision.cpp" \
    -o "$BUILD_DIR/test-mmio-revision"

"$BUILD_DIR/test-mmio-revision"
echo "Ath9kMac: bounds-checked MMIO and SREV decoder tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_reset.cpp" \
    -o "$BUILD_DIR/test-ar9002-reset"

"$BUILD_DIR/test-ar9002-reset"
echo "Ath9kMac: AR9002 RTC/PLL read-only preflight tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_power_on.cpp" \
    -o "$BUILD_DIR/test-ar9002-power-on"

"$BUILD_DIR/test-ar9002-power-on"
echo "Ath9kMac: AR9002 experimental RTC power-on tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_warm_reset.cpp" \
    -o "$BUILD_DIR/test-ar9002-warm-reset"

"$BUILD_DIR/test-ar9002-warm-reset"
echo "Ath9kMac: AR9002 experimental warm MAC reset tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_pll.cpp" \
    -o "$BUILD_DIR/test-ar9002-pll"

"$BUILD_DIR/test-ar9002-pll"
echo "Ath9kMac: AR9287 2.4 GHz experimental PLL/derived-clock tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_phy_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-phy-plan"

"$BUILD_DIR/test-ar9287-phy-plan"
echo "Ath9kMac: AR9287 PHY mode table and read-only probe tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_ini_tables.cpp" \
    -o "$BUILD_DIR/test-ar9287-ini-tables"

"$BUILD_DIR/test-ar9287-ini-tables"
echo "Ath9kMac: AR9287 complete common/RX/TX/CCK INI tables and preflight tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_phy_write.cpp" \
    -o "$BUILD_DIR/test-ar9287-phy-write"

"$BUILD_DIR/test-ar9287-phy-write"
echo "Ath9kMac: AR9287 guarded single-register PHY select write/restore tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_addac.cpp" \
    -o "$BUILD_DIR/test-ar9287-addac"

"$BUILD_DIR/test-ar9287-addac"
echo "Ath9kMac: AR9287 guarded ADDAC selector transition/restore tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_ini_mode_write.cpp" \
    -o "$BUILD_DIR/test-ar9287-ini-mode-write"

"$BUILD_DIR/test-ar9287-ini-mode-write"
echo "Ath9kMac: AR9287 guarded three-/six-/nine-register HT20 mode write/restore tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_chainmask.cpp" \
    -o "$BUILD_DIR/test-ar9287-chainmask"

"$BUILD_DIR/test-ar9287-chainmask"
echo "Ath9kMac: AR9287 guarded 2x2 RX/CAL/TX chainmask write/restore tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_ini_bulk_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-ini-bulk-plan"

"$BUILD_DIR/test-ar9287-ini-bulk-plan"
echo "Ath9kMac: AR9287 714-row 2G/HT20 INI plan and host-only rollback tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_channel_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-channel-plan"

"$BUILD_DIR/test-ar9287-channel-plan"
echo "Ath9kMac: AR9287 read-only channel and synthesizer plan tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_rf_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-rf-plan"

"$BUILD_DIR/test-ar9287-rf-plan"
echo "Ath9kMac: AR9287 EEPROM RF/board-data readiness audit tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_bringup_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-bringup-plan"

"$BUILD_DIR/test-ar9287-bringup-plan"
echo "Ath9kMac: AR9287 20-stage/714-row write-free PHY bringup preview tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_full_bringup.cpp" \
    -o "$BUILD_DIR/test-ar9287-full-bringup"

"$BUILD_DIR/test-ar9287-full-bringup"
echo "Ath9kMac: gated 714-row INI/2x2/synth transaction and recovery tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_beacon_parser.cpp" \
    -o "$BUILD_DIR/test-beacon-parser"

"$BUILD_DIR/test-beacon-parser"
echo "Ath9kMac: bounds-checked passive beacon parser tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_eeprom.cpp" \
    -o "$BUILD_DIR/test-eeprom"

"$BUILD_DIR/test-eeprom"
echo "Ath9kMac: AR9287 EEPROM parser and controller-status tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_linux_parity.cpp" \
    -o "$BUILD_DIR/test-ar9287-linux-parity"
"$BUILD_DIR/test-ar9287-linux-parity"
echo "Ath9kMac: Linux reset/PHY/RF/RX parity gates passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_linux_registers.cpp" \
    -o "$BUILD_DIR/test-ar9287-linux-registers"
"$BUILD_DIR/test-ar9287-linux-registers"
echo "Ath9kMac: Linux AR9287 override_ini/channel_regs portable values passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_rx_lifecycle.cpp" \
    -o "$BUILD_DIR/test-ar9002-rx-lifecycle"
"$BUILD_DIR/test-ar9002-rx-lifecycle"
echo "Ath9kMac: fail-closed hardware lifecycle and AR9002 legacy RX descriptor/ring safety tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_board_values.cpp" \
    -o "$BUILD_DIR/test-ar9287-board-values"
"$BUILD_DIR/test-ar9287-board-values"
echo "Ath9kMac: AR9287 EEPROM digital board-value planner (read-only) tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_rx_status.cpp" \
    -o "$BUILD_DIR/test-ar9002-rx-status"
"$BUILD_DIR/test-ar9002-rx-status"
echo "Ath9kMac: AR9002 legacy descriptor/status/beacon decoder tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_olc_plan.cpp" \
    -o "$BUILD_DIR/test-ar9287-olc-plan"
"$BUILD_DIR/test-ar9287-olc-plan"
echo "Ath9kMac: AR9287 OLC digital/analog-step planning tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_rx_preflight.cpp" -o "$BUILD_DIR/test-rx-preflight"
"$BUILD_DIR/test-rx-preflight"
echo "Ath9kMac: RX pre/post-power poison-pattern and MMIO validity tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_calibration_plan.cpp" -o "$BUILD_DIR/test-calibration-plan"
"$BUILD_DIR/test-calibration-plan"
echo "Ath9kMac: AR9287 AGC/PA/NF/IQ calibration planning and timeout gates passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_passive_rx_gate.cpp" -o "$BUILD_DIR/test-rx-gates"
"$BUILD_DIR/test-rx-gates"
echo "Ath9kMac: physical RX DMA/IRQ/stop prerequisite gates passed"

for test in test_ar9287_operational_stages test_ar9002_agc_executor test_ar9287_board_executor; do
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
        "$PROJECT_DIR/tests/$test.cpp" -o "$BUILD_DIR/$test"
    "$BUILD_DIR/$test"
    echo "Ath9kMac: $test passed"
done

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_analog_plan.cpp" -o "$BUILD_DIR/test-analog"
"$BUILD_DIR/test-analog"
echo "Ath9kMac: AR9287 analog EEPROM/RF2G3/OLC host-only model passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_integrated_ini.cpp" \
    -o "$BUILD_DIR/test-ar9287-integrated-ini"
"$BUILD_DIR/test-ar9287-integrated-ini"
echo "Ath9kMac: one-shot INI/PHY/AGC/NF/IQ mock and PHY-off safety tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_phy_calibrator.cpp" \
    -o "$BUILD_DIR/test-ar9002-phy-calibrator"
"$BUILD_DIR/test-ar9002-phy-calibrator"
echo "Ath9kMac: AR9002 AGC/NF-start/IQ-calibration model, timeout and data guards passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_async_nf_iq.cpp" \
    -o "$BUILD_DIR/test-ar9002-async-nf-iq"
"$BUILD_DIR/test-ar9002-async-nf-iq"
echo "Ath9kMac: asynchronous NF bootstrap / IQ pending, success, timeout and cancel tests passed"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9287_linux_rf_power.cpp" -o "$BUILD_DIR/test-linux-rf-power"
"$BUILD_DIR/test-linux-rf-power"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    "$PROJECT_DIR/tests/test_ar9002_rx_engine.cpp" -o "$BUILD_DIR/test-rx-engine"
"$BUILD_DIR/test-rx-engine"

"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -DCBC=0 -DCTR=0 -c \
    "$PROJECT_DIR/Ath9kMac/Hardware/80211/TinyAES/aes.c" -o "$BUILD_DIR/aes.o"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    -I"$PROJECT_DIR/tests/iokit_shims" \
    "$PROJECT_DIR/tests/test_macos_passive_rx_adapter.cpp" "$BUILD_DIR/aes.o" -o "$BUILD_DIR/test-macos-rx-adapter"
"$BUILD_DIR/test-macos-rx-adapter"

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
    -I"$PROJECT_DIR/tests/iokit_shims" \
    "$PROJECT_DIR/tests/test_macos_continuous_rx_adapter.cpp" "$BUILD_DIR/aes.o" -o "$BUILD_DIR/test-macos-continuous-rx-adapter"
"$BUILD_DIR/test-macos-continuous-rx-adapter"

for test in test_parity_014 test_macos_peer_width test_station_parity test_tx_amsdu test_macos_tx_amsdu test_smps_ba_timers test_macos_smps test_macos_ba_timers test_macos_native_frontend test_active_scan test_macos_active_scan test_station_power_save test_macos_station_power test_macos_lifecycle_regressions test_station_supervision test_macos_station_supervision test_ar9287_ctl_domain test_wmm test_macos_wmm test_ba_multitid test_macos_ba_multitid test_radio_discovery test_ar9287_pcie_power test_macos_device_pm test_macos_control test_ar9002_tx_fifo test_macos_tx_fifo test_regulatory_policy test_macos_regulatory test_station test_rx_data test_ar9002_tx_linux test_ar9002_multirate_linux test_legacy_rate_control test_ar9002_tx_stop test_ar9002_ani test_ar9002_periodic_nf test_ccmp test_wpa2 test_macos_station_adapter test_macos_wpa2_adapter test_macos_multirate_adapter test_macos_dma_recovery test_macos_rx_overrun test_macos_streaming_rx test_macos_rx_lookahead test_macos_runtime_recovery test_macos_tx_pipeline test_macos_rx_budget test_legacy_tx_policy test_macos_rx_transactions test_macos_security_failures test_macos_rfkill_policy test_macos_network_frontend test_macos_restore_failures test_macos_legacy_tx_policy test_ht20_protocol test_ht_reorder test_macos_ht_runtime test_macos_ht_failures test_macos_ht_completion test_macos_tx_timer; do
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic \
        -I"$PROJECT_DIR/tests/iokit_shims" \
        "$PROJECT_DIR/tests/$test.cpp" "$BUILD_DIR/aes.o" -o "$BUILD_DIR/$test"
    "$BUILD_DIR/$test"
    echo "Ath9kMac: $test passed"
done
python3 "$PROJECT_DIR/tests/test_station_configuration.py"
python3 "$PROJECT_DIR/tests/test_family_plist.py"
python3 "$PROJECT_DIR/tests/test_network_interface_parser.py"
python3 "$PROJECT_DIR/tests/test_kext_validation.py"
python3 "$PROJECT_DIR/tests/test_build_macos.py"
python3 "$PROJECT_DIR/tests/test_tx_performance.py"
python3 -B "$PROJECT_DIR/tests/test_stability.py"
python3 "$PROJECT_DIR/tests/test_rx_accounting.py"
python3 "$PROJECT_DIR/scripts/generate-regulatory.py" --check


# Advanced radio/security regressions exercise the production adapter.
for test in test_macos_ht_parity test_macos_bsd_rx_accounting test_macos_external_scan test_macos_rx_snapshot test_macos_control_tx_recovery test_pmf test_hw_ccmp test_ht40_linux test_ht40_policy_calibration test_macos_advanced test_macos_audit_fixes test_macos_rx_crypto test_macos_background_channels test_macos_external_security; do
    "${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -I"$PROJECT_DIR/tests/iokit_shims" \
      "$PROJECT_DIR/tests/$test.cpp" "$BUILD_DIR/aes.o" -o "$BUILD_DIR/$test"
    "$BUILD_DIR/$test"
done

"${CXX:-c++}" -std=c++17 -Wall -Wextra -Werror -pedantic -I"$PROJECT_DIR/tests/iokit_shims" \
    "$PROJECT_DIR/tests/test_macos_startup.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR5008/AR5008Ops.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR9003/AR9003Ops.cpp" \
    "$PROJECT_DIR/Ath9kMac/Hardware/Families/AR9004/AR9004Ops.cpp" \
    "$BUILD_DIR/aes.o" -o "$BUILD_DIR/test-startup"
"$BUILD_DIR/test-startup"

sh "$PROJECT_DIR/scripts/run-family-tests.sh"
