// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "torecomp/gcm.hpp"  // torecomp::Error

namespace torecomp::afs2 {

struct Entry {
  std::uint32_t id = 0;      // cue id stored in the archive
  std::uint64_t offset = 0;  // file offset of the data (aligned)
  std::uint64_t size = 0;
};

// CRI "AFS2" archive (`.awb`): header, `count` ids, `count + 1` offsets, data aligned to `alignment`.
// Parsing is bounds-checked against the file size; a malformed archive throws torecomp::Error.
class Archive {
public:
  explicit Archive(const std::filesystem::path& path);
  static Archive parse(const std::vector<std::uint8_t>& header_and_more, std::uint64_t file_size);

  std::uint32_t alignment() const { return alignment_; }
  const std::vector<Entry>& entries() const { return entries_; }

  // Writes entry `index` of the file at `path` to `dest`.
  void extract(const std::filesystem::path& path, std::size_t index, const std::filesystem::path& dest) const;

private:
  Archive() = default;
  std::uint32_t alignment_ = 0;
  std::vector<Entry> entries_;
};

}  // namespace torecomp::afs2
