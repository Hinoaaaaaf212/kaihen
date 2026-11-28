// SPDX-License-Identifier: GPL-2.0-only
#include "nca_signature_patch.hpp"

#include <cstring>
#include "../common/result.hpp"

namespace LayeredFs {
namespace {

constexpr Result UnexpectedState = MAKERESULT(Module_Libnx, LibnxError_BadInput);
constexpr Result UnexpectedCode = MAKERESULT(Module_Libnx, LibnxError_NotFound);

/// The reader comes before the code that differs between the FS builds with
/// a plan, so one table serves both. The offsets were read from the build
/// with the exFAT driver; the comparison is what qualifies the other.
constexpr NcaSignatureSite Sites[NcaSignatureSiteCount] = {
    {
        0x2edd8,
        {
            0xa0, 0x02, 0x00, 0x36, 0xe8, 0xfb, 0x45, 0xb9,
            0x1f, 0x05, 0x00, 0x71, 0x41, 0x25, 0x00, 0x54,
        },
    },
    {
        0x2f2e0,
        {
            0xfa, 0x34, 0x00, 0x36, 0xe0, 0x03, 0x11, 0x91,
            0x02, 0x25, 0x80, 0x52, 0xe1, 0x03, 0x1f, 0x2a,
        },
    },
};
constexpr u8 Nop[4] = {0x1f, 0x20, 0x03, 0xd5};

} // namespace

Result installNcaSignaturePatches(Service* ro, Handle fs_process,
                                  u64 fs_text_base,
                                  NcaSignaturePatches* patches) {
    if (!ro || fs_process == INVALID_HANDLE || !fs_text_base || !patches ||
        patches->count)
        return UnexpectedState;

    for (const NcaSignatureSite& site : Sites) {
        u8 observed[sizeof(site.code)] = {};
        R_TRY(ouncehenReadFsCode(ro, fs_process, fs_text_base + site.offset,
                                 observed, sizeof(observed)));
        if (std::memcmp(observed, site.code, sizeof(observed)))
            return UnexpectedCode;
    }

    Result rc = 0;
    for (const NcaSignatureSite& site : Sites) {
        OuncehenCodePatch& patch = patches->patches[patches->count];
        rc = ouncehenInstallFsCodePatch(ro, fs_process,
                                        fs_text_base + site.offset,
                                        site.code, Nop, sizeof(Nop), &patch);
        if (R_FAILED(rc)) {
            // RO may own the bytes despite an error reply.
            if (patch.active) ouncehenRemoveFsCodePatch(ro, &patch);
            break;
        }
        patches->count++;
    }
    // One patch alone changes nothing useful: take it back.
    while (R_FAILED(rc) && patches->count) {
        if (R_FAILED(ouncehenRemoveFsCodePatch(
                ro, &patches->patches[patches->count - 1])))
            break;
        patches->count--;
    }
    return rc;
}

} // namespace LayeredFs
