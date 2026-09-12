#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static void host_wait_hook(void);

#define PSPRECOMP_SYSTIMER_DELIVERY_HOST_TEST 1
#define PSPRECOMP_SYSTIMER_DELIVERY_WAIT_HOOK() host_wait_hook()
#include "main.c"

typedef struct MockState {
    int32_t module_uid;
    int32_t alloc_result;
    int32_t set_handler_setup_result;
    int32_t set_handler_cleanup_result;
    int32_t start_result;
    int32_t stop_result;
    int32_t free_result;
    int32_t open_result;
    int32_t write_result;
    int32_t close_result;
    uint32_t callback_on_start;
    uint32_t callback_on_wait_iteration;
    uint32_t wait_iterations;
    PsprecompSTimerCallback handler;
    void *common;
    int32_t handler_timer_id;
} MockState;

static MockState mock;

static void fail(const char *scenario, const char *message) {
    fprintf(stderr, "%s: %s\n", scenario, message);
    exit(1);
}

#define EXPECT_TRUE(SCENARIO, EXPR) do { if (!(EXPR)) fail((SCENARIO), #EXPR); } while (0)
#define EXPECT_EQ(SCENARIO, ACTUAL, EXPECTED) do { \
    int32_t actual_value = (int32_t)(ACTUAL); \
    int32_t expected_value = (int32_t)(EXPECTED); \
    if (actual_value != expected_value) { \
        fprintf(stderr, "%s: %s was %d, expected %d\n", \
                (SCENARIO), #ACTUAL, actual_value, expected_value); \
        exit(1); \
    } \
} while (0)

static void reset_mock(void) {
    mock.module_uid = 0x04000001;
    mock.alloc_result = 0x00352341;
    mock.set_handler_setup_result = 0;
    mock.set_handler_cleanup_result = 0;
    mock.start_result = 0;
    mock.stop_result = 0;
    mock.free_result = 0;
    mock.open_result = 3;
    mock.write_result = RECORD_SIZE_BYTES;
    mock.close_result = 0;
    mock.callback_on_start = 0;
    mock.callback_on_wait_iteration = 0;
    mock.wait_iterations = 0;
    mock.handler = (PsprecompSTimerCallback)0;
    mock.common = (void *)0;
    mock.handler_timer_id = RESULT_UNATTEMPTED;
}

int sceKernelGetModuleIdByAddress(const void *address) {
    (void)address;
    return mock.module_uid;
}

int32_t sceSTimerAlloc(void) {
    return mock.alloc_result;
}

int32_t sceSTimerSetHandler(int32_t timer_id, int32_t compare_value,
                            PsprecompSTimerCallback callback, void *common) {
    (void)compare_value;
    if (callback != (PsprecompSTimerCallback)0) {
        if (mock.set_handler_setup_result == 0) {
            mock.handler = callback;
            mock.common = common;
            mock.handler_timer_id = timer_id;
        }
        return mock.set_handler_setup_result;
    }
    if (mock.set_handler_cleanup_result == 0) {
        mock.handler = (PsprecompSTimerCallback)0;
        mock.common = (void *)0;
        mock.handler_timer_id = RESULT_UNATTEMPTED;
    }
    return mock.set_handler_cleanup_result;
}

int32_t sceSTimerStartCount(int32_t timer_id) {
    if (mock.start_result == 0 && mock.callback_on_start &&
        mock.handler != (PsprecompSTimerCallback)0) {
        (void)mock.handler(timer_id, COMPARE_VALUE, mock.common, 0x55u);
    }
    return mock.start_result;
}

int32_t sceSTimerStopCount(int32_t timer_id) {
    (void)timer_id;
    return mock.stop_result;
}

int32_t sceSTimerFree(int32_t timer_id) {
    (void)timer_id;
    if (mock.free_result == 0) {
        mock.handler = (PsprecompSTimerCallback)0;
        mock.common = (void *)0;
        mock.handler_timer_id = RESULT_UNATTEMPTED;
    }
    return mock.free_result;
}

int sceIoOpen(const char *file, int flags, int mode) {
    (void)file;
    (void)flags;
    (void)mode;
    return mock.open_result;
}

int sceIoWrite(int descriptor, const void *data, unsigned int size) {
    (void)descriptor;
    (void)data;
    (void)size;
    return mock.write_result;
}

int sceIoClose(int descriptor) {
    (void)descriptor;
    return mock.close_result;
}

void psprecomp_capture_callback_context(volatile uint32_t *destination) {
    destination[0] = 0x00088601u;
    destination[1] = 0x90008000u;
    destination[2] = 1u;
}

static void host_wait_hook(void) {
    mock.wait_iterations += 1u;
    if (mock.callback_on_wait_iteration != 0u &&
        mock.wait_iterations == mock.callback_on_wait_iteration &&
        mock.handler != (PsprecompSTimerCallback)0) {
        (void)mock.handler(mock.handler_timer_id, COMPARE_VALUE,
                           mock.common, 0x77u);
    }
}

