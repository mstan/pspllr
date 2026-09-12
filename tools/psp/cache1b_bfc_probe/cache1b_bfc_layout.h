#pragma once
/*
 * Single source of truth for the CACHE1B BFC probe record layout.
 *
 * This header is consumed by three independent readers and they must never be
 * allowed to disagree:
 *   - main.c  declares the C structures and asserts every offset below with
 *             _Static_assert(offsetof(...) == ...).
 *   - cache1b_bfc_sequences.S  is preprocessed by psp-gcc and uses ONLY these
 *             macros; it contains no hand-typed numeric record offsets.
 *   - the Python inspector / normalizer / tests parse this file textually and
 *             derive their struct offsets from it.
 *
 * Every value here is a plain integer literal with no type suffix so that the
 * assembler and the Python parser can both consume it.
 */

/* ---------------------------------------------------------------- geometry */

/* Allegrex L1 D-cache: 16 KiB, 64-byte lines, 128 sets, two ways. */
#define C1B_LINE_BYTES              64
#define C1B_LINE_WORDS              16
#define C1B_SET_COUNT               128
#define C1B_WAY_DELTA               0x2000
#define C1B_SET_INDEX_MASK          0x1FC0
/* Target 0xBFC00A00 -> set (0x0A00 >> 6) & 0x7F == 0x28. */
#define C1B_SET_INDEX_BITS          0x0A00
#define C1B_SET_INDEX               0x28
/* Tag bits 0..18 hold address bits 31..13 (segment bits included).  Tag bits
 * 19..20 are the line-state field; any nonzero value is treated as resident. */
#define C1B_TAG_ADDRESS_SHIFT       13
#define C1B_TAG_STATE_SHIFT         19
#define C1B_TAG_STATE_MASK          3

/* Owned Main RAM window.  P is 32 KiB aligned, A = P + 0x0A00, B = P + 0x2A00
 * so A and B share set 0x28 with the target line and occupy both ways. */
#define C1B_BUFFER_BYTES            65536
#define C1B_P_ALIGN                 0x8000
#define C1B_A_OFFSET                0x0A00
#define C1B_B_OFFSET                0x2A00
#define C1B_UNCACHED_BIT            0x20000000
#define C1B_LINE_ADDRESS_MASK       0xFFFFFFC0

/* Accepted Main RAM physical window for a pre-existing resident line. */
#define C1B_MAIN_RAM_PHYS_LOW       0x08000000
#define C1B_MAIN_RAM_PHYS_HIGH      0x0A000000
#define C1B_PHYS_MASK               0x1FFFFFFF
#define C1B_SEGMENT_SHIFT           29
#define C1B_SEGMENT_USEG            0
#define C1B_SEGMENT_K0              4

/* ------------------------------------------------------------ the target */

#define C1B_TARGET_LINE             0xBFC00A00
#define C1B_TARGET_A0               0xBFC00A40
#define C1B_TARGET_A0_HI            0xBFC0
#define C1B_TARGET_A0_LO            0x0A40
/* cache 0x1B,-64($a0) -- the exact reached SysMem word. */
#define C1B_TARGET_WORD             0xBC9BFFC0
#define C1B_EXPECTED_CONFIG         0x00000480
#define C1B_EXPECTED_ENTRY_LATCH    1

/* ------------------------------------------------------------ row layout */

#define C1B_ROW_COUNT               2

/* Inputs written by the C module before the leaf runs. */
#define C1B_ROW_A_CACHED                0x000
#define C1B_ROW_B_CACHED                0x004
#define C1B_ROW_A_UNCACHED              0x008
#define C1B_ROW_B_UNCACHED              0x00C
#define C1B_ROW_ROW_INDEX               0x010
#define C1B_ROW_SET_INDEX_BITS          0x014
#define C1B_ROW_TARGET_LINE             0x018
#define C1B_ROW_TARGET_A0               0x01C

/* Step 1: latch and CP0 entry state. */
#define C1B_ROW_ENTRY_LATCH             0x020
#define C1B_ROW_DISABLED_LATCH          0x024
#define C1B_ROW_RESTORED_LATCH          0x028
#define C1B_ROW_SAVED_TAGLO             0x02C
#define C1B_ROW_SAVED_TAGHI             0x030
#define C1B_ROW_RESTORED_TAGLO          0x034
#define C1B_ROW_RESTORED_TAGHI          0x038
#define C1B_ROW_CONFIG                  0x03C
#define C1B_ROW_STATUS_ENTRY            0x040
#define C1B_ROW_CAUSE_ENTRY             0x044

/* Step 2: initial tag scan. */
#define C1B_ROW_INITIAL_TAG_WAY0        0x048
#define C1B_ROW_INITIAL_TAG_WAY1        0x04C
#define C1B_ROW_INITIAL_LINE_WAY0       0x050
#define C1B_ROW_INITIAL_LINE_WAY1       0x054
#define C1B_ROW_INITIAL_STATE_WAY0      0x058
#define C1B_ROW_INITIAL_STATE_WAY1      0x05C

