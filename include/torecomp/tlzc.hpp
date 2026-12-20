// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "torecomp/gcm.hpp"  // torecomp::Error

namespace torecomp::tlzc {

constexpr std::size_t kBlockSize = 0x10000;  // uncompressed size of every block but the last

// True when `data` starts with a TLZC header.
bool is_tlzc(const std::uint8_t* data, std::size_t size);

// Layout (little endian): "TLZC", u32 version, u32 compressed size (header included), u32 uncompressed size, 8 zero
// bytes, 5 LZMA property bytes (lc/lp/pb, dictionary size), one u16 compressed size per 64 KiB block, then the blocks,
// each a raw LZMA stream. A block whose stored size is 0 or equals its uncompressed size is stored as is. Throws
// torecomp::Error on any inconsistency (sizes that do not add up, truncated data, a damaged LZMA stream).
std::vector<std::uint8_t> decompress(const std::uint8_t* data, std::size_t size);

}  // namespace torecomp::tlzc
