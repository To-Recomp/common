// SPDX-License-Identifier: GPL-3.0-or-later
#include "torecomp/afs2.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>

#include "torecomp/hostpath.hpp"

namespace torecomp::afs2 {

namespace {

std::uint64_t le(const std::uint8_t* p, unsigned n) {
  std::uint64_t v = 0;
  for (unsigned i = 0; i < n; ++i) v |= std::uint64_t(p[i]) << (8 * i);
  return v;
}

}  // namespace

Archive Archive::parse(const std::vector<std::uint8_t>& b, std::uint64_t file_size) {
  if (b.size() < 16 || std::memcmp(b.data(), "AFS2", 4) != 0) throw Error("not an AFS2 archive");
  const unsigned offset_size = b[5];
  const unsigned id_size = static_cast<unsigned>(le(&b[6], 2));
  const std::uint64_t count = le(&b[8], 4);
  const std::uint64_t alignment = le(&b[12], 4);
  if (offset_size != 2 && offset_size != 4 && offset_size != 8) throw Error("AFS2: unsupported offset size");
  if (id_size != 1 && id_size != 2 && id_size != 4) throw Error("AFS2: unsupported id size");
  if (alignment == 0 || alignment > (1u << 20) || (alignment & (alignment - 1))) throw Error("AFS2: bad alignment");
  if (count > (1u << 20)) throw Error("AFS2: too many entries");
  const std::uint64_t table_end = 16 + count * id_size + (count + 1) * offset_size;
  if (table_end > b.size() || table_end > file_size) throw Error("AFS2: tables out of range");

  Archive a;
  a.alignment_ = static_cast<std::uint32_t>(alignment);
  const std::uint8_t* ids = &b[16];
  const std::uint8_t* offs = ids + count * id_size;
  std::vector<std::uint64_t> raw(count + 1);
  for (std::uint64_t i = 0; i <= count; ++i) raw[i] = le(offs + i * offset_size, offset_size);
  for (std::uint64_t i = 0; i < count; ++i) {
    const std::uint64_t start = (raw[i] + alignment - 1) / alignment * alignment;
    if (raw[i + 1] < start || raw[i + 1] > file_size || start < table_end) throw Error("AFS2: entry out of range");
    a.entries_.push_back({static_cast<std::uint32_t>(le(ids + i * id_size, id_size)), start, raw[i + 1] - start});
  }
  return a;
}

Archive::Archive(const std::filesystem::path& path) {
  std::ifstream in(hostpath::long_path(path), std::ios::binary);
  if (!in) throw Error("cannot open " + path.string());
  in.seekg(0, std::ios::end);
  const std::uint64_t size = static_cast<std::uint64_t>(in.tellg());
  in.seekg(0);
  std::vector<std::uint8_t> head(16);
  if (!in.read(reinterpret_cast<char*>(head.data()), 16)) throw Error(path.string() + ": too small");
  // The tables are at most 16 + count * (id + offset) bytes; read what the header announces.
  const std::uint64_t count = le(&head[8], 4);
  const std::uint64_t need = std::min<std::uint64_t>(size, 16 + (count + 1) * 16);
  head.resize(static_cast<std::size_t>(need));
  in.seekg(0);
  in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
  *this = parse(head, size);
}

void Archive::extract(const std::filesystem::path& path, std::size_t index, const std::filesystem::path& dest) const {
  if (index >= entries_.size()) throw Error("AFS2: no such entry");
  const Entry& e = entries_[index];
  std::ifstream in(hostpath::long_path(path), std::ios::binary);
  if (!in) throw Error("cannot open " + path.string());
  std::filesystem::create_directories(hostpath::long_path(dest.parent_path()));
  std::ofstream out(hostpath::long_path(dest), std::ios::binary | std::ios::trunc);
  if (!out) throw Error("cannot create " + dest.string());
  in.seekg(static_cast<std::streamoff>(e.offset));
  std::vector<char> buf(1 << 20);
  std::uint64_t left = e.size;
  while (left) {
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(left, buf.size()));
    if (!in.read(buf.data(), static_cast<std::streamsize>(n))) throw Error(path.string() + ": read error");
    out.write(buf.data(), static_cast<std::streamsize>(n));
    left -= n;
  }
  out.close();
  if (!out) throw Error("write error on " + dest.string());
}

}  // namespace torecomp::afs2
