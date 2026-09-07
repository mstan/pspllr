#!/usr/bin/env python3
import pathlib
import shutil
import subprocess
import tempfile
import textwrap

HERE = pathlib.Path(__file__).resolve().parent
MAIN_C = HERE / "main.c"
GCC = pathlib.Path(r"C:\msys64\mingw64\bin\gcc.exe")

HEADER_TEXT = r'''
#ifndef PSPRECOMP_CP0_COUNT_ACTIVITY_STUB_PSP_H
#define PSPRECOMP_CP0_COUNT_ACTIVITY_STUB_PSP_H
#include <stdint.h>
typedef unsigned int SceSize;
typedef unsigned int SceUInt;
typedef int SceUID;
typedef int (*SceKernelThreadEntry)(SceSize args, void *argp);
typedef struct SceKernelThreadOptParam { int size; } SceKernelThreadOptParam;
#define PSP_MODULE_KERNEL 0x1000
#define PSP_MODULE_SINGLE_LOAD 0x0004
#define PSP_MODULE_SINGLE_START 0x0002
#define PSP_MODULE_INFO(name, attributes, major, minor)
#define PSP_O_WRONLY 0x0001
#define PSP_O_CREAT 0x0200
#define PSP_O_EXCL 0x0800
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int initPriority, int stackSize, SceUInt attr, SceKernelThreadOptParam *option);
int sceKernelDeleteThread(SceUID thid);
int sceKernelStartThread(SceUID thid, SceSize arglen, void *argp);
int sceKernelTerminateThread(SceUID thid);
int sceKernelWaitThreadEnd(SceUID thid, SceUInt *timeout);
int sceKernelDelayThread(SceUInt delay);
SceUID sceKernelGetThreadId(void);
int sceKernelGetThreadCurrentPriority(void);
int sceKernelGetThreadExitStatus(SceUID thid);
uint64_t sceKernelGetSystemTimeWide(void);
SceUID sceKernelGetModuleIdByAddress(void *addr);
int sceIoOpen(const char *file, int flags, int mode);
int sceIoWrite(SceUID fd, const void *data, SceSize size);
int sceIoClose(SceUID fd);
int scePowerGetCpuClockFrequencyInt(void);
int scePowerGetBusClockFrequencyInt(void);
#endif
'''

BUILD_ID_TEXT = r'''
#pragma once
#define PSPRECOMP_CP0_COUNT_ACTIVITY_PAYLOAD_VERSION_NUMBER 1u
#define PSPRECOMP_CP0_COUNT_ACTIVITY_SOURCE_BUNDLE_SHA256 "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_SEQUENCE_WORDS_SHA256 "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
#define PSPRECOMP_CP0_COUNT_ACTIVITY_TRACE_PROFILE_SHA256 "cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc"
'''

