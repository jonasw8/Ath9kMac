/*
 * Copyright (c) 2010-2011 Atheros Communications Inc.
 * Copyright (c) 2011-2012 Qualcomm Atheros Inc.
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
/* ISC. Checkpoints from ath9k/ar9003_2p2_initvals.h, in actual reset order.
 * Values by 5G20, 5G40, 2G40, 2G20. This is a reference, never an MMIO source.
 * Changes to the Linux INI arrays must be reviewed against this baseline. */
static const struct { u32 address, values[4]; } ospreyProfile[] = {
    {0x08244, {0x0010f400, 0x0010f400, 0x0010f400, 0x0010f400}},
    {0x0824c, {0x0001e800, 0x0001e800, 0x0001e800, 0x0001e800}},
    {0x08264, {0x9d400010, 0x9d400010, 0x9d400010, 0x9d400010}},
    {0x09834, {0x6400a190, 0x6400a190, 0x6400a190, 0x6400a190}},
    {0x0983c, {0x14000600, 0x14000600, 0x14000600, 0x14000600}},
    {0x09d10, {0x01884061, 0x01884061, 0x01884061, 0x01884061}},
    {0x09e40, {0x0d261800, 0x0d261800, 0x0d261800, 0x0d261800}},
    {0x0a3f4, {0x00000000, 0x00000000, 0x00000000, 0x00000000}},
    {0x0a3f8, {0x0c9bd380, 0x0c9bd380, 0x0c9bd380, 0x0c9bd380}},
    {0x0a448, {0x05000080, 0x05000080, 0x05000080, 0x05000080}},
    {0x16294, {0x458a214f, 0x458a214f, 0x458a214f, 0x458a214f}},
    {0x08120, {0x18f04800, 0x18f04800, 0x18f04810, 0x18f04810}},
    {0x09e3c, {0xcf946220, 0xcf946220, 0xcf946220, 0xcf946220}},
    {0x0a204, {0x000036c0, 0x000036c4, 0x000036c4, 0x000036c0}},
    {0x0a22c, {0x01026a2f, 0x01026a2f, 0x01026a2f, 0x01026a2f}},
    {0x0a2c4, {0x00058d18, 0x00058d18, 0x00058d18, 0x00058d18}},
    {0x0a2d0, {0x00041983, 0x00041983, 0x00041981, 0x00041982}},
    {0x0a2d8, {0x7999a83b, 0x7999a83b, 0x7999a83b, 0x7999a83b}},
    {0x1610c, {0xc8000000, 0xc0000000, 0xc0000000, 0xc0000000}},
    {0x1650c, {0xc8000000, 0xc0000000, 0xc0000000, 0xc0000000}},
    {0x1690c, {0xc8000000, 0xc0000000, 0xc0000000, 0xc0000000}},
};
_Static_assert(ARRAY_SIZE(ospreyProfile)==21,"Osprey checkpoint count");
static void observe_osprey(struct ath_hw *ah,u32 reg,u32 value)
{
    for(unsigned i=0;i<ARRAY_SIZE(ospreyProfile);++i){
        if(ospreyProfile[i].address!=reg)continue;
        if(i!=ah->macIniCount||ah->macIniMode<1||ah->macIniMode>4||
           value!=ospreyProfile[i].values[ah->macIniMode-1])
            ah->macIniMismatch|=BIT(i);
        if(ah->macIniCount<255)++ah->macIniCount;
        return;
    }
}
