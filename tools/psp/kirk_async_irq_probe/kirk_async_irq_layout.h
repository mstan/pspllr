#pragma once
/*
 * Single source of truth for the KIRK asynchronous-IRQ probe record layout.
 *
 * This header is consumed by three independent readers and they must never be
 * allowed to disagree:
 *   - main.c  declares the C structures and asserts every offset below with
 *             _Static_assert(offsetof(...) == ...).
 *   - kirk_async_irq_sequences.S  is preprocessed by psp-gcc and uses ONLY
 *             these macros; it contains no hand-typed numeric record offsets
 *             and no hand-typed MMIO addresses.
 *   - the Python inspector / normalizer / tests parse this file textually and
 *             derive their struct offsets and address whitelists from it.
 *
 * Every value here is a plain integer literal with no type suffix and no
 * expression, so that the assembler and the Python parser can both consume it.
 */

/* --------------------------------------------------------------- geometry */

#define KAI_LINE_BYTES              64
#define KAI_LINE_WORDS              16
#define KAI_UNCACHED_BIT            0x20000000
#define KAI_PHYS_MASK               0x1FFFFFFF
#define KAI_MAIN_RAM_PHYS_LOW       0x08000000
#define KAI_MAIN_RAM_PHYS_HIGH      0x0A000000

/* ------------------------------------------------------ device addresses */

/* KIRK register block.  Names from refs/uofw/src/kd/memlmd/memlmd_02.c:16-26,
 * which is the complete map; refs/uofw/include/common/hardware.h:61-95 is a
 * partial map that agrees where it overlaps. */
#define KAI_KIRK_BASE               0xBDE00000
#define KAI_KIRK_BASE_HI            0xBDE0
#define KAI_KIRK_OFF_ERROR          0x08
#define KAI_KIRK_OFF_PHASE          0x0C
#define KAI_KIRK_OFF_COMMAND        0x10
#define KAI_KIRK_OFF_RESULT         0x14
#define KAI_KIRK_OFF_STATUS         0x1C
#define KAI_KIRK_OFF_INIT_ASYNC     0x20
#define KAI_KIRK_OFF_END_ASYNC      0x24
#define KAI_KIRK_OFF_END_PROCESSING 0x28
#define KAI_KIRK_OFF_SOURCE         0x2C
#define KAI_KIRK_OFF_DEST           0x30

/* INTC bank 0.  Layout established twice independently: uofw
 * kd/interruptman/start.S:106,120-122 (masked pending at +0x00) and
 * :1278-1290 (raw pending at +0x04), and Jpcsp
 * MMIOHandlerInterruptMan.java:208-218. */
#define KAI_INTC_BASE               0xBC300000
#define KAI_INTC_BASE_HI            0xBC30
#define KAI_INTC_OFF_MASKED_PENDING 0x00
#define KAI_INTC_OFF_RAW_PENDING    0x04

/* memlmd registers its handler on interrupt 0x18 (memlmd_02.c:34, :959). */
#define KAI_KIRK_IRQ                24
#define KAI_KIRK_IRQ_BIT            0x01000000

/* SYSCON bus-clock mask.  KIRK's register block is inert unless its bus clock
 * is running: every exported memlmd wrapper brackets its command with
 * `sub_00001498(128, 1)` / `sub_00001498(128, 0)` (memlmd.c:2345, :2358,
 * :2371, :2384), and sub_00001498 (memlmd.c:1791-1799) is
 * `*(0xBC100050) |= arg0` / `&= ~arg0` under
 * sceKernelCpuSuspendIntr/ResumeIntrWithSync.  memlmd_02.c:29-34 names the
 * register SYSCONF_GET/SET_BUS_CLOCK_MASK and the bit KIRK_BUS_CLOCK (1 << 7),
 * and wraps the pair as BusClock(KIRK_BUS_CLOCK, BUS_ENABLE/BUS_DISABLE)
 * (memlmd_02.c:872-887, called at :908, :913, :924, :946).  BusClock returns
 * the mask it read, which is the save-and-restore idiom this probe follows.
 *
 * Measured: HW-KIRK-ASYNC v2 (record sha256
 * ad451236c980c41b4a17ac2d82e8e8fe0fa1be5541f3a4eecdfbdc07df0a5003) ran all
 * twelve rows to completion with the clock left alone and KIRK did nothing at
 * all - 0xBDE0001C read 0x01 in every sample including `started`, 0xBDE00014
 * read 0x01 (KIRK_NOT_ENABLED, kirk-rom.c:183), the poll exited at iteration
 * 0, the destination kept its poison and bit 24 never asserted.  At a PSPLink
 * idle prompt the KIRK bus clock is off, so KIRK register writes are inert and
 * reads return latched values. */
