// SPDX-License-Identifier: GPL-2.0-only
#include "code_verification.hpp"

#include <cassert>
#include <cstring>
#include <vector>

using namespace LayeredFs;

namespace {

struct FakeFile {
    std::vector<uint8_t> bytes;
    size_t max_read;
    uint32_t size_result;
    size_t fail_read_at;
    size_t reads;
    bool released;
};

FakeFile file = {};
uint32_t open_result = 0;
const char* opened_path = nullptr;
int sd_filesystem = 0;

uint32_t openFile(void* filesystem, CodeFsFileOutput* out, const char* path,
                  uint32_t mode) {
    assert(filesystem == &sd_filesystem);
    assert(mode == 1);
    assert(std::strcmp(path, opened_path) == 0);
    if (!open_result) *out->value = &file;
    return open_result;
}

uint32_t readFile(void* object, uint64_t* out_count, int64_t offset,
                  const CodeFsFileBuffer* buffer, int64_t size,
                  uint32_t option) {
    assert(object == &file);
    assert(option == 0);
    assert(size >= 0 && static_cast<uint64_t>(size) <= buffer->capacity);
    if (file.reads++ == file.fail_read_at) return 0x1234;
    if (offset >= static_cast<int64_t>(file.bytes.size())) {
        *out_count = 0;
        return 0;
    }
    size_t available = file.bytes.size() - offset;
    if (available > static_cast<size_t>(size)) available = size;
    if (available > file.max_read) available = file.max_read;
    std::memcpy(buffer->data, file.bytes.data() + offset, available);
    *out_count = available;
    return 0;
}

uint32_t getSize(void* object, int64_t* out_size) {
    assert(object == &file);
    if (!file.size_result) *out_size = file.bytes.size();
    return file.size_result;
}

void releaseFile(void* object) {
    assert(object == &file);
    assert(!file.released);
    file.released = true;
}

const CodeFsFileMethods methods = {openFile, readFile, getSize, releaseFile};

/// A record: the hash of a changed header, then the original block, whose
/// bytes are all `fill` except its own hash, which is all `fill + 1`.
void addRecord(uint8_t changed_hash, uint8_t fill) {
    file.bytes.insert(file.bytes.end(), CodeVerificationHashSize,
                      changed_hash);
    std::vector<uint8_t> block(CodeVerificationSize, fill);
    std::memset(block.data() + CodeVerificationHashOffset, fill + 1,
                CodeVerificationHashSize);
    file.bytes.insert(file.bytes.end(), block.begin(), block.end());
}

void resetFile() {
    file = {};
    file.max_read = SIZE_MAX;
    file.fail_read_at = SIZE_MAX;
    open_result = 0;
    opened_path = "/kaihen/contents/0100000000010000/code_verification.bin";
}

/// The block FS made for a header whose hash is all `hash`.
struct Block {
    uint8_t bytes[CodeVerificationSize];
    CodeFsFileBuffer buffer;

    explicit Block(uint8_t hash) : buffer{bytes, sizeof(bytes)} {
        std::memset(bytes, 0xee, sizeof(bytes));
        std::memset(bytes + CodeVerificationHashOffset, hash,
                    CodeVerificationHashSize);
    }
    /// True when the block is the record's that addRecord made with `fill`.
    bool isRecord(uint8_t fill) const {
        for (size_t index = 0; index < sizeof(bytes); index++) {
            const bool in_hash = index >= CodeVerificationHashOffset &&
                index < CodeVerificationHashOffset + CodeVerificationHashSize;
            if (bytes[index] != (in_hash ? fill + 1 : fill)) return false;
        }
        return true;
    }
    bool untouched(uint8_t hash) const {
        const Block fresh(hash);
        return std::memcmp(bytes, fresh.bytes, sizeof(bytes)) == 0;
    }
};

CodeVerificationStatus replace(uint64_t program_id, Block& block) {
    return replaceCodeVerification(&sd_filesystem, program_id, methods,
                                   &block.buffer);
}

const uint64_t Game = 0x0100000000010000ull;

} // namespace

int main() {
    // The record for the header FS hashed replaces the block.
    resetFile();
    addRecord(0x11, 0x40);
    addRecord(0x22, 0x50);
    {
        Block block(0x22);
        assert(replace(Game, block) == CodeVerificationStatus::Replaced);
        assert(block.isRecord(0x50) && file.released);
    }

    // Short reads are continued.
    resetFile();
    addRecord(0x11, 0x40);
    file.max_read = 7;
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::Replaced);
        assert(block.isRecord(0x40) && file.released);
    }

    // Another program of the game reads the game's folder. So does a
    // Switch 2 game.
    resetFile();
    addRecord(0x11, 0x40);
    {
        Block block(0x11);
        assert(replace(Game + 2, block) == CodeVerificationStatus::Replaced);
    }
    resetFile();
    opened_path = "/kaihen/contents/0400486024dec000/code_verification.bin";
    addRecord(0x11, 0x40);
    {
        Block block(0x11);
        assert(replace(0x0400486024dec001ull, block) ==
               CodeVerificationStatus::Replaced);
    }

    // Any other header, such as an unchanged update's, keeps FS's block.
    resetFile();
    addRecord(0x11, 0x40);
    {
        Block block(0x33);
        assert(replace(Game, block) == CodeVerificationStatus::NoRecord);
        assert(block.untouched(0x33) && file.released);
    }

    // No file.
    resetFile();
    open_result = 0x202;
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::NoFile);
        assert(block.untouched(0x11) && !file.released);
    }

    // A file that is not whole records, is empty, or has too many.
    resetFile();
    addRecord(0x11, 0x40);
    file.bytes.push_back(0);
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::InvalidFile);
        assert(block.untouched(0x11) && file.released);
    }
    resetFile();
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::InvalidFile);
        assert(file.released);
    }
    resetFile();
    for (size_t index = 0; index <= CodeVerificationMaxRecords; index++)
        addRecord(0x11, 0x40);
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::InvalidFile);
        assert(block.untouched(0x11) && file.released);
    }

    // A failed read of the matching record leaves FS's block whole.
    resetFile();
    addRecord(0x11, 0x40);
    file.fail_read_at = 1;
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::ReadFailed);
        assert(block.untouched(0x11) && file.released);
    }
    resetFile();
    addRecord(0x11, 0x40);
    file.size_result = 0x1234;
    {
        Block block(0x11);
        assert(replace(Game, block) == CodeVerificationStatus::ReadFailed);
        assert(block.untouched(0x11) && file.released);
    }

    // Only a game's block of the expected size is considered.
    resetFile();
    addRecord(0x11, 0x40);
    {
        Block block(0x11);
        assert(replace(0x010000000000100dull, block) ==
               CodeVerificationStatus::InvalidInput);
        block.buffer.capacity = 0x124;
        assert(replace(Game, block) == CodeVerificationStatus::InvalidInput);
        assert(replaceCodeVerification(&sd_filesystem, Game, methods,
                                       nullptr) ==
               CodeVerificationStatus::InvalidInput);
        block.buffer.capacity = sizeof(block.bytes);
        assert(replaceCodeVerification(nullptr, Game, methods,
                                       &block.buffer) ==
               CodeVerificationStatus::InvalidInput);
        assert(block.untouched(0x11) && !file.released);
    }
    return 0;
}
