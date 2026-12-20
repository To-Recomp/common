// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "torecomp/gcm.hpp"  // torecomp::Error

namespace torecomp::tldat {

struct Entry {
  std::uint64_t size = 0;             // uncompressed
  std::uint64_t compressed_size = 0;  // equals size when stored
  std::uint64_t offset = 0;           // in TLFILE.TLDAT
  std::uint32_t name_hash = 0;
  std::string extension;
};

// FILEHEADER.TOFHDB, the index of a TLFILE.TLDAT: a header of offsets and counts, then 40-byte file entries
// (u64 size, u64 compressed size, u64 offset, u32 name hash, char[10] extension, u8 extension length, pad). Files carry no
// names, only a hash. The header integers are 32 or 64 bits wide and big or little endian depending on the game and
// platform (PS3 Symphonia: 32-bit big endian); parse() tries the four layouts and keeps the one whose tables fit the file
// exactly. Throws torecomp::Error when none does.
class Header {
public:
  static Header parse(const std::vector<std::uint8_t>& bytes);

  bool big_endian() const { return big_endian_; }
  unsigned word_bits() const { return word_bits_; }
  const std::vector<Entry>& entries() const { return entries_; }

  // Reads entry `index` from the TLDAT at `path`, decompressing a TLZC file; `raw` returns the stored bytes.
  std::vector<std::uint8_t> read(const std::filesystem::path& tldat, std::size_t index, bool raw = false) const;

private:
  bool big_endian_ = false;
  unsigned word_bits_ = 32;
  std::vector<Entry> entries_;
};

// `<hash as 8 hex digits>.<extension>` (`.bin` without an extension).
std::string file_name(const Entry& e);

}  // namespace torecomp::tldat