#define KAI_SYSREG_BASE             0xBC100000
#define KAI_SYSREG_BASE_HI          0xBC10
#define KAI_SYSREG_OFF_BUSCLOCK     0x50
#define KAI_BUSCLOCK_KIRK_BIT       0x80

/* KIRK command 11 (0x0B) - SHA-1 of an input block.  refs/uofw/src/kirk/
 * kirk-rom.c:2287-2311: a 4-byte data-length header at the source address
 * followed by the data at source+4; the 0x14-byte digest is written to the
 * destination address; HW_CPU_PHASE is then set to 1. */
#define KAI_KIRK_COMMAND_SHA1       0x0B
#define KAI_KIRK_PHASE_START        1
#define KAI_KIRK_RESULT_SUCCESS     0
#define KAI_KIRK_STATUS_PHASE1      0x01

/* Status bits that may be set while the device is quiescent.
 *
 * Measured, not assumed: HW-KIRK-ASYNC v1 (record sha256
 * 6a390d3b3cd4d2355e62d4b2845e74dd4f3c901a1975f42d54847ab98b20fd8a, PSP-1000
 * 6.60 ME at a PSPLink idle prompt) read 0xBDE0001C == 0x00000001 and
 * 0xBDE00014 == 0x00000001 with INTC bank-0 bit 24 clear, before any KIRK
 * write by this module.  PHASE1_FINISH therefore survives whatever the
 * firmware last did, so "status == 0" is NOT the idle value - and 0 is also
 * the value the firmware's own poll loop treats as busy
 * (memlmd_02.c:1034 `while ((0x1C & 0x33) == 0)`).  Every precondition and
 * safety test in this probe masks with this constant; every raw value is
 * still recorded unmasked. */
#define KAI_STATUS_IDLE_MASK        0x00000001
#define KAI_SHA1_DIGEST_BYTES       20
#define KAI_SHA1_DIGEST_WORDS       5

/* ------------------------------------------------------------ input data */

/* input_byte[i] = (i * KAI_INPUT_STEP + KAI_INPUT_BIAS) & 0xFF */
#define KAI_INPUT_BYTES             64
#define KAI_INPUT_STEP              7
#define KAI_INPUT_BIAS              0x13
#define KAI_INPUT_HEADER_BYTES      4
#define KAI_INPUT_TOTAL_BYTES       68

/* --------------------------------------------------------- owned buffers */

#define KAI_BUFFER_BYTES            448
#define KAI_BUFFER_ALIGN            64
#define KAI_OFF_SRC_GUARD_PRE       0x000
#define KAI_OFF_SRC_DATA            0x040
#define KAI_SRC_DATA_BYTES          128
#define KAI_OFF_SRC_GUARD_POST      0x0C0
#define KAI_OFF_DST_GUARD_PRE       0x100
#define KAI_OFF_DST_DATA            0x140
#define KAI_DST_DATA_BYTES          64
#define KAI_OFF_DST_GUARD_POST      0x180

/* guard_word(kind, index) = (KAI_GUARD_BASE | (kind << 8) | index) ^ XOR */
#define KAI_GUARD_BASE              0x4B410000
#define KAI_GUARD_XOR               0xA5A50000
#define KAI_GUARD_SRC_PRE           0
#define KAI_GUARD_SRC_POST          1
#define KAI_GUARD_DST_PRE           2
#define KAI_GUARD_DST_POST          3
#define KAI_GUARD_DST_POISON        4
#define KAI_GUARD_SRC_TAIL          5
#define KAI_GUARD_KIND_COUNT        6

