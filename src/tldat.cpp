// SPDX-License-Identifier: GPL-3.0-or-later
#include "torecomp/tldat.hpp"

#include <cstdio>
#include <cstring>
#include <fstream>

#include "torecomp/tlzc.hpp"

namespace torecomp::tldat {

namespace {

constexpr std::size_t kEntry = 40;

struct Reader {
  const std::vector<std::uint8_t>& b;
  bool big;
  bool ok(std::uint64_t at, std::uint64_t n) const { return at <= b.size() && n <= b.size() - at; }
  std::uint64_t u(std::uint64_t at, unsigned bytes) const {
    std::uint64_t v = 0;
    for (unsigned i = 0; i < bytes; ++i) {
      const std::uint64_t byte = b[at + (big ? i : bytes - 1 - i)];
      v = (v << 8) | byte;
    }
    return v;
  }
};

// `tidy` reports whether the tables are laid out the way the games do: hash table right after the header, file table right
// after it and ending the file. A wrong width or byte order can still pass the bounds checks; it does not come out tidy.
bool try_layout(const std::vector<std::uint8_t>& bytes, bool big, unsigned word_bits, std::vector<Entry>& out, bool& tidy) {
  const Reader r{bytes, big};
  const unsigned w = word_bits / 8;
  const std::uint64_t header = 8 + 8 * w;
  if (!r.ok(0, header)) return false;
  const std::uint64_t ofs_hashes = r.u(8, w), n_hashes = r.u(8 + w, w), ofs_files = r.u(8 + 4 * w, w), n_files = r.u(8 + 5 * w, w);
  // Offsets are relative to the field that holds them.
  const std::uint64_t hashes_at = 8 + ofs_hashes, files_at = 8 + 4 * w + ofs_files;
  if (n_files > bytes.size() / kEntry || n_hashes > bytes.size() / 8) return false;
  if (!r.ok(files_at, n_files * kEntry) || !r.ok(hashes_at, n_hashes * 8)) return false;  // a few files can share a hash, so the counts may differ
  std::vector<Entry> entries;
  entries.reserve(static_cast<std::size_t>(n_files));
  for (std::uint64_t i = 0; i < n_files; ++i) {
    const std::uint64_t at = files_at + i * kEntry;
    Entry e;
    e.size = r.u(at, 8);
    e.compressed_size = r.u(at + 8, 8);
    e.offset = r.u(at + 16, 8);
    e.name_hash = static_cast<std::uint32_t>(r.u(at + 24, 4));
    const unsigned len = bytes[at + 38];
    if (len > 10 || e.compressed_size > e.size * 2 + 0x1000 || e.offset > (1ull << 40)) return false;
    for (unsigned k = 0; k < len; ++k) {
      const char c = static_cast<char>(bytes[at + 28 + k]);
      if (c == 0) break;
      e.extension.push_back(c);
    }
    entries.push_back(std::move(e));
  }
  tidy = hashes_at == header && files_at == hashes_at + n_hashes * 8 && files_at + n_files * kEntry == bytes.size();
  out = std::move(entries);
  return true;
}

}  // namespace

Header Header::parse(const std::vector<std::uint8_t>& bytes) {
  Header h;
  bool found = false;
  for (const bool big : {true, false}) {
    for (const unsigned bits : {32u, 64u}) {
      std::vector<Entry> entries;
      bool tidy = false;
      if (!try_layout(bytes, big, bits, entries, tidy)) continue;
      if (found && !tidy) continue;
      h.big_endian_ = big;
      h.word_bits_ = bits;
      h.entries_ = std::move(entries);
      found = true;
      if (tidy) return h;
    }
  }
  if (!found) throw Error("tldat: not a FILEHEADER.TOFHDB (no 32/64-bit, big/little endian layout fits the file)");
  return h;
}

std::vector<std::uint8_t> Header::read(const std::filesystem::path& tldat, std::size_t index, bool raw) const {
  if (index >= entries_.size()) throw Error("tldat: entry index out of range");
  const Entry& e = entries_[index];
  std::ifstream in(tldat, std::ios::binary);
  if (!in) throw Error("tldat: cannot open " + tldat.string());
  in.seekg(0, std::ios::end);
  const std::uint64_t file_size = static_cast<std::uint64_t>(in.tellg());
  if (e.offset > file_size || e.compressed_size > file_size - e.offset) throw Error("tldat: entry lies outside the archive");
  std::vector<std::uint8_t> data(static_cast<std::size_t>(e.compressed_size));
  in.seekg(static_cast<std::streamoff>(e.offset));
  in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
  if (!in && !data.empty()) throw Error("tldat: short read");
  if (raw || !tlzc::is_tlzc(data.data(), data.size())) return data;
  std::vector<std::uint8_t> out = tlzc::decompress(data.data(), data.size());
  if (out.size() != e.size) throw Error("tldat: decompressed size differs from the index");
  return out;
}

std::string file_name(const Entry& e) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "%08x", e.name_hash);
  return std::string(buf) + "." + (e.extension.empty() ? "bin" : e.extension);
}

}  // namespace torecomp::tldat
