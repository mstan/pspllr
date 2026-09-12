#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void mock_wait_hook(void);
#define PSPRECOMP_SYSTIMER_PENDING_ACK_HOST_TEST 1
#define PSPRECOMP_SYSTIMER_PENDING_ACK_WAIT_HOOK() mock_wait_hook()
#include "main.c"

#define REQUIRE(expr) do { if (!(expr)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); exit(1); } } while (0)

struct MockState {
    int32_t module_id;
    int32_t alloc_result;
    int32_t set_handler_result;
    int32_t start_result;
    int32_t clear_handler_result;
    int32_t stop_result;
    int32_t free_result;
    int32_t open_result;
    int32_t write_result;
    int32_t close_result;
    int32_t suspend_token;
    uint32_t bank0_pending;
    uint32_t bank0_enabled;
    uint32_t latch;
    uint32_t count;
    uint32_t poll_pending;
    uint32_t base_clears_pending;
    uint32_t data_clears_pending;
    uint32_t callback_on_set;
    uint32_t callback_on_start;
    uint32_t callback_on_wait;
    uint32_t suspend_leaves_latch_set;
    uint32_t restore_wrong_latch;
    uint32_t alloc_calls;
    uint32_t set_calls;
    uint32_t clear_calls;
    uint32_t start_calls;
    uint32_t stop_calls;
    uint32_t free_calls;
    uint32_t suspend_calls;
    uint32_t resume_calls;
    uint32_t snapshot_calls;
    uint32_t poll_calls;
    uint32_t base_reads;
    uint32_t data_reads;
    uint32_t open_calls;
    uint32_t write_calls;
    uint32_t close_calls;
    uint32_t wait_hook_calls;
    int32_t registered_timer_id;
    int32_t registered_compare;
    PsprecompSTimerCallback registered_callback;
    void *registered_common;
    char opened_path[96];
};

static struct MockState mock;

static void reset_mock(void)
{
    memset(&mock, 0, sizeof(mock));
    mock.module_id = 0x04083F55;
    mock.alloc_result = 1;
    mock.set_handler_result = 0;
    mock.start_result = 0;
    mock.clear_handler_result = 0;
    mock.stop_result = 0;
    mock.free_result = 0;
    mock.open_result = 17;
    mock.write_result = -0x5555;
    mock.close_result = 0;
    mock.suspend_token = 1;
    mock.bank0_enabled = 0xFFFFFFFFu;
    mock.latch = 1;
    mock.count = 100;
    mock.poll_pending = 1;
    mock.base_clears_pending = 1;
}

static uint32_t next_count(void)
{
    mock.count += 5u;
    return mock.count;
}

int sceKernelGetModuleIdByAddress(const void *address)
{
    (void)address;
    return mock.module_id;
}

int32_t sceSTimerAlloc(void)
{
    mock.alloc_calls++;
    return mock.alloc_result;
}

int32_t sceSTimerFree(int32_t timer_id)
{
    REQUIRE(timer_id == mock.alloc_result);
    mock.free_calls++;
    return mock.free_result;
}

int32_t sceSTimerStartCount(int32_t timer_id)
{
    REQUIRE(timer_id == mock.alloc_result);
    mock.start_calls++;
    if (mock.callback_on_start && mock.registered_callback) {
        mock.registered_callback(timer_id, 0x11112222u, mock.registered_common, 0x33334444u);
    }
    return mock.start_result;
}

int32_t sceSTimerStopCount(int32_t timer_id)
{
    REQUIRE(timer_id == mock.alloc_result);
    mock.stop_calls++;
    return mock.stop_result;
}

int32_t sceSTimerSetHandler(int32_t timer_id, int32_t compare_value, PsprecompSTimerCallback callback, void *common)
{
    REQUIRE(timer_id == mock.alloc_result);
    if (callback != 0) {
        mock.set_calls++;
        mock.registered_timer_id = timer_id;
        mock.registered_compare = compare_value;
        mock.registered_callback = callback;
        mock.registered_common = common;
        if (mock.callback_on_set) {
            callback(timer_id, 0x01020304u, common, 0x05060708u);
        }
        return mock.set_handler_result;
    }

    mock.clear_calls++;
    if (mock.clear_handler_result == 0) {
        mock.registered_callback = 0;
        mock.registered_common = 0;
    }
    return mock.clear_handler_result;
}

unsigned int sceKernelCpuSuspendIntr(void)
{
    mock.suspend_calls++;
    if (!mock.suspend_leaves_latch_set) {
        mock.latch = 0;
    }
    return (unsigned int)mock.suspend_token;
}

