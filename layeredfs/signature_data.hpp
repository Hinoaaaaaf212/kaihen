// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "code_verification.hpp"

namespace LayeredFs {

/// FS's Write and Flush for a file it opened for writing.
struct CodeFsFileWriteMethods {
    uint32_t (*write)(void* file, int64_t offset,
                      const CodeFsFileBuffer* buffer, int64_t size,
                      uint32_t option);
    uint32_t (*flush)(void* file);
};

/// A program's signature_data.<program ID>.bin: the block FS hands Loader
/// with the program's code, the size of its main.npdm, then main.npdm.
constexpr size_t SignatureDataPolicySizeOffset = CodeVerificationSize;
constexpr size_t SignatureDataPolicyOffset = SignatureDataPolicySizeOffset + 4;
constexpr size_t SignatureDataMaxPolicySize = 0x4000;

enum class SignatureDataStatus {
    Saved,
    NoFile,
    AlreadySaved,
    TooSmall,
    InvalidInput,
    InvalidPolicy,
    ReadFailed,
    WriteFailed,
};

/// A tool that signs another game as this one needs this game's signature
/// data, which only FS and Loader see. The tool makes the file in the game's
/// folder, zero-filled and large enough; this fills it the next time that
/// program starts. The file is never created or resized here. One
/// whose size field is set is left alone while its block is the one FS
/// made; after an update of the game it is filled again. The size field is
/// cleared first and written last.
SignatureDataStatus saveSignatureData(
    void* native_filesystem, void* sd_filesystem, uint64_t program_id,
    const CodeFsFileMethods& methods, const CodeFsFileWriteMethods& writer,
    const CodeFsFileBuffer* verification);

} // namespace LayeredFs
