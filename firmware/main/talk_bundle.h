#pragma once

#include <cstring>
#include "reply_set.h"
#include "talk_core.h"

namespace nk::talk {

// NKTZ v1 directory layout, shared with tools/check_talk_pack.py.
inline constexpr size_t kBundleHeader = 16;
inline constexpr size_t kBundleEntry = 32;
inline constexpr size_t kBundleId = 20;

inline unsigned bundle_u16(const uint8_t *p)
{
    return p[0] | unsigned(p[1]) << 8;
}

inline uint32_t bundle_u32(const uint8_t *p)
{
    return bundle_u16(p) | uint32_t(bundle_u16(p + 2)) << 16;
}

struct BundlePack {
    const uint8_t *data = nullptr;
    uint32_t compressed = 0;
    uint32_t raw = 0;
    uint32_t crc = 0;
};

inline bool bundle_find(const uint8_t *data, size_t size, ReplySet set,
                        BundlePack &standard, BundlePack &preferred)
{
    if (size < kBundleHeader || std::memcmp(data, "NKTZ", 4) ||
        bundle_u16(data + 4) != 1 || bundle_u32(data + 8) != size) return false;
    const auto count = bundle_u16(data + 6);
    const size_t directory_size = count * kBundleEntry;
    size_t offset = kBundleHeader + directory_size;
    if (offset >= size || talk_crc32(data + kBundleHeader, directory_size) != bundle_u32(data + 12))
        return false;
    constexpr char standard_id[kBundleId] = "standard";
    constexpr char kansai_id[kBundleId] = "kansai";
    for (unsigned i = 0; i < count; ++i) {
        const auto *entry = data + kBundleHeader + i * kBundleEntry;
        const uint32_t compressed = bundle_u32(entry + 20);
        const uint32_t raw = bundle_u32(entry + 24);
        if (!compressed || compressed > size - offset || raw < TALK_PACK_HEADER_BYTES ||
            raw > TALK_PACK_HEADER_BYTES + 10000 * TALK_NODE_BYTES) return false;
        BundlePack pack{data + offset, compressed, raw, bundle_u32(entry + 28)};
        if (std::memcmp(entry, standard_id, kBundleId) == 0) {
            if (standard.data) return false;
            standard = pack;
        }
        if (set == ReplySet::Kansai && std::memcmp(entry, kansai_id, kBundleId) == 0) {
            if (preferred.data) return false;
            preferred = pack;
        }
        offset += compressed;
    }
    return offset == size && standard.data;
}

} // namespace nk::talk
