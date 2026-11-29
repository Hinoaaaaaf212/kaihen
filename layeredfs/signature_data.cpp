// SPDX-License-Identifier: GPL-2.0-only
#include "signature_data.hpp"

#include "program_id.hpp"

namespace LayeredFs {
namespace {

constexpr char Hex[] = "0123456789abcdef";
constexpr char PathPrefix[] = "/kaihen/contents/";
constexpr char NamePrefix[] = "/signature_data.";
constexpr char NameSuffix[] = ".bin";
/// FS's open mode for reading and writing without growing the file.
constexpr uint32_t ReadWrite = 3;

size_t put(char* path, size_t position, const char* text) {
    for (size_t index = 0; text[index]; index++)
        path[position++] = text[index];
    return position;
}

size_t putId(char* path, size_t position, uint64_t id) {
    for (int shift = 60; shift >= 0; shift -= 4)
        path[position++] = Hex[(id >> shift) & 0xf];
    return position;
}

/// The file is in the game's folder and has the program's own ID in its
/// name: a game's programs each have their own block and main.npdm.
void formatPath(char* path, uint64_t program_id) {
    size_t position = put(path, 0, PathPrefix);
    position = putId(path, position, program_id & ~0xfffull);
    position = put(path, position, NamePrefix);
    position = putId(path, position, program_id);
    position = put(path, position, NameSuffix);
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

bool write(void* file, const CodeFsFileWriteMethods& writer, int64_t offset,
           const void* bytes, size_t size) {
    const CodeFsFileBuffer buffer = {const_cast<void*>(bytes), size};
    return !writer.write(file, offset, &buffer, size, 0);
}

SignatureDataStatus save(void* target, void* policy,
                         const CodeFsFileMethods& methods,
                         const CodeFsFileWriteMethods& writer,
                         const CodeFsFileBuffer* verification) {
    int64_t room = 0;
    int64_t policy_size = 0;
    if (methods.get_size(target, &room) ||
        methods.get_size(policy, &policy_size))
        return SignatureDataStatus::ReadFailed;
    if (room < static_cast<int64_t>(SignatureDataPolicyOffset))
        return SignatureDataStatus::TooSmall;
    uint8_t saved[4];
    if (!readExact(target, methods, SignatureDataPolicySizeOffset, saved,
                   sizeof(saved)))
        return SignatureDataStatus::ReadFailed;
    if (policy_size < 0x80 ||
        policy_size > static_cast<int64_t>(SignatureDataMaxPolicySize))
        return SignatureDataStatus::InvalidPolicy;
    if (room - static_cast<int64_t>(SignatureDataPolicyOffset) < policy_size)
        return SignatureDataStatus::TooSmall;
    if (saved[0] | saved[1] | saved[2] | saved[3]) {
        uint8_t block[CodeVerificationSize];
        if (!readExact(target, methods, 0, block, sizeof(block)))
            return SignatureDataStatus::ReadFailed;
        const auto* current = static_cast<const uint8_t*>(verification->data);
        uint8_t difference = 0;
        for (size_t index = 0; index < sizeof(block); index++)
            difference |= block[index] ^ current[index];
        if (!difference) return SignatureDataStatus::AlreadySaved;
        const uint8_t unset[4] = {};
        if (!write(target, writer, SignatureDataPolicySizeOffset, unset,
                   sizeof(unset)) ||
            writer.flush(target))
            return SignatureDataStatus::WriteFailed;
    }

    for (int64_t position = 0; position < policy_size;) {
        uint8_t bytes[0x100];
        size_t length = policy_size - position;
        if (length > sizeof(bytes)) length = sizeof(bytes);
        if (!readExact(policy, methods, position, bytes, length))
            return SignatureDataStatus::ReadFailed;
        if (!write(target, writer, SignatureDataPolicyOffset + position,
                   bytes, length))
            return SignatureDataStatus::WriteFailed;
        position += length;
    }
    if (!write(target, writer, 0, verification->data, CodeVerificationSize) ||
        writer.flush(target))
        return SignatureDataStatus::WriteFailed;
    const uint32_t size = static_cast<uint32_t>(policy_size);
    const uint8_t size_bytes[4] = {
        static_cast<uint8_t>(size), static_cast<uint8_t>(size >> 8),
        static_cast<uint8_t>(size >> 16), static_cast<uint8_t>(size >> 24),
    };
    if (!write(target, writer, SignatureDataPolicySizeOffset, size_bytes,
               sizeof(size_bytes)) ||
        writer.flush(target))
        return SignatureDataStatus::WriteFailed;
    return SignatureDataStatus::Saved;
}

} // namespace

SignatureDataStatus saveSignatureData(
    void* native_filesystem, void* sd_filesystem, uint64_t program_id,
    const CodeFsFileMethods& methods, const CodeFsFileWriteMethods& writer,
    const CodeFsFileBuffer* verification) {
    if (!native_filesystem || !sd_filesystem || !methods.open ||
        !methods.read || !methods.get_size || !methods.release ||
        !writer.write || !writer.flush || !verification ||
        !verification->data ||
        verification->capacity != CodeVerificationSize ||
        !isApplicationProgramId(program_id))
        return SignatureDataStatus::InvalidInput;

    char path[sizeof(PathPrefix) + 16 + sizeof(NamePrefix) + 16 +
              sizeof(NameSuffix)];
    formatPath(path, program_id);
    void* target = nullptr;
    CodeFsFileOutput output = {&target};
    if (methods.open(sd_filesystem, &output, path, ReadWrite) || !target) {
        if (target) methods.release(target);
        return SignatureDataStatus::NoFile;
    }
    void* policy = nullptr;
    CodeFsFileOutput policy_output = {&policy};
    SignatureDataStatus status = SignatureDataStatus::InvalidPolicy;
    if (!methods.open(native_filesystem, &policy_output, "/main.npdm", 1) &&
        policy)
        status = save(target, policy, methods, writer, verification);
    if (policy) methods.release(policy);
    methods.release(target);
    return status;
}

} // namespace LayeredFs