/* ------------------------------------------------------- expected context */

#define KAI_EXPECTED_CONFIG         0x00000480
#define KAI_EXPECTED_ENTRY_LATCH    1

/* Poll bounds.  The loop budget is a backstop; the CP0 Count budget is the
 * real bound.  Count advances at roughly half the CPU clock, so 1,000,000
 * ticks is single-digit milliseconds with interrupts suspended. */
#define KAI_POLL_LOOP_BUDGET        100000
#define KAI_POLL_COUNT_BUDGET       1000000

/* --------------------------------------------------------- sample blocks */

#define KAI_SAMPLE_STATUS_1C        0x00
#define KAI_SAMPLE_RESULT_14        0x04
#define KAI_SAMPLE_INTC_RAW         0x08
#define KAI_SAMPLE_INTC_MASKED      0x0C
#define KAI_SAMPLE_CAUSE            0x10
#define KAI_SAMPLE_CP0_STATUS       0x14
#define KAI_SAMPLE_MFIC             0x18
#define KAI_SAMPLE_COUNT            0x1C
#define KAI_SAMPLE_SIZE             0x20
#define KAI_SAMPLE_WORDS            8

#define KAI_SLOT_PRE                0
#define KAI_SLOT_STARTED            1
#define KAI_SLOT_COMPLETE           2
#define KAI_SLOT_ACK_FIXED          3
#define KAI_SLOT_ACK_STATUS         4
#define KAI_SLOT_END_ASYNC          5
#define KAI_SLOT_RECOVERY           6
#define KAI_SLOT_FINAL              7
#define KAI_SLOT_RESTORED           8
#define KAI_SAMPLE_SLOTS            9
#define KAI_SAMPLE_WORDS_TOTAL      72

#define KAI_SLOT_BIT_PRE            0x001
#define KAI_SLOT_BIT_STARTED        0x002
#define KAI_SLOT_BIT_COMPLETE       0x004
#define KAI_SLOT_BIT_ACK_FIXED      0x008
#define KAI_SLOT_BIT_ACK_STATUS     0x010
#define KAI_SLOT_BIT_END_ASYNC      0x020
#define KAI_SLOT_BIT_RECOVERY       0x040
#define KAI_SLOT_BIT_FINAL          0x080
#define KAI_SLOT_BIT_RESTORED       0x100
/* Slots taken on every row regardless of the row's conditional writes. */
#define KAI_SLOT_BITS_REQUIRED      0x187

/* ------------------------------------------------------------- row kinds */

#define KAI_ROW_KIND_FIRMWARE       0
#define KAI_ROW_KIND_ARM_ZERO       1
#define KAI_ROW_KIND_ARM_ONE        2
#define KAI_ROW_KIND_PARTIAL_ACK    3
#define KAI_ROW_KIND_SUPERSET_ACK   4
#define KAI_ROW_KIND_POLLED         5
#define KAI_ROW_KIND_COUNT          6
#define KAI_REPEAT_COUNT            2
#define KAI_ROW_COUNT               12

/* Arm patterns and ack masks used by the six row kinds. */
#define KAI_ARM_FIRMWARE            0x33
#define KAI_ARM_ZERO                0x00
#define KAI_ARM_ONE                 0x01
#define KAI_ACK_NON_MATCHING        0x10
#define KAI_ACK_SUPERSET            0x33

/* ------------------------------------------------------------ row layout */