static void expect_unload_allowed(const char *scenario) {
    EXPECT_EQ(scenario, module_stop(0, (void *)0), 0);
}

static void expect_unload_refused(const char *scenario) {
    EXPECT_TRUE(scenario, module_stop(0, (void *)0) != 0);
}

static void run_success_wait_callback(void) {
    const char *scenario = "success_wait_callback";
    reset_mock();
    mock.callback_on_wait_iteration = 3u;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.callback_count, 1);
    EXPECT_EQ(scenario, record.callback_first_common, record.record_address);
    EXPECT_EQ(scenario, record.callback_last_common, record.record_address);
    EXPECT_EQ(scenario, record.cleanup_succeeded, CLEANUP_CLEAR_HANDLER | CLEANUP_STOP | CLEANUP_FREE);
    EXPECT_EQ(scenario, record.wait_outcome, WAIT_CALLBACK_OBSERVED);
    expect_unload_allowed(scenario);
}

static void run_success_start_callback(void) {
    const char *scenario = "success_start_callback";
    reset_mock();
    mock.callback_on_start = 1u;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.callback_count, 1);
    EXPECT_EQ(scenario, record.callback_first_unknown, 0x55u);
    expect_unload_allowed(scenario);
}

static void run_alloc_failure(void) {
    const char *scenario = "alloc_failure";
    reset_mock();
    mock.alloc_result = (int32_t)0x800200CDu;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_ALLOC);
    EXPECT_EQ(scenario, record.cleanup_attempted, 0);
    expect_unload_allowed(scenario);
}

static void run_set_handler_failure(void) {
    const char *scenario = "set_handler_failure";
    reset_mock();
    mock.set_handler_setup_result = -10;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_SET_HANDLER);
    EXPECT_EQ(scenario, record.first_failure_result, -10);
    EXPECT_EQ(scenario, record.cleanup_succeeded, CLEANUP_CLEAR_HANDLER | CLEANUP_STOP | CLEANUP_FREE);
    expect_unload_allowed(scenario);
}

static void run_start_failure(void) {
    const char *scenario = "start_failure";
    reset_mock();
    mock.start_result = -11;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_START);
    EXPECT_EQ(scenario, record.first_failure_result, -11);
    expect_unload_allowed(scenario);
}

static void run_cleanup_clear_failure(void) {
    const char *scenario = "cleanup_clear_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.set_handler_cleanup_result = -20;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_CLEANUP_CLEAR_HANDLER);
    EXPECT_TRUE(scenario, (record.cleanup_succeeded & CLEANUP_CLEAR_HANDLER) == 0u);
    expect_unload_refused(scenario);
}

static void run_cleanup_stop_failure(void) {
    const char *scenario = "cleanup_stop_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.stop_result = -21;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_CLEANUP_STOP);
    EXPECT_TRUE(scenario, (record.cleanup_succeeded & CLEANUP_STOP) == 0u);
    expect_unload_refused(scenario);
}

static void run_cleanup_free_failure(void) {
    const char *scenario = "cleanup_free_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.free_result = -22;
    EXPECT_EQ(scenario, module_start(0, (void *)0), 0);
    EXPECT_EQ(scenario, record.first_failure_stage, FAILURE_CLEANUP_FREE);
    EXPECT_TRUE(scenario, (record.cleanup_succeeded & CLEANUP_FREE) == 0u);
    expect_unload_refused(scenario);
}

static void run_open_failure(void) {
    const char *scenario = "open_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.open_result = -30;
    EXPECT_EQ(scenario, module_start(0, (void *)0), -30);
    EXPECT_EQ(scenario, record.output_open_attempted, 1);
    expect_unload_refused(scenario);
}

static void run_write_failure(void) {
    const char *scenario = "write_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.write_result = RECORD_SIZE_BYTES - 1;
    EXPECT_EQ(scenario, module_start(0, (void *)0), -1);
    expect_unload_refused(scenario);
}

static void run_close_failure(void) {
    const char *scenario = "close_failure";
    reset_mock();
    mock.callback_on_wait_iteration = 1u;
    mock.close_result = -31;
    EXPECT_EQ(scenario, module_start(0, (void *)0), -31);
    expect_unload_refused(scenario);
}

int main(void) {
    run_success_wait_callback();
    run_success_start_callback();
    run_alloc_failure();
    run_set_handler_failure();
    run_start_failure();
    run_cleanup_clear_failure();
    run_cleanup_stop_failure();
    run_cleanup_free_failure();
    run_open_failure();
    run_write_failure();
    run_close_failure();
    puts("systimer-delivery mocked C lifecycle tests passed");
    return 0;
}
