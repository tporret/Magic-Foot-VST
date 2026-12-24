#pragma once

#include "Ub99Bank.h"

#include <vector>

namespace spxTest
{
inline void raw(Ub99Bank::Patch& patch, int offset, unsigned value, int width = 1)
{
    for (int i = width - 1; i >= 0; --i)
    {
        patch.data[static_cast<std::size_t>(32 + offset + i)] = static_cast<std::uint8_t>(value & 127);
        value >>= 7;
    }
}

inline Ub99Bank::Patch symphonicPatch()
{
    Ub99Bank::Patch patch;
    patch.effectKind = patch.data[1] = 0x14;
    raw(patch, 0x10, 799, 2);
    raw(patch, 0x12, 100, 2);
    raw(patch, 0x14, 4321, 2);
    raw(patch, 0x16, 1);
    raw(patch, 0x1e, 103);
    raw(patch, 0x1f, 48);
    raw(patch, 0x20, 76);
    raw(patch, 0x21, 0);
    raw(patch, 0x22, 40);
    raw(patch, 0x24, 100);
    raw(patch, 0x25, 24);
    raw(patch, 0x28, 73);
    return patch;
}

inline Ub99Bank::Patch combinedPatch(bool serial)
{
    Ub99Bank::Patch patch;
    patch.effectKind = patch.data[1] = serial ? 0x2b : 0x2a;
    raw(patch, 0, 49, 2);
    raw(patch, 2, 100, 2);
    raw(patch, 0x10, 1000, 2);
    raw(patch, 0x12, 1500, 2);
    raw(patch, 0x14, 2000, 2);
    raw(patch, 0x1e, 9);
    raw(patch, 0x20, 101);
    raw(patch, 0x21, 50);
    raw(patch, 0x28, 100);
    raw(patch, 0x29, 17);
    raw(patch, 0x2a, 5);
    raw(patch, 0x2b, 7);
    raw(patch, 0x2c, 85);
    return patch;
}

inline void message(std::vector<std::uint8_t>& bytes, int command, int block, int index,
                    const std::uint8_t* data = nullptr, std::size_t size = 0)
{
    const std::uint8_t header[] { 0xf0, 0x43, 0x7d, 0x30, 0x55, 0x42, 0x39, 0x39 };
    bytes.insert(bytes.end(), std::begin(header), std::end(header));
    const auto start = bytes.size();
    bytes.insert(bytes.end(), { static_cast<std::uint8_t>(size >> 7), static_cast<std::uint8_t>(size & 127),
        static_cast<std::uint8_t>(command), static_cast<std::uint8_t>(block), static_cast<std::uint8_t>(index) });
    if (size > 0) bytes.insert(bytes.end(), data, data + size);
    unsigned sum = 0;
    for (auto i = start; i < bytes.size(); ++i) sum += bytes[i];
    bytes.push_back(static_cast<std::uint8_t>((128 - (sum & 127)) & 127));
    bytes.push_back(0xf7);
}

inline std::vector<std::uint8_t> dump(const Ub99Bank::Patch& patch)
{
    std::vector<std::uint8_t> bytes;
    message(bytes, 0x30, 1, 7);
    message(bytes, 0x20, 0, 0, patch.data.data(), 32);
    message(bytes, 0x20, 1, 0, patch.data.data() + 32, 127);
    message(bytes, 0x30, 0x11, 7);
    return bytes;
}
}
