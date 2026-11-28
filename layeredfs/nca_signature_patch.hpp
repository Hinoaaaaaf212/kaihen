// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <kaihen/patch.h>

namespace LayeredFs {

inline constexpr size_t NcaSignatureSiteCount = 2;

/// Where FS acts on the check of an NCA header's first signature, the one
/// made with the fixed key: a TBZ that leaves for the error when the check
/// failed. FS's reader of Switch 1 format headers has two such paths.
struct NcaSignatureSite {
    /// The TBZ's offset from FS's text base.
    u64 offset;
    /// The TBZ and the three instructions after it.
    u8 code[16];
};

struct NcaSignaturePatches {
    OuncehenCodePatch patches[NcaSignatureSiteCount];
    unsigned count;
};

/// Makes both TBZs a NOP, so that FS opens an NCA whose header was changed.
/// Each site's code is compared first; nothing is written unless both are
/// as expected. The patches are ordinary ones, which RO restores when its
/// session closes.
Result installNcaSignaturePatches(Service* ro, Handle fs_process,
                                  u64 fs_text_base,
                                  NcaSignaturePatches* patches);

} // namespace LayeredFs