/* Inputs written by the C module before the leaf runs. */
#define KAI_ROW_ROW_INDEX               0x000
#define KAI_ROW_ROW_KIND                0x004
#define KAI_ROW_REPETITION              0x008
#define KAI_ROW_COMMAND                 0x00C
#define KAI_ROW_SOURCE_PHYS             0x010
#define KAI_ROW_DEST_PHYS               0x014
#define KAI_ROW_ARM_ENABLE              0x018
#define KAI_ROW_ARM_VALUE               0x01C
#define KAI_ROW_END_ASYNC_ENABLE        0x020
#define KAI_ROW_END_ASYNC_VALUE         0x024
#define KAI_ROW_ACK_FIXED_ENABLE        0x028
#define KAI_ROW_ACK_FIXED_VALUE         0x02C
#define KAI_ROW_ACK_STATUS_ENABLE       0x030
#define KAI_ROW_POLL_LOOP_BUDGET        0x034
#define KAI_ROW_POLL_COUNT_BUDGET       0x038
#define KAI_ROW_EXPECTED_CONFIG         0x03C

/* Published by the leaf. */
#define KAI_ROW_ENTRY_LATCH             0x040
#define KAI_ROW_DISABLED_LATCH          0x044
#define KAI_ROW_RESTORED_LATCH          0x048
#define KAI_ROW_CONFIG                  0x04C
#define KAI_ROW_BUSCLOCK_BEFORE         0x050
#define KAI_ROW_BUSCLOCK_ENABLED_READ   0x054
#define KAI_ROW_BUSCLOCK_RESTORED_READ  0x058
#define KAI_ROW_PRECHECK_STATUS_1C      0x05C
#define KAI_ROW_PRECHECK_INTC_RAW       0x060
#define KAI_ROW_PRECHECK_INTC_MASKED    0x064
#define KAI_ROW_COUNT_BEFORE_START      0x068
#define KAI_ROW_COUNT_AFTER_START       0x06C
#define KAI_ROW_COUNT_AT_POLL_EXIT      0x070
#define KAI_ROW_COUNT_DELTA             0x074
#define KAI_ROW_POLL_ITERATIONS         0x078
#define KAI_ROW_POLL_EXIT_REASON        0x07C
#define KAI_ROW_STATUS_AT_POLL_EXIT     0x080
#define KAI_ROW_RESULT_AT_POLL_EXIT     0x084
#define KAI_ROW_ACK_FIXED_WRITTEN       0x088
#define KAI_ROW_ACK_STATUS_WRITTEN      0x08C
#define KAI_ROW_ACK_STATUS_VALUE        0x090
#define KAI_ROW_END_ASYNC_WRITTEN       0x094
#define KAI_ROW_RECOVERY_ACK_USED       0x098
#define KAI_ROW_RECOVERY_ACK_VALUE      0x09C
#define KAI_ROW_FINAL_STATUS_1C         0x0A0
#define KAI_ROW_FINAL_INTC_RAW          0x0A4
#define KAI_ROW_FINAL_INTC_MASKED       0x0A8
#define KAI_ROW_STAGE_FLAGS             0x0AC
#define KAI_ROW_OBSERVATION_FLAGS       0x0B0
#define KAI_ROW_FATAL_STAGE             0x0B4
#define KAI_ROW_SAMPLE_VALID_MASK       0x0B8

/* Written by the C module after the leaf returns. */
#define KAI_ROW_HOST_LEAF_CALLED        0x0BC
#define KAI_ROW_HOST_RESTORE_OK         0x0C0
#define KAI_ROW_HOST_GUARD_OK           0x0C4
#define KAI_ROW_HOST_DIGEST_OK          0x0C8
#define KAI_ROW_HOST_RESERVED0          0x0CC
#define KAI_ROW_HOST_RESERVED1          0x0D0

/* Arrays. */
#define KAI_ROW_SAMPLES                 0x0D4
#define KAI_ROW_DEST_LINE               0x1F4
#define KAI_ROW_GUARD_SRC_PRE           0x234
#define KAI_ROW_GUARD_SRC_POST          0x274
#define KAI_ROW_GUARD_DST_PRE           0x2B4
#define KAI_ROW_GUARD_DST_POST          0x2F4
#define KAI_ROW_SIZE                    0x334

/* --------------------------------------------------------- record layout */

