// The game's two readers of the costume threshold table, copied so the table index never passes its last word (costume
// library plan, Task 9, ruling C61; census notes/research/2026-11-24-c250-census.md Q3, ruling C11).
//
// The table: 15 words at 0x82C42540 (unlocks::kThresholdTable). Both functions read it at (count as a byte) - 2, where the
// count is the save's costume count (P+0x3FC2), lowered by one as a byte when her costumes are complete (sub_82408398;
// in sub_8249A710 also when r5 != 0). Up to 17 costumes that index stayed inside the table; with up to 255 (the library) it
// would read the pointer words after it, an arbitrary threshold.
//   sub_8249A710  the threshold for one character's next costume (callers sub_824C29F0, sub_824C4F60); returns it in r3
//   sub_824C5BD0  the award loop over 23 characters: an award (type 10) when the stat r4 reaches her threshold, read only
//                 while her count is below her maximum
// Each CopyOf_ function below is the generated body (generated/default/dead_or_alive_4_recomp.15.cpp and .16.cpp,
// DEFINE_REX_FUNC of the same name) copied verbatim, tabs and PowerPC comments included, with ONE line added: right after
// the line that forms the table offset (rlwinm ..,2,0,29), the offset is formed again from unlocks::ThresholdRead(the
// adjusted count, 2). That line, and only that one, ends with the marker comment threshold_clamp. ThresholdRead keeps the
// game's own index wherever it is at most 14 (a negative one too: the retail game reads the word before the table for a
// girl of two costumes at her maximum), so every count a match process holds (max <= 17, ruling C60) reads the word the
// original reads; past 14 it reads word 14. tests/tools/test_threshold_copies.py compares each copy with the generated body
// line for line; after a regeneration that changes a body, copy it again and re-apply the rule.
//
// Both hooks apply in every process (offline, session, replay): the same words as the originals for every count up to 17.

#include <cstdint>

#include <rex/ppc/hook.h>
#include <rex/ppc/context.h>

#include "doa4_unlocks.h"
#include "generated/default/dead_or_alive_4_funcs.h"  // v0.12.0: the pch with the macros (0A S4c-d)
#include "rollback/rb_announce.h"


