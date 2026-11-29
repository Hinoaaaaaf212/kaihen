// SPDX-License-Identifier: GPL-2.0-only
#include "signature_patches.hpp"

#include <cstring>
#include "../common/result.hpp"

namespace LayeredFs {
namespace {

constexpr Result UnexpectedState = MAKERESULT(Module_Libnx, LibnxError_BadInput);
constexpr Result UnexpectedCode = MAKERESULT(Module_Libnx, LibnxError_NotFound);

// All of this code comes before the code that differs between the FS builds
// with a plan, so one set of offsets serves both. They were read from the
// build with the exFAT driver; the comparisons are what qualifies the other.

constexpr SignatureSite Sites[SignatureSiteCount] = {
    // NCA header: TBZ on the result of the first way to check.
    {
        0x2edd8,
        {
            0xa0, 0x02, 0x00, 0x36, 0xe8, 0xfb, 0x45, 0xb9,
            0x1f, 0x05, 0x00, 0x71, 0x41, 0x25, 0x00, 0x54,
        },
    },
    // NCA header: TBZ on the result of the second.
    {
        0x2f2e0,
        {
            0xfa, 0x34, 0x00, 0x36, 0xe0, 0x03, 0x11, 0x91,
            0x02, 0x25, 0x80, 0x52, 0xe1, 0x03, 0x1f, 0x2a,
        },
    },
    // Save extra data: CBNZ that keeps the error for a Switch 2 program.
    {
        0x3191c,
        {
            0x09, 0xf9, 0xff, 0xb5, 0xe0, 0x03, 0x1f, 0x2a,
            0x68, 0x7e, 0x00, 0xa9, 0xc5, 0xff, 0xff, 0x17,
        },
    },
};
constexpr u8 Nop[4] = {0x1f, 0x20, 0x03, 0xd5};

/// The reader function: PACIBSP, its frame, and the branches on the content
/// attributes in w4.
constexpr u64 NcaReaderTarget = NcaReaderFunction;
constexpr u8 NcaReaderCode[32] = {
    0x7f, 0x23, 0x03, 0xd5, 0xff, 0x03, 0x01, 0xd1,
    0xfd, 0x7b, 0x02, 0xa9, 0xf4, 0x4f, 0x03, 0xa9,
    0xfd, 0x83, 0x00, 0x91, 0x88, 0x1c, 0x00, 0x12,
    0x1f, 0x05, 0x00, 0x71, 0xa0, 0x01, 0x00, 0x54,
};
/// B to the gateway.
constexpr u8 NcaReaderEntryPatch[4] = {0x5c, 0x00, 0x00, 0x14};

// The hook's spans are the zero padding after two functions near the
// reader, 16 bytes each.
constexpr u64 NcaReaderGateway = 0x2dfd0;
/// The resident lies in FS's heap, below this.
constexpr u64 GatewayTargetLimit = 1ull << 48;
/// BTI JC; PACIBSP; B to the reader's second instruction.
constexpr u8 NcaReaderContinuationImage[16] = {
    0xdf, 0x24, 0x03, 0xd5, 0x7f, 0x23, 0x03, 0xd5,
    0xc3, 0x02, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00,
};
constexpr u8 ZeroSpan[16] = {};

/// The gateway: MOVZ and two MOVK put the resident's entry in x16, and BR
/// goes there. The target is in the instructions because FS's text is
/// execute-only: a literal beside the gateway could not be loaded.
void gatewayImage(u64 target, u8 (&image)[16]) {
    const u32 words[4] = {
        0xd2800010u | static_cast<u32>(target & 0xffff) << 5,
        0xf2a00010u | static_cast<u32>(target >> 16 & 0xffff) << 5,
        0xf2c00010u | static_cast<u32>(target >> 32 & 0xffff) << 5,
        0xd61f0200u,
    };
    std::memcpy(image, words, sizeof(words));
}

Result stageSpan(Service* ro, Handle process, u64 address, const void* bytes,
                 SignaturePatches* patches) {
    OuncehenCodePatch& patch =
        patches->reader_spans[patches->reader_span_count];
    const Result result = ouncehenInstallFsStagingPatch(
        ro, process, address, ZeroSpan, bytes, sizeof(ZeroSpan), &patch);
    if (R_SUCCEEDED(result) || patch.active) patches->reader_span_count++;
    return result;
}

/// Only while no entry branch has been tried: nothing can be in the spans.
void removeSpans(Service* ro, SignaturePatches* patches) {
    while (patches->reader_span_count) {
        if (R_FAILED(ouncehenRemoveFsCodePatch(
                ro, &patches->reader_spans[patches->reader_span_count - 1])))
            return;
        patches->reader_span_count--;
    }
}

Result codeIsExpected(Service* ro, Handle process, u64 text_base) {
    for (const SignatureSite& site : Sites) {
        u8 observed[sizeof(site.code)] = {};
        R_TRY(ouncehenReadFsCode(ro, process, text_base + site.offset,
                                 observed, sizeof(observed)));
        if (std::memcmp(observed, site.code, sizeof(observed)))
            return UnexpectedCode;
    }
    u8 reader[sizeof(NcaReaderCode)] = {};
    R_TRY(ouncehenReadFsCode(ro, process, text_base + NcaReaderTarget,
                             reader, sizeof(reader)));
    if (std::memcmp(reader, NcaReaderCode, sizeof(reader)))
        return UnexpectedCode;
    return 0;
}

} // namespace

bool signatureSettingIsOn(const char* text, size_t size) {
    return text && size >= 2 && text[0] == 'o' && text[1] == 'n' &&
           (size == 2 || text[2] == '\n' || text[2] == '\r' ||
            text[2] == ' ');
}

Result installSignaturePatches(Service* ro, Handle fs_process,
                               u64 fs_text_base, u64 reader_entry,
                               SignaturePatches* patches) {
    if (!ro || fs_process == INVALID_HANDLE || !fs_text_base ||
        !reader_entry || reader_entry >= GatewayTargetLimit || !patches ||
        patches->site_count ||
        patches->reader_entry.active ||
        (patches->reader_span_count &&
         patches->reader_span_count != NcaReaderSpanCount))
        return UnexpectedState;

    R_TRY(codeIsExpected(ro, fs_process, fs_text_base));

    Result rc = 0;
    // Spans left by an earlier installation are still the hook's.
    if (!patches->reader_span_count) {
        u8 gateway[16] = {};
        gatewayImage(reader_entry, gateway);
        rc = stageSpan(ro, fs_process, fs_text_base + NcaReaderGateway,
                       gateway, patches);
        if (R_SUCCEEDED(rc)) {
            rc = stageSpan(ro, fs_process,
                           fs_text_base + NcaReaderContinuation,
                           NcaReaderContinuationImage, patches);
        }
        if (R_FAILED(rc)) {
            if (!patches->reader_entry_may_be_visible)
                removeSpans(ro, patches);
            return rc;
        }
    }

    for (const SignatureSite& site : Sites) {
        OuncehenCodePatch& patch = patches->sites[patches->site_count];
        rc = ouncehenInstallFsCodePatch(ro, fs_process,
                                        fs_text_base + site.offset,
                                        site.code, Nop, sizeof(Nop), &patch);
        // RO may own the bytes despite an error reply.
        if (R_SUCCEEDED(rc) || patch.active) patches->site_count++;
        if (R_FAILED(rc)) break;
    }
    if (R_SUCCEEDED(rc)) {
        patches->reader_entry_may_be_visible = true;
        rc = ouncehenInstallFsCodePatch(
            ro, fs_process, fs_text_base + NcaReaderTarget, NcaReaderCode,
            NcaReaderEntryPatch, sizeof(NcaReaderEntryPatch),
            &patches->reader_entry);
    }
    if (R_FAILED(rc)) {
        removeSignaturePatches(ro, patches);
        if (!patches->reader_entry_may_be_visible) removeSpans(ro, patches);
    }
    return rc;
}

Result removeSignaturePatches(Service* ro, SignaturePatches* patches) {
    if (!ro || !patches || patches->site_count > SignatureSiteCount)
        return UnexpectedState;
    if (patches->reader_entry.active)
        R_TRY(ouncehenRemoveFsCodePatch(ro, &patches->reader_entry));
    while (patches->site_count) {
        OuncehenCodePatch& patch = patches->sites[patches->site_count - 1];
        if (patch.active) R_TRY(ouncehenRemoveFsCodePatch(ro, &patch));
        patches->site_count--;
    }
    return 0;
}

} // namespace LayeredFs
