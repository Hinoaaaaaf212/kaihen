// SPDX-License-Identifier: GPL-2.0-only
// Stands in for libnx's result.h in host tests of code that HEN runs.
#pragma once

#include <stdint.h>

typedef uint32_t Result;

#define R_SUCCEEDED(rc) ((rc) == 0)
#define R_FAILED(rc) ((rc) != 0)
#define MAKERESULT(module, description) \
    ((((module) & 0x1ff) | ((description) & 0x1fff) << 9))

enum { Module_Libnx = 345 };
enum { LibnxError_NotFound = 10, LibnxError_BadInput = 11 };