HARNESS_C = r'''
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "main.c"

#define WORKER_UID 0x1234
#define PARENT_UID 0x4321
#define PARENT_PRIORITY 0x18

struct HarnessConfig {
    int parent_priority;
    int create_status;
    int start_status;
    int wait_statuses[4];
    int wait_count;
    int terminate_status;
    int delete_statuses[4];
    int delete_count;
    int open_status;
    int write_status;
    int close_status;
};

static struct HarnessConfig cfg;
static int wait_calls;
static int terminate_calls;
static int delete_calls;
static int open_calls;
static int write_calls;
static int close_calls;
static uint32_t count_value;
static uint64_t system_time_value;

static void reset_harness(void) {
    memset(&cfg, 0, sizeof(cfg));
    cfg.parent_priority = PARENT_PRIORITY;
    cfg.create_status = WORKER_UID;
    cfg.start_status = 0;
    cfg.wait_statuses[0] = 0;
    cfg.wait_count = 1;
    cfg.terminate_status = 0;
    cfg.delete_statuses[0] = 0;
    cfg.delete_count = 1;
    cfg.open_status = 7;
    cfg.write_status = (int)sizeof(record);
    cfg.close_status = 0;
    wait_calls = 0;
    terminate_calls = 0;
    delete_calls = 0;
    open_calls = 0;
    write_calls = 0;
    close_calls = 0;
    count_value = 0x10000000u;
    system_time_value = 0x200000000ull;
}

static int next_wait_status(void) {
    int index = wait_calls++;
    if (index >= cfg.wait_count) return cfg.wait_statuses[cfg.wait_count - 1];
    return cfg.wait_statuses[index];
}

static int next_delete_status(void) {
    int index = delete_calls++;
    if (index >= cfg.delete_count) return cfg.delete_statuses[cfg.delete_count - 1];
    return cfg.delete_statuses[index];
}

static void require_true(int condition, const char *message) {
    if (!condition) {
        fprintf(stderr, "FAIL: %s\n", message);
        exit(2);
    }
}

uint32_t psprecomp_cp0_count_activity_read32(void) {
    count_value += 17;
    return count_value;
}

uint32_t psprecomp_cp0_count_activity_worker_spin(WorkerState *state) {
    while (!state->stop && state->iterations < state->max_iterations) {
        state->iterations++;
    }
    return state->stop ? 0u : 1u;
}

SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int initPriority, int stackSize, SceUInt attr, SceKernelThreadOptParam *option) {
    (void)name; (void)entry; (void)initPriority; (void)stackSize; (void)attr; (void)option;
    return cfg.create_status;
}

int sceKernelDeleteThread(SceUID thid) {
    require_true(thid == WORKER_UID, "delete called on non-owned worker UID");
    return next_delete_status();
}

int sceKernelStartThread(SceUID thid, SceSize arglen, void *argp) {
    (void)arglen; (void)argp;
    require_true(thid == WORKER_UID, "start called on non-owned worker UID");
    if (cfg.start_status == 0) {
        worker_state.observed_uid = WORKER_UID;
        worker_state.observed_priority = (uint32_t)(cfg.parent_priority + 1);
    }
    return cfg.start_status;
}

int sceKernelTerminateThread(SceUID thid) {
    require_true(thid == WORKER_UID, "terminate called on non-owned worker UID");
    terminate_calls++;
    return cfg.terminate_status;
}

int sceKernelWaitThreadEnd(SceUID thid, SceUInt *timeout) {
    (void)timeout;
    require_true(thid == WORKER_UID, "wait called on non-owned worker UID");
    return next_wait_status();
}

int sceKernelDelayThread(SceUInt delay) {
    (void)delay;
    system_time_value += 10000;
    if (owned_worker_uid == WORKER_UID && record.lifecycle.worker_start_status == 0) {
        worker_state.iterations += 1000;
    }
    return 0;
}

SceUID sceKernelGetThreadId(void) { return PARENT_UID; }
int sceKernelGetThreadCurrentPriority(void) { return cfg.parent_priority; }
int sceKernelGetThreadExitStatus(SceUID thid) { require_true(thid == WORKER_UID, "exit status called on non-owned worker UID"); return 0; }
uint64_t sceKernelGetSystemTimeWide(void) { system_time_value += 3; return system_time_value; }
SceUID sceKernelGetModuleIdByAddress(void *addr) { (void)addr; return 0x7777; }
int sceIoOpen(const char *file, int flags, int mode) { (void)file; (void)flags; (void)mode; open_calls++; return cfg.open_status; }
int sceIoWrite(SceUID fd, const void *data, SceSize size) { (void)fd; (void)data; (void)size; write_calls++; return cfg.write_status; }
int sceIoClose(SceUID fd) { (void)fd; close_calls++; return cfg.close_status; }
int scePowerGetCpuClockFrequencyInt(void) { return 222; }
int scePowerGetBusClockFrequencyInt(void) { return 111; }

static void test_happy_path(void) {
    reset_harness();
    require_true(module_start(0, NULL) == 0, "happy start failed");
    require_true(owned_worker_uid < 0, "happy cleanup did not clear owned UID");
    require_true(worker_cleanup_complete == 1, "happy cleanup incomplete");
    require_true(record.completed_rows == ROW_COUNT, "happy rows incomplete");
    require_true(module_stop(0, NULL) == 0, "happy stop failed");
    require_true(wait_calls == 1, "happy path unexpected wait count");
    require_true(delete_calls == 1, "happy path unexpected delete count");
}

static void test_start_failure_with_owned_uid_returns_resident_then_stop_retries(void) {
    reset_harness();
    cfg.start_status = -77;
    cfg.delete_statuses[0] = -55;
    cfg.delete_statuses[1] = 0;
    cfg.delete_count = 2;
    require_true(module_start(0, NULL) == 0, "start failure with retained UID must keep module resident");
    require_true(owned_worker_uid == WORKER_UID, "start failure did not retain owned UID after delete failure");
    require_true(record.lifecycle.worker_cleanup_complete == 0, "start failure did not mark cleanup incomplete");
    require_true(module_stop(0, NULL) == 0, "stop did not retry delete after start failure");
    require_true(owned_worker_uid < 0, "stop retry did not clear owned UID after start failure");
    require_true(delete_calls == 2, "start failure delete retry count mismatch");
}

static void test_wait_terminate_failure_returns_resident_then_stop_retries(void) {
    reset_harness();
    cfg.wait_statuses[0] = -10;
    cfg.wait_statuses[1] = 0;
    cfg.wait_count = 2;
    cfg.terminate_status = -11;
    require_true(module_start(0, NULL) == 0, "cleanup failure with live worker must keep module resident");
    require_true(owned_worker_uid == WORKER_UID, "cleanup failure did not retain owned UID");
    require_true(record.lifecycle.fatal_stage == FATAL_CLEANUP_INCOMPLETE, "cleanup failure did not set fatal stage");
    require_true(module_stop(0, NULL) == 0, "stop retry did not finish worker cleanup");
    require_true(owned_worker_uid < 0, "stop retry did not clear owned UID");
    require_true(wait_calls == 2, "wait retry count mismatch");
    require_true(terminate_calls == 1, "terminate call count mismatch");
}

static void test_delete_failure_returns_resident_then_stop_retries(void) {
    reset_harness();
    cfg.delete_statuses[0] = -20;
    cfg.delete_statuses[1] = 0;
    cfg.delete_count = 2;
    require_true(module_start(0, NULL) == 0, "delete failure with ended worker must keep module resident");
    require_true(owned_worker_uid == WORKER_UID, "delete failure did not retain owned UID");
    require_true(module_stop(0, NULL) == 0, "stop retry did not delete ended worker");
    require_true(owned_worker_uid < 0, "delete retry did not clear owned UID");
    require_true(delete_calls == 2, "delete retry count mismatch");
}

static void test_io_failure_after_cleanup_returns_error(void) {
    reset_harness();
    cfg.open_status = -30;
    require_true(module_start(0, NULL) == -30, "open failure without owned UID should return error");
    require_true(owned_worker_uid < 0, "open failure after cleanup should not retain owned UID");
    require_true(module_stop(0, NULL) == 0, "stop after open failure without owned UID failed");
}

static void test_io_failures_with_live_worker_remain_resident(void) {
    for (int failure = 0; failure < 4; ++failure) {
        reset_harness();
        cfg.wait_statuses[0] = -10;
        cfg.terminate_status = -11;
        if (failure == 0) cfg.open_status = -30;
        if (failure == 1) cfg.write_status = -31;
        if (failure == 2) cfg.write_status = 17;
        if (failure == 3) cfg.close_status = -32;
        require_true(module_start(0, NULL) == 0, "I/O failure must not unload a live owned worker");
        require_true(owned_worker_uid == WORKER_UID, "I/O error lost live ownership");
        require_true(delete_calls == 0, "worker deleted without successful death wait");
        require_true(module_stop(0, NULL) < 0, "stop must refuse while cleanup still fails");
        require_true(owned_worker_uid == WORKER_UID, "failed stop lost live ownership");
        cfg.wait_statuses[0] = 0;
        require_true(module_stop(0, NULL) == 0, "stop retry did not recover after failures clear");
        require_true(owned_worker_uid < 0 && delete_calls == 1, "recovered stop must delete exactly once");
    }
}

static void test_create_failure_never_cleans_foreign_uid(void) {
    reset_harness();
    cfg.create_status = -66;
    require_true(module_start(0, NULL) == 0, "create failure record was not written");
    require_true(owned_worker_uid < 0, "create failure acquired ownership");
    require_true(record.lifecycle.fatal_stage == FATAL_CREATE_WORKER, "create failure missing fatal stage");
    require_true(wait_calls == 0 && terminate_calls == 0 && delete_calls == 0, "create failure cleaned a nonexistent worker");
}

static void test_bad_parent_priority_fails_without_owned_uid(void) {
    reset_harness();
    cfg.parent_priority = 0x77;
    require_true(module_start(0, NULL) == 0, "bad priority still writes record and returns close status");
    require_true(owned_worker_uid < 0, "bad priority unexpectedly retained worker UID");
    require_true(record.lifecycle.fatal_stage == FATAL_BAD_PRIORITY, "bad priority fatal stage mismatch");
}

int main(void) {
    test_io_failures_with_live_worker_remain_resident();
    test_create_failure_never_cleans_foreign_uid();
    test_happy_path();
    test_start_failure_with_owned_uid_returns_resident_then_stop_retries();
    test_wait_terminate_failure_returns_resident_then_stop_retries();
    test_delete_failure_returns_resident_then_stop_retries();
    test_io_failure_after_cleanup_returns_error();
    test_bad_parent_priority_fails_without_owned_uid();
    puts("cp0-count-activity C lifecycle harness passed");
    return 0;
}
'''


def write_text(path: pathlib.Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(text.encode("utf-8"))


def main() -> int:
    if not GCC.exists():
        raise SystemExit(f"gcc not found at {GCC}")
    with tempfile.TemporaryDirectory(prefix="cp0_count_activity_lifecycle_") as tmp:
        root = pathlib.Path(tmp)
        include = root / "include"
        for header in ["pspkernel.h", "pspiofilemgr.h", "pspmoduleinfo.h", "pspthreadman.h"]:
            write_text(include / header, HEADER_TEXT)
        write_text(root / "build_id.h", BUILD_ID_TEXT)
        harness = root / "lifecycle_harness.c"
        write_text(harness, HARNESS_C)
        exe = root / "lifecycle_harness.exe"
        command = [
            str(GCC), "-std=c11", "-Wall", "-Wextra", "-Werror",
            f"-I{include}", f"-I{root}", f"-I{HERE}",
            str(harness), "-o", str(exe),
        ]
        subprocess.run(command, check=True)
        subprocess.run([str(exe)], check=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())