// SPDX-License-Identifier: GPL-2.0-only
// Host test of signature_patches against a copy of the code it changes, with
// RO's patch calls from test_support: installing, removing and installing
// again, and every call that can fail on the way.
#include "signature_patches.hpp"

#include <cassert>
#include <cstring>
#include <vector>

using namespace LayeredFs;

namespace {

constexpr u64 Text = 0x7100000000ull;
constexpr u64 ResidentEntry = 0x7200001234ull;
constexpr u64 Sites[3] = {0x2edd8, 0x2f2e0, 0x3191c};
constexpr u8 SiteCode[3][16] = {
    {0xa0, 0x02, 0x00, 0x36, 0xe8, 0xfb, 0x45, 0xb9,
     0x1f, 0x05, 0x00, 0x71, 0x41, 0x25, 0x00, 0x54},
    {0xfa, 0x34, 0x00, 0x36, 0xe0, 0x03, 0x11, 0x91,
     0x02, 0x25, 0x80, 0x52, 0xe1, 0x03, 0x1f, 0x2a},
    {0x09, 0xf9, 0xff, 0xb5, 0xe0, 0x03, 0x1f, 0x2a,
     0x68, 0x7e, 0x00, 0xa9, 0xc5, 0xff, 0xff, 0x17},
};
constexpr u8 ReaderCode[32] = {
    0x7f, 0x23, 0x03, 0xd5, 0xff, 0x03, 0x01, 0xd1,
    0xfd, 0x7b, 0x02, 0xa9, 0xf4, 0x4f, 0x03, 0xa9,
    0xfd, 0x83, 0x00, 0x91, 0x88, 0x1c, 0x00, 0x12,
    0x1f, 0x05, 0x00, 0x71, 0xa0, 0x01, 0x00, 0x54,
};
constexpr u32 Nop = 0xd503201f;
constexpr u32 Pacibsp = 0xd503237f;
// The padding the hook's spans use, after two functions.
constexpr u64 Gateway = 0x2dfd0;
constexpr u64 Spans[2] = {Gateway, NcaReaderContinuation};
constexpr Result Refused = 0x1234;

struct Record {
    u64 address;
    std::vector<u8> original;
};

std::vector<u8> text;
std::vector<u8> pristine;
std::vector<Record> records;
Service ro;
/// The install call that fails, counted from 0, and how many there were.
size_t fail_install_at = SIZE_MAX;
size_t installs = 0;
size_t stagings = 0;

u32 word(u64 offset) {
    u32 value = 0;
    std::memcpy(&value, text.data() + offset, sizeof(value));
    return value;
}

void reset() {
    text.assign(0x32000, 0xcc);
    for (size_t site = 0; site < 3; site++)
        std::memcpy(text.data() + Sites[site], SiteCode[site], 16);
    std::memcpy(text.data() + NcaReaderFunction, ReaderCode, 32);
    for (const u64 span : Spans) std::memset(text.data() + span, 0, 16);
    pristine = text;
    records.clear();
    fail_install_at = SIZE_MAX;
    installs = 0;
    stagings = 0;
}

Result install(u64 address, const void* expected, const void* replacement,
               size_t size, OuncehenCodePatch* out) {
    out->active = false;
    assert(size == 4 || size == 16);
    assert(address >= Text && address - Text + size <= text.size());
    if (installs++ == fail_install_at) return Refused;
    u8* bytes = text.data() + (address - Text);
    if (std::memcmp(bytes, expected, size)) return Refused;
    for (const Record& record : records) assert(record.address != address);
    records.push_back({address, std::vector<u8>(bytes, bytes + size)});
    std::memcpy(bytes, replacement, size);
    out->range.address = address;
    out->range.size = size;
    out->active = true;
    return 0;
}

bool spansStaged() {
    // The gateway builds its target in x16 (MOVZ, MOVK, MOVK) and jumps
    // there, reading nothing from FS's text; the continuation repeats the
    // reader's first instruction and goes on.
    const u64 target = (word(Gateway) >> 5 & 0xffff) |
                       static_cast<u64>(word(Gateway + 4) >> 5 & 0xffff) << 16 |
                       static_cast<u64>(word(Gateway + 8) >> 5 & 0xffff) << 32;
    return target == ResidentEntry &&
           (word(Gateway) & 0xffe0001f) == 0xd2800010 &&
           (word(Gateway + 4) & 0xffe0001f) == 0xf2a00010 &&
           (word(Gateway + 8) & 0xffe0001f) == 0xf2c00010 &&
           word(Gateway + 12) == 0xd61f0200 &&
           word(NcaReaderContinuation) == 0xd50324df &&
           word(NcaReaderContinuation + 4) == Pacibsp &&
           word(NcaReaderContinuation + 8) ==
               0x14000000 + (NcaReaderFunction + 4 -
                             (NcaReaderContinuation + 8)) / 4;
}

bool spansEmpty() {
    for (const u64 span : Spans) {
        if (std::memcmp(text.data() + span, pristine.data() + span, 16))
            return false;
    }
    return true;
}

/// True when all of FS's code but the hook's spans is as it was.
bool codeIsNative() {
    std::vector<u8> copy = text;
    for (const u64 span : Spans)
        std::memcpy(copy.data() + span, pristine.data() + span, 16);
    return copy == pristine;
}

bool patchesAreIn() {
    for (size_t site = 0; site < 3; site++) {
        if (word(Sites[site]) != Nop ||
            std::memcmp(text.data() + Sites[site] + 4, SiteCode[site] + 4, 12))
            return false;
    }
    // The entry branch reaches the gateway.
    const uint32_t branch = word(NcaReaderFunction);
    return branch >> 26 == 5 &&
           NcaReaderFunction + (branch & 0x3ffffff) * 4 == Gateway &&
           !std::memcmp(text.data() + NcaReaderFunction + 4, ReaderCode + 4,
                        28);
}

Result installAll(SignaturePatches* patches) {
    return installSignaturePatches(&ro, 1, Text, ResidentEntry, patches);
}

void testOnOffOn() {
    reset();
    SignaturePatches patches = {};
    assert(installAll(&patches) == 0);
    assert(patchesAreIn() && spansStaged());
    assert(patches.reader_entry.active && patches.site_count == 3);
    assert(installs == 6 && stagings == 2);
    // A second request while they are in is refused and changes nothing.
    assert(installAll(&patches) != 0);
    assert(patchesAreIn() && installs == 6);

    assert(removeSignaturePatches(&ro, &patches) == 0);
    assert(codeIsNative() && spansStaged());
    assert(!patches.reader_entry.active && patches.site_count == 0);
    // Removing again is not an error.
    assert(removeSignaturePatches(&ro, &patches) == 0);

    // The spans are used again, not staged again.
    assert(installAll(&patches) == 0);
    assert(patchesAreIn() && spansStaged());
    assert(installs == 10 && stagings == 2);
    assert(removeSignaturePatches(&ro, &patches) == 0);
    assert(codeIsNative());
}

void testOtherCode() {
    for (const u64 changed : {Sites[0] + 5, Sites[1], Sites[2] + 15,
                              NcaReaderFunction + 31}) {
        reset();
        text[changed] ^= 1;
        pristine = text;
        SignaturePatches patches = {};
        assert(installAll(&patches) != 0);
        assert(text == pristine && installs == 0 && records.empty());
    }
    // Padding that is not empty: nothing of the code is changed.
    reset();
    text[Gateway + 12] = 1;
    pristine = text;
    SignaturePatches patches = {};
    assert(installAll(&patches) != 0);
    assert(text == pristine && records.empty());
}

void testFailedCalls() {
    for (size_t failing = 0; failing < 6; failing++) {
        reset();
        fail_install_at = failing;
        SignaturePatches patches = {};
        assert(installAll(&patches) == Refused);
        assert(codeIsNative());
        assert(!patches.reader_entry.active && patches.site_count == 0);
        // Once the entry branch was tried a thread may be in the spans, so
        // they stay; before that they are taken back.
        if (failing == 5)
            assert(spansStaged() && patches.reader_span_count == 2);
        else
            assert(spansEmpty() && patches.reader_span_count == 0 &&
                   records.empty());

        fail_install_at = SIZE_MAX;
        assert(installAll(&patches) == 0);
        assert(patchesAreIn() && spansStaged());
    }
}

void testSetting() {
    assert(signatureSettingIsOn(SignatureSettingOn,
                                std::strlen(SignatureSettingOn)));
    assert(!signatureSettingIsOn(SignatureSettingOff,
                                 std::strlen(SignatureSettingOff)));
    assert(signatureSettingIsOn("on", 2));
    assert(signatureSettingIsOn("on\r\n", 4));
    assert(signatureSettingIsOn("on ", 3));
    assert(!signatureSettingIsOn("only", 4));
    assert(!signatureSettingIsOn("o", 1));
    assert(!signatureSettingIsOn("", 0));
    assert(!signatureSettingIsOn(nullptr, 2));
    assert(!signatureSettingIsOn("ON\n", 3));
}

} // namespace