void sceKernelCpuResumeIntr(unsigned int intr)
{
    REQUIRE(intr == (unsigned int)mock.suspend_token);
    mock.resume_calls++;
    mock.latch = mock.restore_wrong_latch ? 0u : intr;
}

int sceIoOpen(const char *file, int flags, int mode)
{
    mock.open_calls++;
    snprintf(mock.opened_path, sizeof(mock.opened_path), "%s", file);
    REQUIRE((flags & PSP_O_EXCL) != 0);
    REQUIRE(mode == 0644);
    return mock.open_result;
}

int sceIoWrite(int descriptor, const void *data, unsigned int size)
{
    const volatile SystimerPendingAckRecord *emitted = data;
    REQUIRE(size == sizeof(*emitted));
    REQUIRE(emitted->record_size == size);
    REQUIRE(structural_checksum(emitted) == emitted->structural_checksum);
    REQUIRE(descriptor == mock.open_result);
    mock.write_calls++;
    if (mock.write_result == -0x5555) {
        return (int)size;
    }
    return mock.write_result;
}

int sceIoClose(int descriptor)
{
    REQUIRE(descriptor == mock.open_result);
    mock.close_calls++;
    return mock.close_result;
}

void psprecomp_capture_intc_snapshot(volatile IntcSnapshot *destination)
{
    mock.snapshot_calls++;
    destination->count_before = next_count();
    destination->status = 0x00088601u;
    destination->cause = 0x90000000u;
    destination->interrupt_latch = mock.latch;
    destination->bank0_pending_004 = mock.bank0_pending;
    destination->bank0_enabled_008 = mock.bank0_enabled;
    destination->count_after = next_count();
}

void psprecomp_read_timer1_base_once(volatile TimerRead *destination)
{
    mock.base_reads++;
    destination->count_before = next_count();
    destination->value = 0xBACE0001u;
    if (mock.base_clears_pending) {
        mock.bank0_pending &= ~SYSTIMER1_PENDING_BIT;
    }
    destination->count_after = next_count();
}

void psprecomp_read_timer1_data_once(volatile TimerRead *destination)
{
    mock.data_reads++;
    destination->count_before = next_count();
    destination->value = 0xDA7A0001u;
    if (mock.data_clears_pending) {
        mock.bank0_pending &= ~SYSTIMER1_PENDING_BIT;
    }
    destination->count_after = next_count();
}

void psprecomp_poll_systimer1_pending(volatile PollResult *destination, uint32_t loop_limit, uint32_t count_limit)
{
    REQUIRE(loop_limit == LOOP_LIMIT);
    REQUIRE(count_limit == COUNT_LIMIT);
    mock.poll_calls++;
    destination->count_start = next_count();
    destination->iterations = 7;
    if (mock.poll_pending) {
        mock.bank0_pending |= SYSTIMER1_PENDING_BIT;
        destination->pending_seen = 1;
        destination->exit_reason = POLL_PENDING;
    } else {
        destination->pending_seen = 0;
        destination->exit_reason = POLL_LOOP_LIMIT;
    }
    destination->last_bank0_pending_004 = mock.bank0_pending;
    destination->count_end = next_count();
}

static void mock_wait_hook(void)
{
    mock.wait_hook_calls++;
    if (mock.callback_on_wait && mock.registered_callback && record.callback_count == 0u) {
        mock.registered_callback(mock.registered_timer_id, 0xABCD1234u, mock.registered_common, 0x88776655u);
    }
}

static void expect_common_success(int32_t ret)
{
    REQUIRE(ret == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.timer_index == EXPECTED_TIMER_INDEX);
    REQUIRE(record.compare_value == COMPARE_VALUE);
    REQUIRE(record.cpu_suspend_attempted == 1);
    REQUIRE(record.cpu_suspend_latch_matches_pre_start == 1);
    REQUIRE(record.cpu_suspend_latch_observed_zero == 1);
    REQUIRE(record.cpu_restore_completed == 1);
    REQUIRE(record.cpu_restore_latch_matches_token == 1);
    REQUIRE(record.callback_count_before_suspend == 0);
    REQUIRE(record.callback_count_at_pending == 0);
    REQUIRE(record.callback_count_before_restore == 0);
    REQUIRE(mock.suspend_calls == 1);
    REQUIRE(mock.resume_calls == 1);
    REQUIRE(mock.clear_calls == 1);
    REQUIRE(mock.stop_calls == 1);
    REQUIRE(mock.free_calls == 1);
    REQUIRE(record.cleanup_attempted == 7);
    REQUIRE(record.cleanup_succeeded == 7);
    REQUIRE(strcmp(mock.opened_path, "host0:/psprecomp_systimer1_pending_ack_v2.bin") == 0);
}

