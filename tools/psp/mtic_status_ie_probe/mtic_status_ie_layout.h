#pragma once
/*
 * Single source of truth for the MTIC / Status.IE coupling probe record layout.
 *
 * Three independent readers consume this header and must never disagree:
 *   - main.c  declares the C structures and asserts every offset below with
 *             _Static_assert(offsetof(...) == ...).
 *   - mtic_status_ie_sequences.S  is preprocessed by psp-gcc and uses ONLY
 *             these macros; it contains no hand-typed numeric record offsets.
 *   - the Python inspector / normalizer / tests parse this file textually and
 *             derive their struct offsets, row plan and word counts from it.
 *
 * Every value here is a plain integer literal with no type suffix and no
 * expression, so that the assembler and the Python parser can both consume it.
 */

/* --------------------------------------------------------------- geometry */

#define MSI_LINE_BYTES              64
#define MSI_UNCACHED_BIT            0x20000000

/* ------------------------------------------------------- expected context */

/* The interrupt latch is expected enabled at a PSPLink prompt (HW-IRQ-002 and
 * every KIRK/CACHE probe entry sample).  A row whose entry latch differs
 * performs no write at all. */
#define MSI_EXPECTED_ENTRY_LATCH    1
/* CP0 Status EXL | ERL.  A row that finds either set performs no write. */
#define MSI_STATUS_EXL_ERL_MASK     0x00000006
#define MSI_STATUS_IE_BIT           0x00000001
/* CP0 Cause IP7..IP0.  The mtc0-set row refuses to raise Status.IE by mtc0
 * while any interrupt is already pending (cp0_status_im2_transition_probe
 * precedent). */
#define MSI_CAUSE_IP_MASK           0x0000FF00
/* Settled samples are taken after this many NOPs following the immediate
 * sample.  HW-IRQ-002 measured MFIC after MTIC at 0..20 NOPs; 8 is inside
 * that range and is the spacing the KIRK/CACHE leaves use between reads. */
#define MSI_SETTLE_NOPS             8

/* --------------------------------------------------------- sample blocks */

/* One lossless sample: two CP0 Status reads, two MFIC reads, CP0 Cause and
 * CP0 Count.  status_a / mfic_a are the FIRST pair read after the operation
 * and status_b / mfic_b the second pair, read in the opposite order:
 *   sample_order 0 (status_first): Status -> status_a, MFIC -> mfic_a,
 *                                  MFIC -> mfic_b, Status -> status_b
 *   sample_order 1 (mfic_first):   MFIC -> mfic_a, Status -> status_a,
 *                                  Status -> status_b, MFIC -> mfic_b
 * In an IMMEDIATE sample the very first read is the instruction after the
 * operation word, with no intervening instruction of any kind. */
#define MSI_SAMPLE_STATUS_A         0x00
#define MSI_SAMPLE_MFIC_A           0x04
#define MSI_SAMPLE_STATUS_B         0x08
#define MSI_SAMPLE_MFIC_B           0x0C
#define MSI_SAMPLE_CAUSE            0x10
#define MSI_SAMPLE_COUNT            0x14
#define MSI_SAMPLE_RESERVED0        0x18
#define MSI_SAMPLE_RESERVED1        0x1C
#define MSI_SAMPLE_SIZE             0x20
#define MSI_SAMPLE_WORDS            8

#define MSI_SLOT_ENTRY              0
#define MSI_SLOT_OP1_IMMEDIATE      1
#define MSI_SLOT_OP1_SETTLED        2
#define MSI_SLOT_OP2_IMMEDIATE      3
#define MSI_SLOT_OP2_SETTLED        4
#define MSI_SLOT_OP3_IMMEDIATE      5
#define MSI_SLOT_OP3_SETTLED        6
#define MSI_SLOT_OP4_IMMEDIATE      7
#define MSI_SLOT_OP4_SETTLED        8
#define MSI_SAMPLE_SLOTS            9
#define MSI_SAMPLE_WORDS_TOTAL      72

#define MSI_SLOT_BIT_ENTRY          0x001
#define MSI_SLOT_BIT_OP1_IMMEDIATE  0x002
#define MSI_SLOT_BIT_OP1_SETTLED    0x004
#define MSI_SLOT_BIT_OP2_IMMEDIATE  0x008
#define MSI_SLOT_BIT_OP2_SETTLED    0x010
#define MSI_SLOT_BIT_OP3_IMMEDIATE  0x020
#define MSI_SLOT_BIT_OP3_SETTLED    0x040
#define MSI_SLOT_BIT_OP4_IMMEDIATE  0x080
#define MSI_SLOT_BIT_OP4_SETTLED    0x100
/* Slots every complete two-operation row must take. */
#define MSI_SLOT_BITS_TWO_OPS       0x01F
/* Slots every complete four-operation row must take. */
#define MSI_SLOT_BITS_FOUR_OPS      0x1FF