/* Step 4: pre-target tag read. */
#define C1B_ROW_PRE_TAG_WAY0            0x060
#define C1B_ROW_PRE_TAG_WAY1            0x064
#define C1B_ROW_PRE_LINE_WAY0           0x068
#define C1B_ROW_PRE_LINE_WAY1           0x06C
#define C1B_ROW_PRE_STATE_WAY0          0x070
#define C1B_ROW_PRE_STATE_WAY1          0x074
#define C1B_ROW_PRE_ORDER               0x078

/* Step 6: context observed either side of the measured word. */
#define C1B_ROW_PRE_TARGET_STATUS       0x07C
#define C1B_ROW_PRE_TARGET_CAUSE        0x080
#define C1B_ROW_PRE_TARGET_LATCH        0x084
#define C1B_ROW_POST_TARGET_STATUS      0x088
#define C1B_ROW_POST_TARGET_CAUSE       0x08C
#define C1B_ROW_POST_TARGET_LATCH       0x090
#define C1B_ROW_POST_TARGET_CP0_TAGLO   0x094
#define C1B_ROW_POST_TARGET_CP0_TAGHI   0x098

/* Step 7: post-target tag read. */
#define C1B_ROW_POST_TAG_WAY0           0x09C
#define C1B_ROW_POST_TAG_WAY1           0x0A0
#define C1B_ROW_POST_LINE_WAY0          0x0A4
#define C1B_ROW_POST_LINE_WAY1          0x0A8
#define C1B_ROW_POST_STATE_WAY0         0x0AC
#define C1B_ROW_POST_STATE_WAY1         0x0B0
#define C1B_ROW_POST_SAME_AS_PRE        0x0B4

/* Step 8: final tag read after owned cleanup. */
#define C1B_ROW_FINAL_TAG_WAY0          0x0B8
#define C1B_ROW_FINAL_TAG_WAY1          0x0BC
#define C1B_ROW_FINAL_LINE_WAY0         0x0C0
#define C1B_ROW_FINAL_LINE_WAY1         0x0C4
#define C1B_ROW_FINAL_STATE_WAY0        0x0C8
#define C1B_ROW_FINAL_STATE_WAY1        0x0CC

#define C1B_ROW_STAGE_FLAGS             0x0D0
#define C1B_ROW_OBSERVATION_FLAGS       0x0D4
#define C1B_ROW_FATAL_STAGE             0x0D8
#define C1B_ROW_A0_AFTER_TARGET         0x0DC

/* Written by the C module after the leaf returns. */
#define C1B_ROW_HOST_RESTORE_OK         0x0E0
#define C1B_ROW_HOST_LEAF_CALLED        0x0E4
#define C1B_ROW_HOST_RESERVED0          0x0E8
#define C1B_ROW_HOST_RESERVED1          0x0EC

/* 16-word line payloads. */
#define C1B_ROW_SEED_A                  0x0F0
#define C1B_ROW_SEED_B                  0x130
#define C1B_ROW_DIRTY_A                 0x170
#define C1B_ROW_DIRTY_B                 0x1B0
#define C1B_ROW_BEFORE_A                0x1F0
#define C1B_ROW_BEFORE_B                0x230
#define C1B_ROW_AFTER_A                 0x270
#define C1B_ROW_AFTER_B                 0x2B0
#define C1B_ROW_CACHED_FINAL_A          0x2F0
#define C1B_ROW_CACHED_FINAL_B          0x330
#define C1B_ROW_CLEANUP_A               0x370
#define C1B_ROW_CLEANUP_B               0x3B0
#define C1B_ROW_SIZE                    0x3F0

/* --------------------------------------------------------- record layout */

#define C1B_REC_MAGIC                   0x000
#define C1B_REC_MAGIC_BYTES             8
#define C1B_REC_SCHEMA_VERSION          0x008
#define C1B_REC_PAYLOAD_VERSION         0x00C
#define C1B_REC_SOURCE_BUNDLE_SHA256    0x010
#define C1B_REC_SEQUENCE_WORDS_SHA256   0x050
#define C1B_REC_TRACE_PROFILE_SHA256    0x090
#define C1B_REC_DIGEST_BYTES            64
#define C1B_REC_MODULE_UID              0x0D0
#define C1B_REC_RECORD_ADDRESS          0x0D4
#define C1B_REC_BUFFER_BASE             0x0D8
#define C1B_REC_BUFFER_SIZE             0x0DC
#define C1B_REC_BUFFER_P                0x0E0
#define C1B_REC_BUFFER_END              0x0E4
#define C1B_REC_A_CACHED                0x0E8
#define C1B_REC_B_CACHED                0x0EC
#define C1B_REC_A_UNCACHED              0x0F0
#define C1B_REC_B_UNCACHED              0x0F4
#define C1B_REC_TARGET_LINE             0x0F8
#define C1B_REC_TARGET_A0               0x0FC
#define C1B_REC_TARGET_WORD             0x100
#define C1B_REC_SET_INDEX_BITS          0x104
#define C1B_REC_WAY_DELTA               0x108
#define C1B_REC_LINE_BYTES              0x10C
#define C1B_REC_EXPECTED_CONFIG         0x110
#define C1B_REC_LEAF_START              0x114
#define C1B_REC_LEAF_END                0x118
#define C1B_REC_ROW_COUNT               0x11C
#define C1B_REC_ROW_SIZE                0x120
#define C1B_REC_COMPLETED_ROWS          0x124
#define C1B_REC_FATAL_STAGE             0x128
#define C1B_REC_FATAL_ROW               0x12C
#define C1B_REC_RESTORE_FAILED          0x130
#define C1B_REC_HOST_IO_SKIPPED         0x134
#define C1B_REC_OUTPUT_OPEN_ATTEMPTED   0x138
#define C1B_REC_OUTPUT_OPEN_RESULT      0x13C
#define C1B_REC_UNLOAD_PERMITTED        0x140
#define C1B_REC_RESERVED                0x144
#define C1B_REC_RESERVED_WORDS          20
#define C1B_REC_ROWS                    0x194
#define C1B_REC_STRUCTURAL_CHECKSUM     0x974
#define C1B_REC_RECORD_SIZE             0x978
#define C1B_REC_END_MAGIC               0x97C
#define C1B_REC_SIZE                    0x980

