// SPDX-License-Identifier: GPL-2.0-only
// Stands in for libkaihen's patch.h in host tests: the same patch record
// and calls, which a test implements over a copy of FS's code.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <switch/result.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef uint64_t u64;
typedef u32 Handle;
#define INVALID_HANDLE ((Handle)0)

typedef struct {
    int unused;
} Service;

typedef struct {
    u64 process_id;
    u64 address;
    u64 size;
    u64 reserved;
} OuncehenCodePatchRange;

typedef struct {
    OuncehenCodePatchRange range;
    bool active;
} OuncehenCodePatch;

Result ouncehenReadFsCode(Service* ro, Handle fs_process, u64 address,
                          void* out, size_t size);
Result ouncehenInstallFsCodePatch(Service* ro, Handle fs_process, u64 address,
                                  const void* expected,
                                  const void* replacement, size_t size,
                                  OuncehenCodePatch* out);
Result ouncehenInstallFsStagingPatch(Service* ro, Handle fs_process,
                                     u64 address, const void* expected,
                                     const void* replacement, size_t size,
                                     OuncehenCodePatch* out);
Result ouncehenRemoveFsCodePatch(Service* ro, OuncehenCodePatch* patch);
