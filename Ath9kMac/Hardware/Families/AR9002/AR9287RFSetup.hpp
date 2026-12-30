/*
 * Copyright (c) 2008-2011 Atheros Communications Inc.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */

#pragma once
#include "../../Common/RegisterPlan.hpp"
#include "../../80211/ChannelSpec.hpp"
#include "../../EEPROM/AR9287Calibration.hpp"
#include "AR9287ChannelPlan.hpp"

// Linux ath9k snapshot 2687c848e578: ar5008_phy.c, ar9002_phy.c, hw.c.
// AR9287 1.1+, full-rate 2 GHz HT20 only. No DMA/TX enable operations.
namespace Ath9k { namespace AR9287RFSetup {
inline int absolute(int x) { return x < 0 ? -x : x; }
constexpr uint32_t AR_PHY_BIN_MASK2_1 = 0x00009988U;
constexpr uint32_t AR_PHY_BIN_MASK2_2 = 0x0000998cU;
constexpr uint32_t AR_PHY_BIN_MASK2_3 = 0x00009990U;
constexpr uint32_t AR_PHY_BIN_MASK2_4 = 0x00009994U;
constexpr uint32_t AR_PHY_BIN_MASK_1 = 0x00009900U;
constexpr uint32_t AR_PHY_BIN_MASK_2 = 0x00009904U;
constexpr uint32_t AR_PHY_BIN_MASK_3 = 0x00009908U;
constexpr uint32_t AR_PHY_CHANNEL_MASK_01_30 = 0x000099d4U;
constexpr uint32_t AR_PHY_CHANNEL_MASK_31_60 = 0x000099d8U;
constexpr uint32_t AR_PHY_MASK2_M_00_15 = 0x0000a3acU;
constexpr uint32_t AR_PHY_MASK2_M_16_30 = 0x0000a3a8U;
constexpr uint32_t AR_PHY_MASK2_M_31_45 = 0x0000a3a4U;
constexpr uint32_t AR_PHY_MASK2_P_15_01 = 0x0000a3b8U;
constexpr uint32_t AR_PHY_MASK2_P_30_16 = 0x0000a3bcU;
constexpr uint32_t AR_PHY_MASK2_P_45_31 = 0x0000a3c0U;
constexpr uint32_t AR_PHY_MASK2_P_61_45 = 0x0000a3c4U;
constexpr uint32_t AR_PHY_MASK_CTL = 0x0000990cU;
constexpr uint32_t AR_PHY_PILOT_MASK_01_30 = 0x0000a3b0U;
constexpr uint32_t AR_PHY_PILOT_MASK_31_60 = 0x0000a3b4U;
constexpr uint32_t AR_PHY_TIMING10 = 0x0000999cU;
constexpr uint32_t AR_PHY_TIMING7 = 0x00009980U;
constexpr uint32_t AR_PHY_TIMING8 = 0x00009984U;
constexpr uint32_t AR_PHY_TIMING9 = 0x00009998U;
constexpr uint32_t AR_PHY_VIT_MASK2_M_46_61 = 0x0000a3a0U;
inline bool commonSpurMasks(RegisterPlan &p, int bin)
{
	int cur_bin;
	int upper, lower, cur_vit_mask;
	int i;
	int8_t mask_m[123] = {0};
	int8_t mask_p[123] = {0};
	int8_t mask_amt;
	int tmp_mask;
	static const int pilot_mask_reg[4] = {
		AR_PHY_TIMING7, AR_PHY_TIMING8,
		AR_PHY_PILOT_MASK_01_30, AR_PHY_PILOT_MASK_31_60
	};
	static const int chan_mask_reg[4] = {
		AR_PHY_TIMING9, AR_PHY_TIMING10,
		AR_PHY_CHANNEL_MASK_01_30, AR_PHY_CHANNEL_MASK_31_60
	};
	static const int inc[4] = { 0, 100, 0, 0 };

	cur_bin = -6000;
	upper = bin + 100;
	lower = bin - 100;

	for (i = 0; i < 4; i++) {
		int pilot_mask = 0;
		int chan_mask = 0;
		int bp = 0;

		for (bp = 0; bp < 30; bp++) {
			if ((cur_bin > lower) && (cur_bin < upper)) {
				pilot_mask = pilot_mask | 0x1 << bp;
				chan_mask = chan_mask | 0x1 << bp;
			}
			cur_bin += 100;
		}
		cur_bin += inc[i];
		if (!p.put(pilot_mask_reg[i], static_cast<uint32_t>(pilot_mask))) return false;
		if (!p.put(chan_mask_reg[i], static_cast<uint32_t>(chan_mask))) return false;
	}

	cur_vit_mask = 6100;
	upper = bin + 120;
	lower = bin - 120;

	for (i = 0; i < 123; i++) {
		if ((cur_vit_mask > lower) && (cur_vit_mask < upper)) {
			/* workaround for gcc bug #37014 */
			volatile int tmp_v = absolute(cur_vit_mask - bin);

			if (tmp_v < 75)
				mask_amt = 1;
			else
				mask_amt = 0;
			if (cur_vit_mask < 0)
				mask_m[absolute(cur_vit_mask / 100)] = mask_amt;
			else
				mask_p[cur_vit_mask / 100] = mask_amt;
		}
		cur_vit_mask -= 100;
	}

	tmp_mask = (mask_m[46] << 30) | (mask_m[47] << 28)
		| (mask_m[48] << 26) | (mask_m[49] << 24)
		| (mask_m[50] << 22) | (mask_m[51] << 20)
		| (mask_m[52] << 18) | (mask_m[53] << 16)
		| (mask_m[54] << 14) | (mask_m[55] << 12)
		| (mask_m[56] << 10) | (mask_m[57] << 8)
		| (mask_m[58] << 6) | (mask_m[59] << 4)
		| (mask_m[60] << 2) | (mask_m[61] << 0);
	if (!p.put(AR_PHY_BIN_MASK_1, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_VIT_MASK2_M_46_61, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_m[31] << 28)
		| (mask_m[32] << 26) | (mask_m[33] << 24)
		| (mask_m[34] << 22) | (mask_m[35] << 20)
		| (mask_m[36] << 18) | (mask_m[37] << 16)
		| (mask_m[48] << 14) | (mask_m[39] << 12)
		| (mask_m[40] << 10) | (mask_m[41] << 8)
		| (mask_m[42] << 6) | (mask_m[43] << 4)
		| (mask_m[44] << 2) | (mask_m[45] << 0);
	if (!p.put(AR_PHY_BIN_MASK_2, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_M_31_45, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_m[16] << 30) | (mask_m[16] << 28)
		| (mask_m[18] << 26) | (mask_m[18] << 24)
		| (mask_m[20] << 22) | (mask_m[20] << 20)
		| (mask_m[22] << 18) | (mask_m[22] << 16)
		| (mask_m[24] << 14) | (mask_m[24] << 12)
		| (mask_m[25] << 10) | (mask_m[26] << 8)
		| (mask_m[27] << 6) | (mask_m[28] << 4)
		| (mask_m[29] << 2) | (mask_m[30] << 0);
	if (!p.put(AR_PHY_BIN_MASK_3, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_M_16_30, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_m[0] << 30) | (mask_m[1] << 28)
		| (mask_m[2] << 26) | (mask_m[3] << 24)
		| (mask_m[4] << 22) | (mask_m[5] << 20)
		| (mask_m[6] << 18) | (mask_m[7] << 16)
		| (mask_m[8] << 14) | (mask_m[9] << 12)
		| (mask_m[10] << 10) | (mask_m[11] << 8)
		| (mask_m[12] << 6) | (mask_m[13] << 4)
		| (mask_m[14] << 2) | (mask_m[15] << 0);
	if (!p.put(AR_PHY_MASK_CTL, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_M_00_15, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_p[15] << 28)
		| (mask_p[14] << 26) | (mask_p[13] << 24)
		| (mask_p[12] << 22) | (mask_p[11] << 20)
		| (mask_p[10] << 18) | (mask_p[9] << 16)
		| (mask_p[8] << 14) | (mask_p[7] << 12)
		| (mask_p[6] << 10) | (mask_p[5] << 8)
		| (mask_p[4] << 6) | (mask_p[3] << 4)
		| (mask_p[2] << 2) | (mask_p[1] << 0);
	if (!p.put(AR_PHY_BIN_MASK2_1, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_P_15_01, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_p[30] << 28)
		| (mask_p[29] << 26) | (mask_p[28] << 24)
		| (mask_p[27] << 22) | (mask_p[26] << 20)
		| (mask_p[25] << 18) | (mask_p[24] << 16)
		| (mask_p[23] << 14) | (mask_p[22] << 12)
		| (mask_p[21] << 10) | (mask_p[20] << 8)
		| (mask_p[19] << 6) | (mask_p[18] << 4)
		| (mask_p[17] << 2) | (mask_p[16] << 0);
	if (!p.put(AR_PHY_BIN_MASK2_2, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_P_30_16, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_p[45] << 28)
		| (mask_p[44] << 26) | (mask_p[43] << 24)
		| (mask_p[42] << 22) | (mask_p[41] << 20)
		| (mask_p[40] << 18) | (mask_p[39] << 16)
		| (mask_p[38] << 14) | (mask_p[37] << 12)
		| (mask_p[36] << 10) | (mask_p[35] << 8)
		| (mask_p[34] << 6) | (mask_p[33] << 4)
		| (mask_p[32] << 2) | (mask_p[31] << 0);
	if (!p.put(AR_PHY_BIN_MASK2_3, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_P_45_31, static_cast<uint32_t>(tmp_mask))) return false;

	tmp_mask = (mask_p[61] << 30) | (mask_p[60] << 28)
		| (mask_p[59] << 26) | (mask_p[58] << 24)
		| (mask_p[57] << 22) | (mask_p[56] << 20)
		| (mask_p[55] << 18) | (mask_p[54] << 16)
		| (mask_p[53] << 14) | (mask_p[52] << 12)
		| (mask_p[51] << 10) | (mask_p[50] << 8)
		| (mask_p[49] << 6) | (mask_p[48] << 4)
		| (mask_p[47] << 2) | (mask_p[46] << 0);
	if (!p.put(AR_PHY_BIN_MASK2_4, static_cast<uint32_t>(tmp_mask))) return false;
	if (!p.put(AR_PHY_MASK2_P_61_45, static_cast<uint32_t>(tmp_mask))) return false;
    return true;
}

struct Plan {
    RegisterPlan registers;
    uint16_t frequencyMHz = 0;
    bool spurSelected = false;
    int16_t spurOffsetMHz = 0;
};
constexpr uint32_t clockMHz(uint8_t revision,bool wide=false) { return (revision >= 3 ? 117U : 44U)*(wide?2U:1U); }
inline bool supportedFrequency(uint16_t mhz) {
    return mhz >= 2412 && mhz <= 2472 && (mhz - 2412) % 5 == 0;
}
inline void deltaSlopeValues(uint32_t scaled, uint32_t &mantissa, uint32_t &exponent) {
    unsigned high = 31;
    while (high && !(scaled & (1U << high))) --high;
    const unsigned coefExp = 14U + 24U - high;
    const unsigned shift = 24U - coefExp;
    mantissa = (scaled + (1U << (shift - 1U))) >> shift;
    exponent = coefExp - 16U;
}
inline bool prepare(const AR9287Calibration::Decoded &b, uint16_t mhz, Plan &out,int8_t secondary=0) {
    out = Plan();
    const ChannelSpec spec{uint8_t((mhz-2407U)/5U),secondary};
    if (!spec.valid2GHz() || spec.controlMHz()!=mhz || !supportedFrequency(mhz) || b.spurCount > AR9287Calibration::kSpurs) return false;
    out.frequencyMHz = mhz;
    auto &p = out.registers;
    uint32_t man = 0, exp = 0;
    const uint32_t scaled = 0x64000000U / spec.centerMHz();
    deltaSlopeValues(scaled, man, exp);
    if (!p.add(0x9814U, 0xffffe000U, (man << 17) | (exp << 13))) return false;
    deltaSlopeValues((9U * scaled) / 10U, man, exp);
    if (!p.add(0x99d0U, 0x0007ffffU, (man << 4) | exp)) return false;
    // Linux clears CCK MRC even when the EEPROM has no nearby spur.
    if (!p.add(0xa22cU, 0x40U, 0U)) return false;
    int spur = 0;
    for (unsigned i = 0; i < AR9287Calibration::kSpurs; ++i) {
        const uint16_t raw = b.spurs[i].channel;
        if (raw == 0x8000U) break; // AR_NO_SPUR terminates the Linux list.
        if (!raw || raw == 0xffffU) continue; // empty/unprogrammed data
        const int offset = int(raw / 10U) + 2300 - int(spec.centerMHz());
        if (offset > (spec.wide()?-19:-10) && offset < (spec.wide()?19:10)) {
            spur = offset; out.spurSelected = true; out.spurOffsetMHz = int16_t(offset); break;
        }
    }
    if (!out.spurSelected) return true;
    if (!p.add(0x9920U, 0xf0000000U, 0xf0000000U)) return false;
    const uint32_t spurReg = (0xffU << 18) | 0x20000U | (0xffU << 9) | 0x100U | 40U;
    if (!p.put(0x994cU, spurReg)) return false;
    const uint32_t phase = uint32_t((spur * (spec.wide()?262144:524288)) / 10) & 0x000fffffU;
    const int offset=spec.wide()?(spur<0?spur+10:spur-10):spur;
    const uint32_t freqSD = uint32_t((offset * 2048) / 44) & 0x3ffU;
    if (!p.put(0x99a0U, 0x40000000U | (freqSD << 20) | phase) ||
        !p.put(0x99c0U, spec.wide()&&spur<0?0x10000000U:0U)) return false;
    return commonSpurMasks(p, spur * 320);
}
inline bool prepareAsyncFIFO(uint8_t revision, RegisterPlan &p) {
    p = RegisterPlan();
    if (!revision) return false;
    if (revision < 3) return true;
    return p.add(0x8358U, 0x400U, 0x400U) &&
           p.add(0xa200U, 0x80U, 0x80U) &&
           p.add(0x8358U, 0x80000000U, 0U) &&
           p.add(0x8358U, 0x80000000U, 0x80000000U);
}
// Linux ath9k_hw_init_global_settings, coverage_class=0, slot=9 us,
// HT20 full-rate. Existing latency fields are preserved on revisions <1.3.
inline bool prepareMAC(uint8_t revision, uint32_t oldUsec, uint32_t oldEIFS, RegisterPlan &p,bool wide=false) {
    p = RegisterPlan();
    if (!revision) return false;
    const uint32_t clk = clockMHz(revision,wide);
    const uint32_t sourceUsec = revision >= 3 ? 0x12e00074U : oldUsec;
    const uint32_t eifsUs = revision >= 3 ? 363U : oldEIFS / clk;
    if (!p.put(0x1030U, 8U * clk) || !p.put(0x1070U, 9U * clk) ||
        !p.add(0x8014U, 0x3fff3fffU, 64U * clk | ((48U * clk) << 16)) ||
        !p.put(0x10b0U, eifsUs * clk) ||
        !p.add(0x801cU, wide?0x1fffC0ffU:0x1fffC07fU, (clk - 1U) | (sourceUsec & 0x1fffc000U))) return false;
    if (revision < 3) return true;
    return p.add(0x8264U, 0x20000000U, 0x20000000U) &&
           p.add(0x4024U, 0xc0U, 3U << 6) &&
           p.add(0x8344U, 0x00020000U, 0x00020000U);
}
inline bool writable(uint32_t off) {
    constexpr uint32_t list[] = {
        0x9814,0x99d0,0xa22c,0x9920,0x994c,0x99a0,0x99c0,
        0x8358,0xa200,0x1030,0x1070,0x8014,0x10b0,0x801c,0x8264,0x4024,0x8344,0x4054,0x404c,
        0x9980,0x9984,0xa3b0,0xa3b4,0x9998,0x999c,0x99d4,0x99d8,
        0x9900,0x9904,0x9908,0x990c,0x9988,0x998c,0x9990,0x9994,
        0xa3a0,0xa3a4,0xa3a8,0xa3ac,0xa3b8,0xa3bc,0xa3c0,0xa3c4
    };
    for (uint32_t v : list) if (off == v) return true;
    return false;
}
} }
