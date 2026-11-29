// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include <kaihen/patch.h>

#include "nca_reader.hpp"

namespace LayeredFs {

inline constexpr size_t SignatureSiteCount = 3;
inline constexpr size_t NcaReaderSpanCount = 2;

/// A conditional branch in FS that leaves for an error after a signature
/// check failed. Making it a NOP lets what was checked through.
struct SignatureSite {
    /// The branch's offset from FS's text base.
    u64 offset;
    /// The branch and the three instructions after it.
    u8 code[16];
};

struct SignaturePatches {
    OuncehenCodePatch sites[SignatureSiteCount];
    unsigned site_count;
    /// The hook on FS's NCA reader function (nca_reader.hpp): its staged
    /// spans, then its entry branch.
    OuncehenCodePatch reader_spans[NcaReaderSpanCount];
    unsigned reader_span_count;
    OuncehenCodePatch reader_entry;
    bool reader_entry_may_be_visible;
};

/// What HEN keeps on SD to have the patches on again at its next start.
inline constexpr char SignatureSettingOn[] = "on\n";
inline constexpr char SignatureSettingOff[] = "off\n";
/// True when a setting file's first bytes say on: "on" and then nothing
/// more on that line.
bool signatureSettingIsOn(const char* text, size_t size);

/// The offset from FS's text base of the reader function. The resident
/// reads its first instruction to tell whether the patches are on.
inline constexpr u64 NcaReaderFunction = 0x2de60;
/// The offset from FS's text base of the reader hook's continuation, which
/// the resident calls as the original function. Fill the resident's slot
/// with it before the image is mapped.
inline constexpr u64 NcaReaderContinuation = 0x2d350;

/// Patches three checks and hooks the NCA reader function, at any time
/// after the resident is mapped:
/// - the two paths of the fixed-key signature check in FS's reader of
///   Switch 1 format NCA headers, so that an NCA with a changed header opens;
/// - the check for the signed block in a save's extra data, which FS skips
///   for Switch 1 programs only, so that a Switch 2 program's save without
///   the block mounts too;
/// - the reader function, so that reader_entry (the resident's NcaReader
///   entry) runs in its place.
/// All the code is compared first; nothing is written unless it is all as
/// expected. On failure everything visible is taken back. The patches are
/// ordinary ones, which RO restores when its session closes; the hook's
/// spans stay, like those of the other hooks.
Result installSignaturePatches(Service* ro, Handle fs_process,
                               u64 fs_text_base, u64 reader_entry,
                               SignaturePatches* patches);

/// Restores the reader's entry, then the three checks. The spans stay
/// staged: an FS thread may still be in them, and a later installation
/// uses them again.
Result removeSignaturePatches(Service* ro, SignaturePatches* patches);

} // namespace LayeredFs