static void CopyOf_sub_8249A710(PPCContext& __restrict ctx, uint8_t* base) {
	REX_FUNC_PROLOGUE();
	u32 ea{};
	// mflr r12
	ctx.r12.u64 = ctx.lr;
	// bl 0x82a02dfc
	ctx.lr = 0x8249A718;
	__savegprlr_29(ctx, base);
	// stwu r1,-240(r1)
	ea = -240 + ctx.r1.u32;
	REX_STACK_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// lis r11,-32058
	ctx.r11.s64 = -2100953088;
	// mr r31,r4
	ctx.r31.u64 = ctx.r4.u64;
	// addi r11,r11,-24556
	ctx.r11.s64 = ctx.r11.s64 + -24556;
	// clrlwi r4,r3,24
	ctx.r4.u64 = ctx.r3.u32 & 0xFF;
	// lis r10,-32058
	ctx.r10.s64 = -2100953088;
	// addi r10,r10,-24584
	ctx.r10.s64 = ctx.r10.s64 + -24584;
	// lbzx r3,r4,r11
	ctx.r3.u64 = REX_LOAD_U8(ctx.r4.u32 + ctx.r11.u32);
	// mr r11,r3
	ctx.r11.u64 = ctx.r3.u64;
	// lbzx r10,r11,r10
	ctx.r10.u64 = REX_LOAD_U8(ctx.r11.u32 + ctx.r10.u32);
	// lis r11,-31997
	ctx.r11.s64 = -2096955392;
	// lwz r11,23752(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 23752);
	// add r10,r10,r11
	ctx.r10.u64 = ctx.r10.u64 + ctx.r11.u64;
	// lbz r8,16322(r10)
	ctx.r8.u64 = REX_LOAD_U8(ctx.r10.u32 + 16322);
	// bl 0x82408398
	ctx.lr = 0x8249A754;
	sub_82408398(ctx, base);
	// cmpwi cr6,r3,0
	ctx.cr6.Compare<i32>(ctx.r3.s32, 0, ctx.xer);
	// bne cr6,0x8249a764
	if (!ctx.cr6.eq) goto loc_8249A764;
	// cmpwi cr6,r5,0
	ctx.cr6.Compare<i32>(ctx.r5.s32, 0, ctx.xer);
	// beq cr6,0x8249a770
	if (ctx.cr6.eq) goto loc_8249A770;
loc_8249A764:
	// clrlwi r11,r8,24
	ctx.r11.u64 = ctx.r8.u32 & 0xFF;
	// addi r9,r11,255
	ctx.r9.s64 = ctx.r11.s64 + 255;
	// clrlwi r8,r9,24
	ctx.r8.u64 = ctx.r9.u32 & 0xFF;
loc_8249A770:
	// clrlwi r30,r8,24
	ctx.r30.u64 = ctx.r8.u32 & 0xFF;
	// lis r11,-32060
	ctx.r11.s64 = -2101084160;
	// addi r6,r30,-2
	ctx.r6.s64 = ctx.r30.s64 + -2;
	// addi r11,r11,9536
	ctx.r11.s64 = ctx.r11.s64 + 9536;
	// rlwinm r5,r6,2,0,29
	ctx.r5.u64 = __builtin_rotateleft64(ctx.r6.u32 | (ctx.r6.u64 << 32), 2) & 0xFFFFFFFC;
	ctx.r5.u64 = static_cast<u32>(doa4::unlocks::ThresholdRead(ctx.r30.u32, 2)) << 2;  // threshold_clamp
	// lis r8,4194
	ctx.r8.s64 = 274857984;
	// cmplwi cr6,r31,0
	ctx.cr6.Compare<u32>(ctx.r31.u32, 0, ctx.xer);
	// ori r7,r8,19923
	ctx.r7.u64 = ctx.r8.u64 | 19923;
	// lwzx r3,r5,r11
	ctx.r3.u64 = REX_LOAD_U32(ctx.r5.u32 + ctx.r11.u32);
	// lis r11,-32060
	ctx.r11.s64 = -2101084160;
	// lwz r11,9532(r11)
	ctx.r11.u64 = REX_LOAD_U32(ctx.r11.u32 + 9532);
	// mullw r11,r3,r11
	ctx.r11.s64 = static_cast<i64>(ctx.r3.s32) * static_cast<i64>(ctx.r11.s32);
	// mulhwu r10,r11,r7
	ctx.r10.u64 = (static_cast<u64>(ctx.r11.u32) * static_cast<u64>(ctx.r7.u32)) >> 32;
	// rlwinm r29,r10,26,6,31
	ctx.r29.u64 = __builtin_rotateleft64(ctx.r10.u32 | (ctx.r10.u64 << 32), 26) & 0x3FFFFFF;
	// beq cr6,0x8249a900
	if (ctx.cr6.eq) goto loc_8249A900;
	// cmplwi cr6,r4,22
	ctx.cr6.Compare<u32>(ctx.r4.u32, 22, ctx.xer);
	// bgt cr6,0x8249a8d0
	if (ctx.cr6.gt) goto loc_8249A8D0;
	// lis r12,-32182
	ctx.r12.s64 = -2109079552;
	// addi r12,r12,-22580
	ctx.r12.s64 = ctx.r12.s64 + -22580;
	// rlwinm r0,r4,2,0,29
	ctx.r0.u64 = __builtin_rotateleft64(ctx.r4.u32 | (ctx.r4.u64 << 32), 2) & 0xFFFFFFFC;
	// lwzx r0,r12,r0
	ctx.r0.u64 = REX_LOAD_U32(ctx.r12.u32 + ctx.r0.u32);
	// mtctr r0
	ctx.ctr.u64 = ctx.r0.u64;
	// bctr 
	switch (ctx.r4.u32) {
	case 0:
		goto loc_8249A828;
	case 1:
		goto loc_8249A830;
	case 2:
		goto loc_8249A838;
	case 3:
		goto loc_8249A840;
	case 4:
		goto loc_8249A848;
	case 5:
		goto loc_8249A8D0;
	case 6:
		goto loc_8249A850;
	case 7:
		goto loc_8249A858;
	case 8:
		goto loc_8249A860;
	case 9:
		goto loc_8249A868;
	case 10:
		goto loc_8249A870;
	case 11:
		goto loc_8249A878;
	case 12:
		goto loc_8249A880;
	case 13:
		goto loc_8249A888;
	case 14:
		goto loc_8249A890;
	case 15:
		goto loc_8249A898;
	case 16:
		goto loc_8249A8A0;
	case 17:
		goto loc_8249A8A8;
	case 18:
		goto loc_8249A8B0;
	case 19:
		goto loc_8249A8B8;
	case 20:
		goto loc_8249A8C0;
	case 21:
		goto loc_8249A8D0;
	case 22:
		goto loc_8249A8C8;
	default:
		__builtin_trap(); // Switch case out of range
	}
loc_8249A828:
	// li r3,579
	ctx.r3.s64 = 579;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A830:
	// li r3,580
	ctx.r3.s64 = 580;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A838:
	// li r3,581
	ctx.r3.s64 = 581;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A840:
	// li r3,582
	ctx.r3.s64 = 582;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A848:
	// li r3,583
	ctx.r3.s64 = 583;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A850:
	// li r3,585
	ctx.r3.s64 = 585;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A858:
	// li r3,586
	ctx.r3.s64 = 586;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A860:
	// li r3,587
	ctx.r3.s64 = 587;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A868:
	// li r3,588
	ctx.r3.s64 = 588;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A870:
	// li r3,591
	ctx.r3.s64 = 591;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A878:
	// li r3,592
	ctx.r3.s64 = 592;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A880:
	// li r3,595
	ctx.r3.s64 = 595;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A888:
	// li r3,600
	ctx.r3.s64 = 600;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A890:
	// li r3,599
	ctx.r3.s64 = 599;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A898:
	// li r3,590
	ctx.r3.s64 = 590;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8A0:
	// li r3,597
	ctx.r3.s64 = 597;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8A8:
	// li r3,598
	ctx.r3.s64 = 598;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8B0:
	// li r3,589
	ctx.r3.s64 = 589;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8B8:
	// li r3,593
	ctx.r3.s64 = 593;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8C0:
	// li r3,594
	ctx.r3.s64 = 594;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8C8:
	// li r3,596
	ctx.r3.s64 = 596;
	// b 0x8249a8d4
	goto loc_8249A8D4;
loc_8249A8D0:
	// li r3,584
	ctx.r3.s64 = 584;
loc_8249A8D4:
	// li r4,255
	ctx.r4.s64 = 255;
	// bl 0x82388170
	ctx.lr = 0x8249A8DC;
	sub_82388170(ctx, base);
	// lis r11,-32217
	ctx.r11.s64 = -2111373312;
	// mr r5,r3
	ctx.r5.u64 = ctx.r3.u64;
	// addi r4,r11,-21860
	ctx.r4.s64 = ctx.r11.s64 + -21860;
	// addi r3,r1,80
	ctx.r3.s64 = ctx.r1.s64 + 80;
	// bl 0x8278fb80
	ctx.lr = 0x8249A8F0;
	sub_8278FB80(ctx, base);
	// addi r5,r30,1
	ctx.r5.s64 = ctx.r30.s64 + 1;
	// addi r4,r1,80
	ctx.r4.s64 = ctx.r1.s64 + 80;
	// mr r3,r31
	ctx.r3.u64 = ctx.r31.u64;
	// bl 0x8278fb80
	ctx.lr = 0x8249A900;
	sub_8278FB80(ctx, base);
loc_8249A900:
	// mr r3,r29
	ctx.r3.u64 = ctx.r29.u64;
	// addi r1,r1,240
	ctx.r1.s64 = ctx.r1.s64 + 240;
	// b 0x82a02e4c
	__restgprlr_29(ctx, base);
	return;
}

