// SPDX-License-Identifier: GPL-2.0-only
#include "nca_reader.hpp"

#include <cassert>
#include <cstring>

using namespace LayeredFs;

namespace {

constexpr uint32_t NotSwitch2 = 0x234c02;
constexpr uint32_t NotAnNca = 0x2ee202;

uint8_t reader[8];
uint8_t* output_slot;
int storage, keys, key_source;
/// The result for content attributes 1, then for 0.
uint32_t results[2];
unsigned calls[2];

uint32_t create(void* output, void* storage_argument, void* keys_argument,
                void* key_source_argument, uint32_t attributes) {
    assert(storage_argument == &storage);
    assert(keys_argument == &keys);
    assert(key_source_argument == &key_source);
    assert((attributes & ~0xffu) == 0x5a00);
    const uint32_t kind = attributes & 0xff;
    assert(kind <= 1);
    calls[kind]++;
    const uint32_t result = results[kind ? 0 : 1];
    if (!result && output) *static_cast<uint8_t**>(output) = reader;
    return result;
}

uint32_t run(uint32_t attributes, uint32_t switch2, uint32_t switch1,
             bool with_output = true) {
    std::memset(reader, 0, sizeof(reader));
    output_slot = nullptr;
    results[0] = switch2;
    results[1] = switch1;
    calls[0] = calls[1] = 0;
    return createNcaReader(create, with_output ? &output_slot : nullptr,
                           &storage, &keys, &key_source, 0x5a00 | attributes);
}

void switch2ContentIsUntouched() {
    assert(run(1, 0, NotAnNca) == 0);
    assert(calls[1] == 1 && calls[0] == 0);
    assert(output_slot == reader && reader[3] == 0);
}

void switch1FormatIsReadAsSwitch2() {
    assert(run(1, NotSwitch2, 0) == 0);
    assert(calls[1] == 1 && calls[0] == 1);
    assert(output_slot == reader && reader[3] == 1);
    for (size_t index = 0; index < sizeof(reader); index++)
        assert(index == 3 || reader[index] == 0);
}

void firstErrorIsKept() {
    assert(run(1, NotSwitch2, NotAnNca) == NotSwitch2);
    assert(calls[1] == 1 && calls[0] == 1);
    assert(!output_slot);
}

void switch1ContentIsNotRetried() {
    assert(run(0, 0, 0) == 0);
    assert(calls[1] == 0 && calls[0] == 1);
    assert(reader[3] == 0);
    assert(run(0, 0, NotAnNca) == NotAnNca);
    assert(calls[1] == 0 && calls[0] == 1);
}

void missingOutputIsNotRetried() {
    assert(run(1, NotSwitch2, 0, false) == NotSwitch2);
    assert(calls[1] == 1 && calls[0] == 0);
}

} // namespace

int main() {
    switch2ContentIsUntouched();
    switch1FormatIsReadAsSwitch2();
    firstErrorIsKept();
    switch1ContentIsNotRetried();
    missingOutputIsNotRetried();
    return 0;
}