/* ------------------------------------------------------------- row kinds */

/* Operation classes.
 *   0 MTIC_SUSPEND_RESTORE   op1 = mtic $zero,$0        op2 = mtic entry_latch,$0
 *   1 MTC0_CLEAR_IE          op1 = mtc0 (entry_status with bit 0 clear),Status
 *                            op2 = mtc0 entry_status,Status       (no MTIC at all)
 *   2 MTIC_ZERO_MTC0_SET_IE  op1 = mtic $zero,$0
 *                            op2 = mtc0 (latch0_status with bit 0 set),Status
 *                            op3 = mtc0 latch0_status,Status
 *                            op4 = mtic entry_latch,$0
 * where latch0_status is CP0 Status read under the suspended latch. */
#define MSI_OP_CLASS_MTIC_SUSPEND_RESTORE   0
#define MSI_OP_CLASS_MTC0_CLEAR_IE          1
#define MSI_OP_CLASS_MTIC_ZERO_MTC0_SET_IE  2
#define MSI_OP_CLASS_COUNT                  3

#define MSI_ORDER_STATUS_FIRST      0
#define MSI_ORDER_MFIC_FIRST        1
#define MSI_ORDER_COUNT             2

/* row_kind = op_class * 2 + sample_order */
#define MSI_ROW_KIND_MTIC_STATUS_FIRST          0
#define MSI_ROW_KIND_MTIC_MFIC_FIRST            1
#define MSI_ROW_KIND_MTC0_CLEAR_STATUS_FIRST    2
#define MSI_ROW_KIND_MTC0_CLEAR_MFIC_FIRST      3
#define MSI_ROW_KIND_MTC0_SET_STATUS_FIRST      4
#define MSI_ROW_KIND_MTC0_SET_MFIC_FIRST        5
#define MSI_ROW_KIND_COUNT                      6
#define MSI_REPEAT_COUNT                        2
#define MSI_ROW_COUNT                           12

/* ------------------------------------------------------------ row layout */

/* Inputs written by the C module before the leaf runs. */
#define MSI_ROW_ROW_INDEX               0x000
#define MSI_ROW_ROW_KIND                0x004
#define MSI_ROW_REPETITION              0x008
#define MSI_ROW_OP_CLASS                0x00C
#define MSI_ROW_SAMPLE_ORDER            0x010
#define MSI_ROW_EXPECTED_ENTRY_LATCH    0x014
#define MSI_ROW_SETTLE_NOPS             0x018
#define MSI_ROW_INPUT_RESERVED          0x01C

/* Published by the leaf. */
#define MSI_ROW_ENTRY_LATCH             0x020
#define MSI_ROW_ENTRY_STATUS            0x024
#define MSI_ROW_ENTRY_CAUSE             0x028
#define MSI_ROW_ENTRY_CONFIG            0x02C
#define MSI_ROW_LATCH0_STATUS           0x030
#define MSI_ROW_OP1_WRITTEN             0x034
#define MSI_ROW_OP2_WRITTEN             0x038
#define MSI_ROW_OP3_WRITTEN             0x03C
#define MSI_ROW_OP4_WRITTEN             0x040
#define MSI_ROW_RESTORED_LATCH          0x044
#define MSI_ROW_RESTORED_STATUS         0x048
#define MSI_ROW_RESTORED_CAUSE          0x04C
#define MSI_ROW_STAGE_FLAGS             0x050
#define MSI_ROW_OBSERVATION_FLAGS       0x054
#define MSI_ROW_FATAL_STAGE             0x058
#define MSI_ROW_SAMPLE_VALID_MASK       0x05C

/* Written by the C module after the leaf returns. */
#define MSI_ROW_HOST_LEAF_CALLED        0x060
#define MSI_ROW_HOST_RESTORE_OK         0x064
#define MSI_ROW_HOST_RESERVED0          0x068
#define MSI_ROW_HOST_RESERVED1          0x06C

/* Arrays. */
#define MSI_ROW_SAMPLES                 0x070
#define MSI_ROW_SIZE                    0x190

/* --------------------------------------------------------- record layout */

