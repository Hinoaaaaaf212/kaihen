// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <cstddef>
#include <cstdint>

namespace LayeredFs {

/// FS's function that makes a reader for an NCA: the output slot, the
/// NCA's storage, two arguments for its keys, and in the low byte of the
/// last one the content attributes its record has.
using NcaReaderCreate = uint32_t (*)(void* output, void* storage, void* keys,
                                     void* key_source, uint32_t attributes);

/// Content attributes of Switch 2 content: FS reads it as a Switch 2
/// container and refuses anything else.
constexpr uint32_t NcaSwitch2Attributes = 1;
/// The reader's byte that says which platform the content is for. FS's
/// reader of the Switch 1 format leaves it 0.
constexpr size_t NcaReaderPlatformOffset = 3;

/// The instruction HEN puts at the start of FS's function while signature
/// patches are on: B to the hook's gateway, 0x170 bytes on.
constexpr uint32_t NcaReaderEntryBranch = 0x1400005c;

/// Loader opens a Switch 2 game's code as Switch 2 content. For a Switch 2
/// game that is stored in the Switch 1 format, that fails. When it does,
/// this opens the NCA as Switch 1 content instead and marks the reader as
/// Switch 2. Content that opens on the first try is not touched, and an NCA
/// that opens neither way gets the first error.
uint32_t createNcaReader(NcaReaderCreate original, void* output,
                         void* storage, void* keys, void* key_source,
                         uint32_t attributes);

} // namespace LayeredFs