static void CopyOf_sub_824C5BD0(PPCContext& __restrict ctx, uint8_t* base) {
	REX_FUNC_PROLOGUE();
	u32 ea{};
	// mflr r12
	ctx.r12.u64 = ctx.lr;
	// bl 0x82a02ddc
	ctx.lr = 0x824C5BD8;
	__savegprlr_21(ctx, base);
	// stwu r1,-176(r1)
	ea = -176 + ctx.r1.u32;
	REX_STACK_STORE_U32(ea, ctx.r1.u32);
	ctx.r1.u32 = ea;
	// lis r11,-32060
	ctx.r11.s64 = -2101084160;
	// lis r9,-32060
	ctx.r9.s64 = -2101084160;
	// addi r28,r11,9536
	ctx.r28.s64 = ctx.r11.s64 + 9536;
	// lis r11,-32061
	ctx.r11.s64 = -2101149696;
	// lis r10,-31997
	ctx.r10.s64 = -2096955392;
	// addi r23,r11,18568
	ctx.r23.s64 = ctx.r11.s64 + 18568;
	// lis r11,-32058
	ctx.r11.s64 = -2100953088;
	// lwz r27,9532(r9)
	ctx.r27.u64 = REX_LOAD_U32(ctx.r9.u32 + 9532);
	// mr r24,r3
	ctx.r24.u64 = ctx.r3.u64;
	// addi r31,r11,-24584
	ctx.r31.s64 = ctx.r11.s64 + -24584;
	// lis r11,-32058
	ctx.r11.s64 = -2100953088;
	// lwz r5,23752(r10)
	ctx.r5.u64 = REX_LOAD_U32(ctx.r10.u32 + 23752);
	// li r22,0
	ctx.r22.s64 = 0;
	// addi r30,r11,-24556
	ctx.r30.s64 = ctx.r11.s64 + -24556;
	// lis r11,4194
	ctx.r11.s64 = 274857984;
	// li r25,0
	ctx.r25.s64 = 0;
	// li r29,0
	ctx.r29.s64 = 0;
	// ori r26,r11,19923
	ctx.r26.u64 = ctx.r11.u64 | 19923;
	// li r21,10
	ctx.r21.s64 = 10;
loc_824C5C28:
	// cmpwi cr6,r29,23
	ctx.cr6.Compare<i32>(ctx.r29.s32, 23, ctx.xer);
	// bge cr6,0x824c5c44
	if (!ctx.cr6.lt) goto loc_824C5C44;
	// add r10,r5,r29
	ctx.r10.u64 = ctx.r5.u64 + ctx.r29.u64;
	// li r11,1
	ctx.r11.s64 = 1;
	// lbz r9,16345(r10)
	ctx.r9.u64 = REX_LOAD_U8(ctx.r10.u32 + 16345);
	// cmplwi cr6,r9,0
	ctx.cr6.Compare<u32>(ctx.r9.u32, 0, ctx.xer);
	// bne cr6,0x824c5c48
	if (!ctx.cr6.eq) goto loc_824C5C48;
loc_824C5C44:
	// li r11,0
	ctx.r11.s64 = 0;
loc_824C5C48:
	// clrlwi r8,r11,24
	ctx.r8.u64 = ctx.r11.u32 & 0xFF;
	// cmplwi cr6,r8,0
	ctx.cr6.Compare<u32>(ctx.r8.u32, 0, ctx.xer);
	// beq cr6,0x824c5cf4
	if (ctx.cr6.eq) goto loc_824C5CF4;
	// lbzx r11,r29,r30
	ctx.r11.u64 = REX_LOAD_U8(ctx.r29.u32 + ctx.r30.u32);
	// cmplwi cr6,r11,24
	ctx.cr6.Compare<u32>(ctx.r11.u32, 24, ctx.xer);
	// lbzx r10,r11,r31
	ctx.r10.u64 = REX_LOAD_U8(ctx.r11.u32 + ctx.r31.u32);
	// add r7,r10,r5
	ctx.r7.u64 = ctx.r10.u64 + ctx.r5.u64;
	// lbz r10,16322(r7)
	ctx.r10.u64 = REX_LOAD_U8(ctx.r7.u32 + 16322);
	// bgt cr6,0x824c5c74
	if (ctx.cr6.gt) goto loc_824C5C74;
	// lbzx r11,r11,r23
	ctx.r11.u64 = REX_LOAD_U8(ctx.r11.u32 + ctx.r23.u32);
	// b 0x824c5c78
	goto loc_824C5C78;
loc_824C5C74:
	// li r11,0
	ctx.r11.s64 = 0;
loc_824C5C78:
	// clrlwi r3,r10,24
	ctx.r3.u64 = ctx.r10.u32 & 0xFF;
	// clrlwi r11,r11,24
	ctx.r11.u64 = ctx.r11.u32 & 0xFF;
	// cmplw cr6,r3,r11
	ctx.cr6.Compare<u32>(ctx.r3.u32, ctx.r11.u32, ctx.xer);
	// bge cr6,0x824c5cf4
	if (!ctx.cr6.lt) goto loc_824C5CF4;
	// clrlwi r11,r25,24
	ctx.r11.u64 = ctx.r25.u32 & 0xFF;
	// cmplwi cr6,r11,23
	ctx.cr6.Compare<u32>(ctx.r11.u32, 23, ctx.xer);
	// bge cr6,0x824c5ce4
	if (!ctx.cr6.lt) goto loc_824C5CE4;
	// lbzx r3,r11,r30
	ctx.r3.u64 = REX_LOAD_U8(ctx.r11.u32 + ctx.r30.u32);
	// mr r10,r3
	ctx.r10.u64 = ctx.r3.u64;
	// lbzx r11,r10,r31
	ctx.r11.u64 = REX_LOAD_U8(ctx.r10.u32 + ctx.r31.u32);
	// add r9,r11,r5
	ctx.r9.u64 = ctx.r11.u64 + ctx.r5.u64;
	// lbz r8,16322(r9)
	ctx.r8.u64 = REX_LOAD_U8(ctx.r9.u32 + 16322);
	// bl 0x82408398
	ctx.lr = 0x824C5CAC;
	sub_82408398(ctx, base);
	// cmpwi cr6,r3,0
	ctx.cr6.Compare<i32>(ctx.r3.s32, 0, ctx.xer);
	// beq cr6,0x824c5cc0
	if (ctx.cr6.eq) goto loc_824C5CC0;
	// clrlwi r11,r8,24
	ctx.r11.u64 = ctx.r8.u32 & 0xFF;
	// addi r8,r11,255
	ctx.r8.s64 = ctx.r11.s64 + 255;
	// clrlwi r8,r8,24
	ctx.r8.u64 = ctx.r8.u32 & 0xFF;
loc_824C5CC0:
	// clrlwi r11,r8,24
	ctx.r11.u64 = ctx.r8.u32 & 0xFF;
	// addi r7,r11,-2
	ctx.r7.s64 = ctx.r11.s64 + -2;
	// rlwinm r6,r7,2,0,29
	ctx.r6.u64 = __builtin_rotateleft64(ctx.r7.u32 | (ctx.r7.u64 << 32), 2) & 0xFFFFFFFC;
	ctx.r6.u64 = static_cast<u32>(doa4::unlocks::ThresholdRead(ctx.r11.u32, 2)) << 2;  // threshold_clamp
	// lwzx r3,r6,r28
	ctx.r3.u64 = REX_LOAD_U32(ctx.r6.u32 + ctx.r28.u32);
	// mullw r11,r3,r27
	ctx.r11.s64 = static_cast<i64>(ctx.r3.s32) * static_cast<i64>(ctx.r27.s32);
	// mulhwu r10,r11,r26
	ctx.r10.u64 = (static_cast<u64>(ctx.r11.u32) * static_cast<u64>(ctx.r26.u32)) >> 32;
	// rlwinm r11,r10,26,6,31
	ctx.r11.u64 = __builtin_rotateleft64(ctx.r10.u32 | (ctx.r10.u64 << 32), 26) & 0x3FFFFFF;
	// cmplw cr6,r4,r11
	ctx.cr6.Compare<u32>(ctx.r4.u32, ctx.r11.u32, ctx.xer);
	// blt cr6,0x824c5cf4
	if (ctx.cr6.lt) goto loc_824C5CF4;
loc_824C5CE4:
	// stb r21,0(r24)
	REX_STORE_U8(ctx.r24.u32 + 0, ctx.r21.u8);
	// addi r22,r22,1
	ctx.r22.s64 = ctx.r22.s64 + 1;
	// sth r25,2(r24)
	REX_STORE_U16(ctx.r24.u32 + 2, ctx.r25.u16);
	// addi r24,r24,4
	ctx.r24.s64 = ctx.r24.s64 + 4;
loc_824C5CF4:
	// addi r9,r29,1
	ctx.r9.s64 = ctx.r29.s64 + 1;
	// clrlwi r25,r9,16
	ctx.r25.u64 = ctx.r9.u32 & 0xFFFF;
	// mr r29,r25
	ctx.r29.u64 = ctx.r25.u64;
	// cmplwi cr6,r29,23
	ctx.cr6.Compare<u32>(ctx.r29.u32, 23, ctx.xer);
	// blt cr6,0x824c5c28
	if (ctx.cr6.lt) goto loc_824C5C28;
	// mr r3,r22
	ctx.r3.u64 = ctx.r22.u64;
	// addi r1,r1,176
	ctx.r1.s64 = ctx.r1.s64 + 176;
	// b 0x82a02e2c
	__restgprlr_21(ctx, base);
	return;
}

REX_HOOK_RAW(sub_8249A710) { CopyOf_sub_8249A710(ctx, base); }

REX_HOOK_RAW(sub_824C5BD0) { const uint32_t out_addr = ctx.r3.u32; CopyOf_sub_824C5BD0(ctx, base);
  if (out_addr != 0u && ctx.r3.u32 != 0u) {
    const doa4::GuestBytes guest{
        [base](uint32_t address) { return base[address]; },
        [base](uint32_t address, uint8_t value) {
          DOA4_RB_ANNOUNCE(base + address, 1u);
          base[address] = value;
        }};
    const uint32_t save_profile = guest.ReadBe32(doa4::unlocks::kProfilePointer);
    if (save_profile != 0u) {
      const uint32_t filtered =
          doa4::unlocks::FilterCompletedCostumeRewards(guest, save_profile, out_addr, ctx.r3.u32);
      ctx.r3.u64 = filtered;
    }
  }
}
