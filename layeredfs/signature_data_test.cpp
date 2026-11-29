// SPDX-License-Identifier: GPL-2.0-only
#include "signature_data.hpp"

#include <cassert>
#include <cstring>
#include <vector>

using namespace LayeredFs;

namespace {

struct FakeFile {
    std::vector<uint8_t> bytes;
    bool open;
    bool writable;
    unsigned flushes;
};

FakeFile target = {};
FakeFile policy = {};
bool target_exists = true;
int native_filesystem = 0;
int sd_filesystem = 0;
size_t max_read = SIZE_MAX;
/// The write that fails, counted from 0.
size_t fail_write_at = SIZE_MAX;
size_t writes = 0;
/// What the file held when the size field was written.
std::vector<uint8_t> before_size_field;
unsigned flushes_before_size_field = 0;
const char* target_path = nullptr;

uint32_t openFile(void* filesystem, CodeFsFileOutput* out, const char* path,
                  uint32_t mode) {
    if (filesystem == &native_filesystem) {
        assert(mode == 1 && std::strcmp(path, "/main.npdm") == 0);
        policy.open = true;
        *out->value = &policy;
        return 0;
    }
    assert(filesystem == &sd_filesystem && mode == 3);
    assert(std::strcmp(path, target_path) == 0);
    if (!target_exists) return 0x202;
    target.open = true;
    target.writable = true;
    *out->value = &target;
    return 0;
}

uint32_t readFile(void* object, uint64_t* out_count, int64_t offset,
                  const CodeFsFileBuffer* buffer, int64_t size, uint32_t) {
    auto* file = static_cast<FakeFile*>(object);
    assert(file->open && offset >= 0 && size >= 0 &&
           static_cast<uint64_t>(size) <= buffer->capacity);
    size_t available = static_cast<size_t>(offset) < file->bytes.size()
        ? file->bytes.size() - offset : 0;
    if (available > static_cast<size_t>(size)) available = size;
    if (available > max_read) available = max_read;
    std::memcpy(buffer->data, file->bytes.data() + offset, available);
    *out_count = available;
    return 0;
}

uint32_t getSize(void* object, int64_t* out_size) {
    *out_size = static_cast<FakeFile*>(object)->bytes.size();
    return 0;
}

void releaseFile(void* object) {
    auto* file = static_cast<FakeFile*>(object);
    assert(file->open);
    file->open = false;
}

uint32_t writeFile(void* object, int64_t offset,
                   const CodeFsFileBuffer* buffer, int64_t size,
                   uint32_t option) {
    assert(object == &target && target.open && target.writable);
    assert(option == 0 && offset >= 0 && size > 0);
    assert(static_cast<uint64_t>(size) <= buffer->capacity);
    // FS would refuse a write that grows a file opened without append.
    assert(static_cast<size_t>(offset + size) <= target.bytes.size());
    if (writes++ == fail_write_at) return 0x1234;
    if (offset == static_cast<int64_t>(SignatureDataPolicySizeOffset)) {
        before_size_field = target.bytes;
        flushes_before_size_field = target.flushes;
    }
    std::memcpy(target.bytes.data() + offset, buffer->data, size);
    return 0;
}

uint32_t flushFile(void* object) {
    assert(object == &target && target.open);
    target.flushes++;
    return 0;
}

const CodeFsFileMethods methods = {openFile, readFile, getSize, releaseFile};
const CodeFsFileWriteMethods writer = {writeFile, flushFile};
const uint64_t Game = 0x0100000000010000ull;

uint8_t block[CodeVerificationSize];
const CodeFsFileBuffer verification = {block, sizeof(block)};

void reset(size_t room, size_t policy_size) {
    target = {};
    policy = {};
    target.bytes.assign(room, 0);
    policy.bytes.resize(policy_size);
    for (size_t index = 0; index < policy_size; index++)
        policy.bytes[index] = static_cast<uint8_t>(index * 7 + 1);
    std::memset(block, 0xb1, sizeof(block));
    target_exists = true;
    max_read = SIZE_MAX;
    fail_write_at = SIZE_MAX;
    writes = 0;
    before_size_field.clear();
    flushes_before_size_field = 0;
    target_path = "/kaihen/contents/0100000000010000/"
                  "signature_data.0100000000010000.bin";
}

SignatureDataStatus save(uint64_t program_id = Game) {
    const SignatureDataStatus status = saveSignatureData(
        &native_filesystem, &sd_filesystem, program_id, methods, writer,
        &verification);
    assert(!target.open && !policy.open);
    return status;
}

uint32_t sizeField() {
    uint32_t size = 0;
    std::memcpy(&size, target.bytes.data() + SignatureDataPolicySizeOffset, 4);
    return size;
}

} // namespace