#define C1B_RECORD_END_MAGIC            0x33423143
#define C1B_SCHEMA_VERSION              3

/* ---------------------------------------------------------- status codes */

/* Leaf-side fatal stages (recorded in C1B_ROW_FATAL_STAGE). */
#define C1B_FATAL_NONE                  0
#define C1B_FATAL_ENTRY_LATCH           1
#define C1B_FATAL_DISABLED_LATCH        2
#define C1B_FATAL_CONFIG                3
#define C1B_FATAL_FOREIGN_RESIDENT      4
#define C1B_FATAL_PRE_TARGET_TAGS       5

/* Host-side fatal stages (recorded in C1B_REC_FATAL_STAGE). */
#define C1B_HOST_FATAL_MODULE_UID       0x10
#define C1B_HOST_FATAL_RECORD_SEGMENT   0x11
#define C1B_HOST_FATAL_BUFFER_SEGMENT   0x12
#define C1B_HOST_FATAL_BUFFER_ALIGNMENT 0x13
#define C1B_HOST_FATAL_BUFFER_BOUNDS    0x14
#define C1B_HOST_FATAL_SET_MISMATCH     0x15
#define C1B_HOST_FATAL_RESTORE          0x16
#define C1B_HOST_FATAL_RECORD_ALIGNMENT 0x17

/* Leaf progress bits (recorded in C1B_ROW_STAGE_FLAGS). */
#define C1B_STAGE_ENTRY_SAMPLED         0x00000001
#define C1B_STAGE_LATCH_SUSPENDED       0x00000002
#define C1B_STAGE_PRECONDITIONS_OK      0x00000004
#define C1B_STAGE_INITIAL_TAGS          0x00000008
#define C1B_STAGE_INITIAL_TAGS_OK       0x00000010
#define C1B_STAGE_SEEDED                0x00000020
#define C1B_STAGE_DIRTIED               0x00000040
#define C1B_STAGE_PRE_TAGS              0x00000080
#define C1B_STAGE_PRE_TAGS_OK           0x00000100
#define C1B_STAGE_BEFORE_SNAPSHOT       0x00000200
#define C1B_STAGE_TAGS_ZEROED           0x00000400
#define C1B_STAGE_TARGET_EXECUTED       0x00000800
#define C1B_STAGE_POST_TAGS             0x00001000
#define C1B_STAGE_AFTER_SNAPSHOT        0x00002000
#define C1B_STAGE_CACHED_FINAL          0x00004000
#define C1B_STAGE_CLEANUP               0x00008000
#define C1B_STAGE_CLEANUP_SNAPSHOT      0x00010000
#define C1B_STAGE_FINAL_TAGS            0x00020000
#define C1B_STAGE_RESTORED              0x00040000
#define C1B_STAGE_ALL                   0x0007FFFF

/* Informational observations (recorded in C1B_ROW_OBSERVATION_FLAGS). */
#define C1B_OBS_INITIAL_WAY0_RESIDENT   0x00000001
#define C1B_OBS_INITIAL_WAY1_RESIDENT   0x00000002
#define C1B_OBS_PRE_ORDER_SWAPPED       0x00000004
#define C1B_OBS_CACHED_FINAL_SKIPPED    0x00000008

/* Pre-target way order recorded in C1B_ROW_PRE_ORDER. */
#define C1B_PRE_ORDER_NONE              0
#define C1B_PRE_ORDER_A_THEN_B          1
#define C1B_PRE_ORDER_B_THEN_A          2

/* Pattern kinds handed to c1b_pattern(). */
#define C1B_PATTERN_SEED_A              0
#define C1B_PATTERN_SEED_B              1
#define C1B_PATTERN_DIRTY_A             2
#define C1B_PATTERN_DIRTY_B             3
#define C1B_PATTERN_BASE                0xC1B00000
#define C1B_PATTERN_XOR                 0xA5A50000

/* How many instructions after the measured word the leaf is allowed to take
 * before $a0 stops holding a BFC value. */
#define C1B_A0_CLEAR_WINDOW             3
