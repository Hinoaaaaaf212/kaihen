// SPDX-License-Identifier: GPL-2.0-only
#include "nca_reader.hpp"

namespace LayeredFs {

uint32_t createNcaReader(NcaReaderCreate original, void* output,
                         void* storage, void* keys, void* key_source,
                         uint32_t attributes) {
    const uint32_t result = original(output, storage, keys, key_source,
                                     attributes);
    if (!result || (attributes & 0xff) != NcaSwitch2Attributes || !output)
        return result;
    if (original(output, storage, keys, key_source, attributes & ~0xffu))
        return result;
    auto* reader = *static_cast<uint8_t**>(output);
    if (reader) reader[NcaReaderPlatformOffset] = 1;
    return 0;
}

} // namespace LayeredFs
