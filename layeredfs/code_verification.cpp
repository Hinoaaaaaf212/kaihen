// SPDX-License-Identifier: GPL-2.0-only
#include "code_verification.hpp"

#include "program_id.hpp"

namespace LayeredFs {
namespace {

constexpr char Hex[] = "0123456789abcdef";
constexpr char PathPrefix[] = "/kaihen/contents/";
constexpr char PathSuffix[] = "/code_verification.bin";

/// The file is in the game's folder, named as formatLoosePath in
/// codefs_mount.cpp names it.
void formatPath(char* path, uint64_t program_id) {
    const uint64_t folder_id = program_id & ~0xfffull;
    size_t position = 0;
    for (size_t index = 0; PathPrefix[index]; index++)
        path[position++] = PathPrefix[index];
    for (int shift = 60; shift >= 0; shift -= 4)
        path[position++] = Hex[(folder_id >> shift) & 0xf];
    for (size_t index = 0; PathSuffix[index]; index++)
        path[position++] = PathSuffix[index];
    path[position] = '\0';
}

bool readExact(void* file, const CodeFsFileMethods& methods, int64_t offset,
               uint8_t* bytes, size_t size) {
    size_t consumed = 0;
    while (consumed < size) {
        const CodeFsFileBuffer buffer = {bytes + consumed, size - consumed};
        uint64_t actual = 0;
        if (methods.read(file, &actual, offset + consumed, &buffer,
                         size - consumed, 0) ||
            actual == 0 || actual > size - consumed)
            return false;
        consumed += actual;
    }
    return true;
}

bool sameHash(const uint8_t* left, const uint8_t* right) {
    uint8_t difference = 0;
    for (size_t index = 0; index < CodeVerificationHashSize; index++)
        difference |= left[index] ^ right[index];
    return difference == 0;
}

} // namespace

CodeVerificationStatus replaceCodeVerification(
    void* sd_filesystem, uint64_t program_id,
    const CodeFsFileMethods& methods, const CodeFsFileBuffer* verification) {
    if (!sd_filesystem || !methods.open || !methods.read ||
        !methods.get_size || !methods.release || !verification ||
        !verification->data || verification->capacity != CodeVerificationSize ||
        !isApplicationProgramId(program_id))
        return CodeVerificationStatus::InvalidInput;

    char path[sizeof(PathPrefix) + 16 + sizeof(PathSuffix)];
    formatPath(path, program_id);
    void* file = nullptr;
    CodeFsFileOutput output = {&file};
    const uint32_t open_result = methods.open(sd_filesystem, &output, path, 1);
    if (open_result || !file) {
        if (file) methods.release(file);
        return CodeVerificationStatus::NoFile;
    }

    CodeVerificationStatus status = CodeVerificationStatus::InvalidFile;
    int64_t file_size = 0;
    if (methods.get_size(file, &file_size)) {
        status = CodeVerificationStatus::ReadFailed;
    } else if (file_size > 0 &&
               file_size % CodeVerificationRecordSize == 0 &&
               file_size / CodeVerificationRecordSize <=
                   CodeVerificationMaxRecords) {
        auto* block = static_cast<uint8_t*>(verification->data);
        const size_t count = file_size / CodeVerificationRecordSize;
        status = CodeVerificationStatus::NoRecord;
        for (size_t index = 0; index < count; index++) {
            const int64_t offset = index * CodeVerificationRecordSize;
            uint8_t hash[CodeVerificationHashSize];
            if (!readExact(file, methods, offset, hash, sizeof(hash))) {
                status = CodeVerificationStatus::ReadFailed;
                break;
            }
            if (!sameHash(hash, block + CodeVerificationHashOffset)) continue;

            // Read the whole block before changing any of FS's.
            uint8_t original[CodeVerificationSize];
            if (!readExact(file, methods, offset + CodeVerificationHashSize,
                           original, sizeof(original))) {
                status = CodeVerificationStatus::ReadFailed;
                break;
            }
            // The resident does not link libc's memcpy.
            volatile uint8_t* destination = block;
            for (size_t position = 0; position < sizeof(original); position++)
                destination[position] = original[position];
            status = CodeVerificationStatus::Replaced;
            break;
        }
    }
    methods.release(file);
    return status;
}

} // namespace LayeredFs