#define KAI_REC_MAGIC                   0x000
#define KAI_REC_MAGIC_BYTES             8
#define KAI_REC_SCHEMA_VERSION          0x008
#define KAI_REC_PAYLOAD_VERSION         0x00C
#define KAI_REC_SOURCE_BUNDLE_SHA256    0x010
#define KAI_REC_SEQUENCE_WORDS_SHA256   0x050
#define KAI_REC_TRACE_PROFILE_SHA256    0x090
#define KAI_REC_DIGEST_BYTES            64
#define KAI_REC_MODULE_UID              0x0D0
#define KAI_REC_RECORD_ADDRESS          0x0D4
#define KAI_REC_BUFFER_BASE             0x0D8
#define KAI_REC_BUFFER_SIZE             0x0DC
#define KAI_REC_SRC_DATA_BASE           0x0E0
#define KAI_REC_SRC_DATA_PHYS           0x0E4
#define KAI_REC_DST_DATA_BASE           0x0E8
#define KAI_REC_DST_DATA_PHYS           0x0EC
#define KAI_REC_SRC_GUARD_PRE_BASE      0x0F0
#define KAI_REC_SRC_GUARD_POST_BASE     0x0F4
#define KAI_REC_DST_GUARD_PRE_BASE      0x0F8
#define KAI_REC_DST_GUARD_POST_BASE     0x0FC
#define KAI_REC_INPUT_BYTES             0x100
#define KAI_REC_INPUT_TOTAL_BYTES       0x104
#define KAI_REC_KIRK_COMMAND            0x108
#define KAI_REC_KIRK_BASE               0x10C
#define KAI_REC_INTC_BASE               0x110
#define KAI_REC_KIRK_IRQ_BIT            0x114
#define KAI_REC_SYSREG_BUSCLOCK_ADDR    0x118
#define KAI_REC_BUSCLOCK_KIRK_BIT       0x11C
#define KAI_REC_EXPECTED_CONFIG         0x120
#define KAI_REC_EXPECTED_SHA1           0x124
#define KAI_REC_EXPECTED_SHA1_BYTES     20
#define KAI_REC_LEAF_START              0x138
#define KAI_REC_LEAF_END                0x13C
#define KAI_REC_ROW_COUNT               0x140
#define KAI_REC_ROW_SIZE                0x144
#define KAI_REC_REPEAT_COUNT            0x148
#define KAI_REC_COMPLETED_ROWS          0x14C
#define KAI_REC_FATAL_STAGE             0x150
#define KAI_REC_FATAL_ROW               0x154
#define KAI_REC_RESTORE_FAILED          0x158
#define KAI_REC_KIRK_LEFT_NON_IDLE      0x15C
#define KAI_REC_PENDING_LEFT_SET        0x160
#define KAI_REC_GUARD_FAILED            0x164
#define KAI_REC_BUSCLOCK_RESTORE_FAILED 0x168
#define KAI_REC_HOST_IO_SKIPPED         0x16C
#define KAI_REC_OUTPUT_OPEN_ATTEMPTED   0x170
#define KAI_REC_OUTPUT_OPEN_RESULT      0x174
#define KAI_REC_UNLOAD_PERMITTED        0x178
#define KAI_REC_RESERVED                0x17C
#define KAI_REC_RESERVED_WORDS          18
#define KAI_REC_ROWS                    0x1C4
#define KAI_REC_STRUCTURAL_CHECKSUM     0x2834
#define KAI_REC_RECORD_SIZE             0x2838
#define KAI_REC_END_MAGIC               0x283C
#define KAI_REC_SIZE                    0x2840

#define KAI_RECORD_END_MAGIC            0x334B4149
#define KAI_SCHEMA_VERSION              3

/* ---------------------------------------------------------- status codes */

/* Leaf-side fatal stages (recorded in KAI_ROW_FATAL_STAGE).
 * Stages 1-5 all occur BEFORE any KIRK register write. */