static void test_ack_cleared_no_callback_success(void)
{
    reset_mock();
    REQUIRE(module_start(0, 0) == 0);
    expect_common_success(0);
    REQUIRE(mock.start_calls == 1);
    REQUIRE(mock.poll_calls == 1);
    REQUIRE(mock.base_reads == 1);
    REQUIRE(mock.data_reads == 0);
    REQUIRE(record.base_read_attempted == 1);
    REQUIRE(record.data_read_skipped_not_pending_after_base == 1);
    REQUIRE(record.callback_count == 0);
    REQUIRE(record.first_failure_stage == FAILURE_NONE);
}

static void test_data_read_path_and_later_callback(void)
{
    reset_mock();
    mock.base_clears_pending = 0;
    mock.data_clears_pending = 0;
    mock.callback_on_wait = 1;
    REQUIRE(module_start(0, 0) == 0);
    expect_common_success(0);
    REQUIRE(mock.base_reads == 1);
    REQUIRE(mock.data_reads == 1);
    REQUIRE(record.data_read_attempted == 1);
    REQUIRE(record.callback_count == 1);
    REQUIRE(record.callback_common == record.record_address);
    REQUIRE(record.callback_timer_count == 0xABCD1234u);
}

static void test_stale_pending_refuses_before_suspend(void)
{
    reset_mock();
    mock.bank0_pending = SYSTIMER1_PENDING_BIT;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.stale_pending_refused == 1);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.first_failure_stage == FAILURE_STALE_PENDING);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.base_reads == 0);
}

static void test_stale_pending_latch_zero_skips_host_io_and_preserves_failure(void)
{
    reset_mock();
    mock.bank0_pending = SYSTIMER1_PENDING_BIT;
    mock.latch = 0;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.stale_pending_refused == 1);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.first_failure_stage == FAILURE_STALE_PENDING);
    REQUIRE(record.output_open_attempted == 0);
    REQUIRE(record.output_open_result == RESULT_UNATTEMPTED);
    REQUIRE(record.structural_checksum != 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.open_calls == 0);
    REQUIRE(mock.write_calls == 0);
}

static void test_early_callback_before_suspend_refuses_before_start(void)
{
    reset_mock();
    mock.callback_on_set = 1;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.early_callback_refused == 1);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.first_failure_stage == FAILURE_EARLY_CALLBACK);
    REQUIRE(record.callback_count_before_suspend == 1);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
}

static void test_early_callback_during_start_disqualifies_ack(void)
{
    reset_mock();
    mock.callback_on_start = 1;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.early_callback_refused == 1);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.callback_count_at_pending == 1);
    REQUIRE(mock.start_calls == 1);
    REQUIRE(mock.poll_calls == 1);
    REQUIRE(mock.base_reads == 0);
}

static void test_suspend_wrong_readback_refuses_start_and_restores(void)
{
    reset_mock();
    mock.suspend_leaves_latch_set = 1;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.first_failure_stage == FAILURE_CPU_SUSPEND);
    REQUIRE(record.cpu_suspend_latch_observed_zero == 0);
    REQUIRE(record.cpu_restore_completed == 1);
    REQUIRE(mock.suspend_calls == 1);
    REQUIRE(mock.resume_calls == 1);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.poll_calls == 0);
}

static void test_restore_wrong_readback_refuses_unload_without_host_io(void)
{
    reset_mock();
    mock.restore_wrong_latch = 1;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_IRQ_RESTORE);
    REQUIRE(record.cpu_restore_attempted == 1);
    REQUIRE(record.cpu_restore_completed == 0);
    REQUIRE(record.cpu_restore_latch_matches_token == 0);
    REQUIRE(record.output_open_attempted == 0);
    REQUIRE(record.output_open_result == RESULT_UNATTEMPTED);
    REQUIRE(record.structural_checksum != 0);
    REQUIRE(mock.open_calls == 0);
    REQUIRE(mock.write_calls == 0);
    REQUIRE(mock.close_calls == 0);
    REQUIRE(mock.wait_hook_calls == 0);
    REQUIRE(mock.resume_calls == 1);
}

static void test_pre_start_latch_zero_refuses_before_suspend_without_host_io(void)
{
    reset_mock();
    mock.latch = 0;
    mock.suspend_token = 0;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_CPU_SUSPEND);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.reserved_reason == 1);
    REQUIRE(record.cpu_suspend_attempted == 0);
    REQUIRE(record.output_open_attempted == 0);
    REQUIRE(record.structural_checksum != 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.open_calls == 0);
    REQUIRE(mock.write_calls == 0);
}

