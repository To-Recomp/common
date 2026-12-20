// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

#include "torecomp/gcm.hpp"  // torecomp::Error

namespace torecomp::lzma {

// Decodes one raw LZMA stream (no 13-byte header) into exactly `out_size` bytes. `props` is the lc/lp/pb byte
// (lc + 9 * (lp + 5 * pb), 0x5d for the usual 3/0/2). The dictionary is the output itself, so a match may not reach
// before the start of `out`: each independently compressed block is decoded on its own. An end marker before
// `out_size`, input exhausted, a bad distance or a malformed range coder start throws torecomp::Error.
void decode_raw(std::uint8_t props, const std::uint8_t* in, std::size_t in_size, std::uint8_t* out, std::size_t out_size);

}  // namespace torecomp::lzma
