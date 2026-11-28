// SPDX-License-Identifier: GPL-2.0-only
#pragma once

#include "codefs_identity.hpp"

namespace LayeredFs {

/// What FS hands Loader with a game's code: at 0 the second signature of
/// the program NCA's header, at 0x180 the SHA-256 of the header bytes it
/// signs (0x200 to 0x400), and at 0x1a0 whether Loader is to check them
/// against the key in main.npdm.
constexpr size_t CodeVerificationSize = 0x1a4;
constexpr size_t CodeVerificationHashOffset = 0x180;
constexpr size_t CodeVerificationHashSize = 0x20;
/// One record of a game's code_verification.bin: the hash FS reports for a
/// header that was changed, then the block of that header as it was signed.
constexpr size_t CodeVerificationRecordSize =
    CodeVerificationHashSize + CodeVerificationSize;
/// A game's programs, each with its update.
constexpr size_t CodeVerificationMaxRecords = 16;

enum class CodeVerificationStatus {
    Replaced,
    NoFile,
    NoRecord,
    InvalidInput,
    InvalidFile,
    ReadFailed,
};

/// Signature patches let FS open a program NCA whose header was changed,
/// but Loader would still refuse it: the header's second signature no
/// longer matches. When the game's folder has a record whose hash equals
/// the one FS just computed, this replaces the block FS is about to return
/// with the record's, so Loader checks the header as it was signed. Any
/// other block is left alone.
CodeVerificationStatus replaceCodeVerification(
    void* sd_filesystem, uint64_t program_id,
    const CodeFsFileMethods& methods, const CodeFsFileBuffer* verification);

} // namespace LayeredFs