static void test_timeout_restores_and_skips_ack_reads(void)
{
    reset_mock();
    mock.poll_pending = 0;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(record.first_failure_stage == FAILURE_PENDING_TIMEOUT);
    REQUIRE(record.pending_claim_disqualified == 1);
    REQUIRE(record.cpu_restore_completed == 1);
    REQUIRE(mock.base_reads == 0);
    REQUIRE(mock.data_reads == 0);
}

static void test_start_failure_restores_latch_before_cleanup(void)
{
    reset_mock();
    mock.start_result = -13;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(mock.suspend_calls == 1);
    REQUIRE(mock.resume_calls == 1);
    REQUIRE(mock.poll_calls == 0);
    REQUIRE(mock.base_reads == 0);
    REQUIRE(record.first_failure_stage == FAILURE_START);
    REQUIRE(record.cpu_restore_completed == 1);
}

static void test_allocation_failure_has_no_owned_cleanup(void)
{
    reset_mock();
    mock.alloc_result = -7;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(mock.set_calls == 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.clear_calls == 0);
    REQUIRE(record.first_failure_stage == FAILURE_ALLOC);
}

static void test_allocation_failure_latch_zero_skips_host_io_and_preserves_failure(void)
{
    reset_mock();
    mock.alloc_result = -7;
    mock.latch = 0;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_ALLOC);
    REQUIRE(record.output_open_attempted == 0);
    REQUIRE(record.output_open_result == RESULT_UNATTEMPTED);
    REQUIRE(record.structural_checksum != 0);
    REQUIRE(mock.set_calls == 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.open_calls == 0);
    REQUIRE(mock.write_calls == 0);
}

static void test_wrong_instance_exits_through_cleanup_before_start(void)
{
    reset_mock();
    mock.alloc_result = 4;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(mock.set_calls == 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.clear_calls == 1);
    REQUIRE(mock.stop_calls == 1);
    REQUIRE(mock.free_calls == 1);
    REQUIRE(record.first_failure_stage == FAILURE_UNEXPECTED_TIMER_INDEX);
}

static void test_set_handler_failure_cleans_owned_timer(void)
{
    reset_mock();
    mock.set_handler_result = -11;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == 0);
    REQUIRE(mock.suspend_calls == 0);
    REQUIRE(mock.start_calls == 0);
    REQUIRE(mock.clear_calls == 1);
    REQUIRE(mock.stop_calls == 1);
    REQUIRE(mock.free_calls == 1);
    REQUIRE(record.first_failure_stage == FAILURE_SET_HANDLER);
}

static void test_cleanup_failures_refuse_unload(void)
{
    reset_mock();
    mock.clear_handler_result = -21;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_CLEANUP_CLEAR_HANDLER);

    reset_mock();
    mock.stop_result = -22;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_CLEANUP_STOP);

    reset_mock();
    mock.free_result = -23;
    REQUIRE(module_start(0, 0) == 0);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(record.first_failure_stage == FAILURE_CLEANUP_FREE);
}

static void test_output_failures_refuse_unload_and_surface_return(void)
{
    reset_mock();
    mock.open_result = -30;
    REQUIRE(module_start(0, 0) == -30);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(mock.write_calls == 0);

    reset_mock();
    mock.write_result = 12;
    REQUIRE(module_start(0, 0) == -1);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
    REQUIRE(mock.close_calls == 1);

    reset_mock();
    mock.close_result = -31;
    REQUIRE(module_start(0, 0) == -31);
    REQUIRE(module_stop(0, 0) == MODULE_STOP_REFUSE);
}

int main(void)
{
    test_ack_cleared_no_callback_success();
    test_data_read_path_and_later_callback();
    test_stale_pending_refuses_before_suspend();
    test_stale_pending_latch_zero_skips_host_io_and_preserves_failure();
    test_early_callback_before_suspend_refuses_before_start();
    test_early_callback_during_start_disqualifies_ack();
    test_suspend_wrong_readback_refuses_start_and_restores();
    test_restore_wrong_readback_refuses_unload_without_host_io();
    test_pre_start_latch_zero_refuses_before_suspend_without_host_io();
    test_timeout_restores_and_skips_ack_reads();
    test_start_failure_restores_latch_before_cleanup();
    test_allocation_failure_has_no_owned_cleanup();
    test_allocation_failure_latch_zero_skips_host_io_and_preserves_failure();
    test_wrong_instance_exits_through_cleanup_before_start();
    test_set_handler_failure_cleans_owned_timer();
    test_cleanup_failures_refuse_unload();
    test_output_failures_refuse_unload_and_surface_return();
    puts("17 pending-ack lifecycle tests passed");
    return 0;
}