#define KAI_FATAL_NONE                  0
#define KAI_FATAL_ENTRY_LATCH           1
#define KAI_FATAL_DISABLED_LATCH        2
#define KAI_FATAL_CONFIG                3
#define KAI_FATAL_PRECHECK_STATUS       4
#define KAI_FATAL_PRECHECK_PENDING      5
#define KAI_FATAL_POLL_TIMEOUT          6
/* "not idle" is evaluated against KAI_STATUS_IDLE_MASK, not against zero. */
#define KAI_FATAL_KIRK_NOT_IDLE         7
#define KAI_FATAL_PENDING_LEFT_SET      8
/* Bus-clock stages 9 and 10 bracket everything else: 9 happens before any KIRK
 * access at all, 10 in the restore block. */
#define KAI_FATAL_BUSCLOCK_ENABLE       9
#define KAI_FATAL_BUSCLOCK_RESTORE      10

/* Host-side fatal stages (recorded in KAI_REC_FATAL_STAGE). */
#define KAI_HOST_FATAL_MODULE_UID       0x10
#define KAI_HOST_FATAL_RECORD_SEGMENT   0x11
#define KAI_HOST_FATAL_BUFFER_SEGMENT   0x12
#define KAI_HOST_FATAL_RECORD_ALIGNMENT 0x13
#define KAI_HOST_FATAL_BUFFER_ALIGNMENT 0x14
#define KAI_HOST_FATAL_RESTORE          0x15
#define KAI_HOST_FATAL_GUARD            0x16

/* Leaf progress bits (recorded in KAI_ROW_STAGE_FLAGS). */
#define KAI_STAGE_ENTRY_SAMPLED         0x00000001
#define KAI_STAGE_LATCH_SUSPENDED       0x00000002
#define KAI_STAGE_PRECONDITIONS_OK      0x00000004
#define KAI_STAGE_COMMAND_WRITTEN       0x00000008
#define KAI_STAGE_ADDRESSES_WRITTEN     0x00000010
#define KAI_STAGE_ARM_WRITTEN           0x00000020
#define KAI_STAGE_STARTED               0x00000040
#define KAI_STAGE_POLL_DONE             0x00000080
#define KAI_STAGE_COMPLETE_SAMPLED      0x00000100
#define KAI_STAGE_ACK_FIXED             0x00000200
#define KAI_STAGE_ACK_STATUS            0x00000400
#define KAI_STAGE_END_ASYNC             0x00000800
#define KAI_STAGE_RECOVERY_ACK          0x00001000
#define KAI_STAGE_FINAL_SAMPLED         0x00002000
#define KAI_STAGE_IDLE_VERIFIED         0x00004000
#define KAI_STAGE_RESTORED              0x00008000
#define KAI_STAGE_RESTORED_SAMPLED      0x00010000
#define KAI_STAGE_SAFE_STATE_VERIFIED   0x00020000
#define KAI_STAGE_BUSCLOCK_ENABLED      0x00040000
#define KAI_STAGE_BUSCLOCK_RESTORED     0x00080000
/* Stages every complete row must reach.  KAI_STAGE_IDLE_VERIFIED is NOT one
 * of them: it is the strict observation "status read back as exactly 0", which
 * hardware shows is not the quiescent state.  KAI_STAGE_SAFE_STATE_VERIFIED is
 * the safety gate and masks with KAI_STATUS_IDLE_MASK. */
#define KAI_STAGE_REQUIRED              0x000FA1DF
#define KAI_STAGE_ALL                   0x000FFFFF

/* Informational observations (recorded in KAI_ROW_OBSERVATION_FLAGS). */
#define KAI_OBS_ARM_WRITTEN             0x00000001
#define KAI_OBS_END_ASYNC_WRITTEN       0x00000002
#define KAI_OBS_ACK_FIXED_WRITTEN       0x00000004
#define KAI_OBS_ACK_STATUS_WRITTEN      0x00000008
#define KAI_OBS_RECOVERY_ACK_USED       0x00000010
#define KAI_OBS_PENDING_RAW_AT_COMPLETE 0x00000020
#define KAI_OBS_PENDING_MSK_AT_COMPLETE 0x00000040
#define KAI_OBS_PENDING_RAW_AT_FINAL    0x00000080
#define KAI_OBS_POLL_BUDGET_LOOP        0x00000100
#define KAI_OBS_POLL_BUDGET_COUNT       0x00000200