Result ouncehenReadFsCode(Service* service, Handle, u64 address, void* out,
                          size_t size) {
    assert(service == &ro && address >= Text &&
           address - Text + size <= text.size());
    std::memcpy(out, text.data() + (address - Text), size);
    return 0;
}

Result ouncehenInstallFsCodePatch(Service* service, Handle, u64 address,
                                  const void* expected,
                                  const void* replacement, size_t size,
                                  OuncehenCodePatch* out) {
    assert(service == &ro);
    return install(address, expected, replacement, size, out);
}

Result ouncehenInstallFsStagingPatch(Service* service, Handle, u64 address,
                                     const void* expected,
                                     const void* replacement, size_t size,
                                     OuncehenCodePatch* out) {
    assert(service == &ro);
    const Result result = install(address, expected, replacement, size, out);
    if (!result) stagings++;
    return result;
}

Result ouncehenRemoveFsCodePatch(Service* service, OuncehenCodePatch* patch) {
    assert(service == &ro && patch && patch->active);
    for (size_t index = 0; index < records.size(); index++) {
        if (records[index].address != patch->range.address) continue;
        std::memcpy(text.data() + (patch->range.address - Text),
                    records[index].original.data(),
                    records[index].original.size());
        records.erase(records.begin() + index);
        patch->active = false;
        return 0;
    }
    return Refused;
}

int main() {
    testOnOffOn();
    testOtherCode();
    testFailedCalls();
    testSetting();
    return 0;
}