#define MSI_REC_MAGIC                   0x000
#define MSI_REC_MAGIC_BYTES             8
#define MSI_REC_SCHEMA_VERSION          0x008
#define MSI_REC_PAYLOAD_VERSION         0x00C
#define MSI_REC_SOURCE_BUNDLE_SHA256    0x010
#define MSI_REC_SEQUENCE_WORDS_SHA256   0x050
#define MSI_REC_TRACE_PROFILE_SHA256    0x090
#define MSI_REC_DIGEST_BYTES            64
#define MSI_REC_MODULE_UID              0x0D0
#define MSI_REC_RECORD_ADDRESS          0x0D4
#define MSI_REC_LEAF_START              0x0D8
#define MSI_REC_LEAF_END                0x0DC
#define MSI_REC_ROW_COUNT               0x0E0
#define MSI_REC_ROW_SIZE                0x0E4
#define MSI_REC_REPEAT_COUNT            0x0E8
#define MSI_REC_COMPLETED_ROWS          0x0EC
#define MSI_REC_FATAL_STAGE             0x0F0
#define MSI_REC_FATAL_ROW               0x0F4
#define MSI_REC_RESTORE_FAILED          0x0F8
#define MSI_REC_HOST_IO_SKIPPED         0x0FC
#define MSI_REC_OUTPUT_OPEN_ATTEMPTED   0x100
#define MSI_REC_OUTPUT_OPEN_RESULT      0x104
#define MSI_REC_UNLOAD_PERMITTED        0x108
#define MSI_REC_EXPECTED_ENTRY_LATCH    0x10C
#define MSI_REC_SETTLE_NOPS             0x110
#define MSI_REC_RESERVED                0x114
#define MSI_REC_RESERVED_WORDS          24
#define MSI_REC_ROWS                    0x174
#define MSI_REC_STRUCTURAL_CHECKSUM     0x1434
#define MSI_REC_RECORD_SIZE             0x1438
#define MSI_REC_END_MAGIC               0x143C
#define MSI_REC_SIZE                    0x1440

#define MSI_RECORD_END_MAGIC            0x3149534D
#define MSI_SCHEMA_VERSION              1

/* ---------------------------------------------------------- status codes */

/* Leaf-side fatal stages (recorded in MSI_ROW_FATAL_STAGE).  Stages 1, 2 and
 * 4 occur BEFORE any CP0 or MTIC write; stage 3 occurs under a suspended
 * latch before either mtc0 of the set/clear pair and is followed by the
 * latch restore. */
#define MSI_FATAL_NONE                  0
#define MSI_FATAL_ENTRY_LATCH           1
#define MSI_FATAL_ENTRY_EXL_ERL         2
#define MSI_FATAL_PENDING_IP_AT_SET     3
#define MSI_FATAL_ROW_KIND              4

/* Host-side fatal stages (recorded in MSI_REC_FATAL_STAGE). */
#define MSI_HOST_FATAL_MODULE_UID       0x10
#define MSI_HOST_FATAL_RECORD_SEGMENT   0x11
#define MSI_HOST_FATAL_RECORD_ALIGNMENT 0x13
#define MSI_HOST_FATAL_RESTORE          0x15

/* Leaf progress bits (recorded in MSI_ROW_STAGE_FLAGS). */
#define MSI_STAGE_ENTRY_SAMPLED         0x00000001
#define MSI_STAGE_PRECONDITIONS_OK      0x00000002
#define MSI_STAGE_OP1_DONE              0x00000004
#define MSI_STAGE_OP1_SAMPLED           0x00000008
#define MSI_STAGE_OP2_DONE              0x00000010
#define MSI_STAGE_OP2_SAMPLED           0x00000020
#define MSI_STAGE_OP3_DONE              0x00000040
#define MSI_STAGE_OP3_SAMPLED           0x00000080
#define MSI_STAGE_OP4_DONE              0x00000100
#define MSI_STAGE_OP4_SAMPLED           0x00000200
#define MSI_STAGE_RESTORED              0x00000400
#define MSI_STAGE_RESTORED_SAMPLED      0x00000800
/* Stages a complete two-operation row (classes 0 and 1) must reach. */
#define MSI_STAGE_REQUIRED_TWO_OPS      0x00000C3F
/* Stages a complete four-operation row (class 2) must reach. */
#define MSI_STAGE_REQUIRED_FOUR_OPS     0x00000FFF
#define MSI_STAGE_ALL                   0x00000FFF

/* Informational observations (recorded in MSI_ROW_OBSERVATION_FLAGS). */
#define MSI_OBS_ENTRY_IE_SET            0x00000001
#define MSI_OBS_ENTRY_EXL_OR_ERL        0x00000002
#define MSI_OBS_ENTRY_CAUSE_IP_NONZERO  0x00000004
#define MSI_OBS_LATCH0_IE_SET           0x00000008
#define MSI_OBS_PENDING_IP_AT_SET       0x00000010
#define MSI_OBS_CLEAR_WAS_NOOP          0x00000020