int main() {
    // The block, the size and main.npdm go into the file as it is.
    reset(0x2000, 0x345);
    assert(save() == SignatureDataStatus::Saved);
    assert(target.bytes.size() == 0x2000);
    assert(std::memcmp(target.bytes.data(), block, sizeof(block)) == 0);
    assert(sizeField() == 0x345);
    assert(std::memcmp(target.bytes.data() + SignatureDataPolicyOffset,
                       policy.bytes.data(), 0x345) == 0);
    for (size_t index = SignatureDataPolicyOffset + 0x345;
         index < target.bytes.size(); index++)
        assert(target.bytes[index] == 0);
    // The size field went in last, after everything else was flushed.
    assert(flushes_before_size_field == 1 && target.flushes == 2);
    assert(std::memcmp(before_size_field.data(), block, sizeof(block)) == 0);
    assert(std::memcmp(before_size_field.data() + SignatureDataPolicyOffset,
                       policy.bytes.data(), 0x345) == 0);

    // A filled file is left alone while FS's block is the same.
    const std::vector<uint8_t> filled = target.bytes;
    writes = 0;
    assert(save() == SignatureDataStatus::AlreadySaved);
    assert(writes == 0 && target.bytes == filled);

    // After an update FS's block differs. If the size field cannot be
    // cleared the file stays as it was; otherwise it is filled again.
    block[0x17] ^= 1;
    policy.bytes[3] ^= 0xff;
    fail_write_at = 0;
    assert(save() == SignatureDataStatus::WriteFailed);
    assert(target.bytes == filled);
    fail_write_at = SIZE_MAX;
    writes = 0;
    target.flushes = 0;
    assert(save() == SignatureDataStatus::Saved);
    assert(std::memcmp(target.bytes.data(), block, sizeof(block)) == 0);
    assert(sizeField() == 0x345);
    assert(std::memcmp(target.bytes.data() + SignatureDataPolicyOffset,
                       policy.bytes.data(), 0x345) == 0);
    assert(target.flushes == 3);
    // A write that fails while it is filled again leaves it unfilled.
    block[0x17] ^= 1;
    fail_write_at = writes + 1;
    assert(save() == SignatureDataStatus::WriteFailed);
    assert(sizeField() == 0);

    // Short reads are continued, and a file of exactly the size is enough.
    reset(SignatureDataPolicyOffset + 0x345, 0x345);
    max_read = 5;
    assert(save() == SignatureDataStatus::Saved);
    assert(std::memcmp(target.bytes.data() + SignatureDataPolicyOffset,
                       policy.bytes.data(), 0x345) == 0);

    // Another program of the game has its own file in the game's folder;
    // so does a Switch 2 game's.
    reset(0x2000, 0x100);
    target_path = "/kaihen/contents/0100000000010000/"
                  "signature_data.0100000000010001.bin";
    assert(save(Game + 1) == SignatureDataStatus::Saved);
    reset(0x2000, 0x100);
    target_path = "/kaihen/contents/0400486024dec000/"
                  "signature_data.0400486024dec001.bin";
    assert(save(0x0400486024dec001ull) == SignatureDataStatus::Saved);

    // No file: nothing is made.
    reset(0x2000, 0x100);
    target_exists = false;
    assert(save() == SignatureDataStatus::NoFile);
    assert(writes == 0);

    // A file that cannot hold the data is not written.
    reset(SignatureDataPolicyOffset + 0x344, 0x345);
    assert(save() == SignatureDataStatus::TooSmall);
    assert(writes == 0);
    reset(SignatureDataPolicyOffset - 1, 0x345);
    assert(save() == SignatureDataStatus::TooSmall);
    assert(writes == 0);

    // A main.npdm of no sensible size.
    reset(0x8000, 0x7f);
    assert(save() == SignatureDataStatus::InvalidPolicy);
    reset(0x8000, SignatureDataMaxPolicySize + 1);
    assert(save() == SignatureDataStatus::InvalidPolicy);
    assert(writes == 0);

    // A failed write leaves the size field zero, so the next start retries.
    for (size_t failing = 0; failing < 5; failing++) {
        reset(0x2000, 0x345);
        fail_write_at = failing;
        assert(save() == SignatureDataStatus::WriteFailed);
        assert(sizeField() == 0);
    }
    reset(0x2000, 0x345);
    fail_write_at = 5;
    assert(save() == SignatureDataStatus::WriteFailed);

    // A system program, or a block of another size.
    reset(0x2000, 0x100);
    assert(save(0x010000000000100dull) == SignatureDataStatus::InvalidInput);
    const CodeFsFileBuffer other = {block, sizeof(block) - 1};
    assert(saveSignatureData(&native_filesystem, &sd_filesystem, Game,
                             methods, writer, &other) ==
           SignatureDataStatus::InvalidInput);
    assert(writes == 0);
    return 0;
}