/* Poll exit reasons (recorded in KAI_ROW_POLL_EXIT_REASON). */
#define KAI_POLL_EXIT_NONE              0
#define KAI_POLL_EXIT_STATUS            1
#define KAI_POLL_EXIT_LOOP              2
#define KAI_POLL_EXIT_COUNT             3

/* ------------------------------------------------------------- row plan */

/* The six row kinds, one macro group per kind, so that the C module, the
 * assembly leaf's inputs and the Python tooling all read the same plan.
 *
 *   0 FIRMWARE      the exact memlmd SemaphoreAsync shape (memlmd_02.c:1080-1097)
 *   1 ARM_ZERO      identical but the arm pattern is 0            (Q1)
 *   2 ARM_ONE       identical but the arm pattern is 1            (Q1)
 *   3 PARTIAL_ACK   armed 0x33, acknowledged first with 0x10      (Q7)
 *   4 SUPERSET_ACK  armed 0x33, acknowledged only with 0x33       (Q7)
 *   5 POLLED        no 0x20 and no 0x24 write at all              (Q8)
 */
#define KAI_PLAN0_ARM_ENABLE            1
#define KAI_PLAN0_ARM_VALUE             0x33
#define KAI_PLAN0_ACK_FIXED_ENABLE      0
#define KAI_PLAN0_ACK_FIXED_VALUE       0x00
#define KAI_PLAN0_ACK_STATUS_ENABLE     1
#define KAI_PLAN0_END_ASYNC_ENABLE      1
#define KAI_PLAN0_END_ASYNC_VALUE       0x33

#define KAI_PLAN1_ARM_ENABLE            1
#define KAI_PLAN1_ARM_VALUE             0x00
#define KAI_PLAN1_ACK_FIXED_ENABLE      0
#define KAI_PLAN1_ACK_FIXED_VALUE       0x00
#define KAI_PLAN1_ACK_STATUS_ENABLE     1
#define KAI_PLAN1_END_ASYNC_ENABLE      1
#define KAI_PLAN1_END_ASYNC_VALUE       0x00

#define KAI_PLAN2_ARM_ENABLE            1
#define KAI_PLAN2_ARM_VALUE             0x01
#define KAI_PLAN2_ACK_FIXED_ENABLE      0
#define KAI_PLAN2_ACK_FIXED_VALUE       0x00
#define KAI_PLAN2_ACK_STATUS_ENABLE     1
#define KAI_PLAN2_END_ASYNC_ENABLE      1
#define KAI_PLAN2_END_ASYNC_VALUE       0x01

#define KAI_PLAN3_ARM_ENABLE            1
#define KAI_PLAN3_ARM_VALUE             0x33
#define KAI_PLAN3_ACK_FIXED_ENABLE      1
#define KAI_PLAN3_ACK_FIXED_VALUE       0x10
#define KAI_PLAN3_ACK_STATUS_ENABLE     1
#define KAI_PLAN3_END_ASYNC_ENABLE      1
#define KAI_PLAN3_END_ASYNC_VALUE       0x33

#define KAI_PLAN4_ARM_ENABLE            1
#define KAI_PLAN4_ARM_VALUE             0x33
#define KAI_PLAN4_ACK_FIXED_ENABLE      1
#define KAI_PLAN4_ACK_FIXED_VALUE       0x33
#define KAI_PLAN4_ACK_STATUS_ENABLE     0
#define KAI_PLAN4_END_ASYNC_ENABLE      1
#define KAI_PLAN4_END_ASYNC_VALUE       0x33

#define KAI_PLAN5_ARM_ENABLE            0
#define KAI_PLAN5_ARM_VALUE             0x00
#define KAI_PLAN5_ACK_FIXED_ENABLE      0
#define KAI_PLAN5_ACK_FIXED_VALUE       0x00
#define KAI_PLAN5_ACK_STATUS_ENABLE     1
#define KAI_PLAN5_END_ASYNC_ENABLE      0
#define KAI_PLAN5_END_ASYNC_VALUE       0x00
