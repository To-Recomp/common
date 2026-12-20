// SPDX-License-Identifier: GPL-3.0-or-later
#include "torecomp/tlzc.hpp"

#include <cstring>

#include "torecomp/lzma.hpp"

namespace torecomp::tlzc {

namespace {
constexpr std::size_t kHeader = 0x1d;  // 0x18 fixed fields + 5 property bytes
constexpr std::uint64_t kMaxSize = 1ull << 32;

std::uint32_t le32(const std::uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<std::uint32_t>(p[3]) << 24); }
}  // namespace

bool is_tlzc(const std::uint8_t* data, std::size_t size) { return size >= 4 && std::memcmp(data, "TLZC", 4) == 0; }

std::vector<std::uint8_t> decompress(const std::uint8_t* data, std::size_t size) {
  if (size < kHeader || !is_tlzc(data, size)) throw Error("tlzc: not a TLZC stream");
  const std::uint64_t compressed = le32(data + 8), total = le32(data + 12);
  if (compressed > size) throw Error("tlzc: the header claims more data than is present");
  if (total > kMaxSize) throw Error("tlzc: implausible uncompressed size");
  const std::uint8_t props = data[0x18];
  const std::uint64_t blocks = (total + kBlockSize - 1) / kBlockSize;
  if (kHeader + blocks * 2 > compressed) throw Error("tlzc: block table runs past the data");

  std::vector<std::uint8_t> out(static_cast<std::size_t>(total));
  std::uint64_t at = kHeader + blocks * 2;
  for (std::uint64_t b = 0; b < blocks; ++b) {
    std::size_t csize = data[kHeader + b * 2] | (data[kHeader + b * 2 + 1] << 8);
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(kBlockSize, total - b * kBlockSize));
    if (csize == 0) csize = want;  // the u16 cannot hold a stored 64 KiB block, nor a stored tail: 0 means "stored"
    if (at + csize > compressed) throw Error("tlzc: block " + std::to_string(b) + " runs past the data");
    std::uint8_t* dst = out.data() + b * kBlockSize;
    if (csize == want) {
      std::memcpy(dst, data + at, want);
    } else {
      lzma::decode_raw(props, data + at, csize, dst, want);
    }
    at += csize;
  }
  if (at != compressed) throw Error("tlzc: block sizes do not add up to the compressed size");
  return out;
}

}  // namespace torecomp::tlzc
