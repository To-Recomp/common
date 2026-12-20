// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "torecomp/gcm.hpp"

namespace torecomp::iso9660 {

struct FileEntry {
  std::string path;  // '/'-separated, relative to the volume root, ";1" version suffix removed, validated
  std::uint64_t offset = 0;  // byte offset inside the volume (see Image::read)
  std::uint64_t size = 0;
};

// A PlayStation 2 disc image (plain ISO, 2048-byte sectors) or a CRI CVM archive, which wraps an
// ISO 9660 volume behind a 0x1800-byte "CVMH" header. The two are told apart by the magic number.
//
// Offsets and `read()` are relative to the start of the volume (after the CVM header), so a file
// entry's offset works the same in a disc and in a CVM. Everything read from the file is
// bounds-checked; a malformed image throws torecomp::Error from the constructor. One Image is not
// safe to use from several threads.
class Image {
public:
  // `base` and `length` select a byte range of the file (a CVM stored inside a disc: see open_member);
  // length 0 means to the end of the file.
  explicit Image(const std::filesystem::path& path, std::uint64_t base = 0, std::uint64_t length = 0);

  const std::filesystem::path& path() const { return path_; }
  bool is_cvm() const { return cvm_; }
  // Size of the volume in bytes (the file without the CVM header).
  std::uint64_t size() const { return size_; }
  // Volume identifier of the primary volume descriptor ("TOS" ...), trailing spaces removed.
  const std::string& volume_id() const { return volume_id_; }

  // Files sorted by path; no duplicates.
  const std::vector<FileEntry>& files() const { return files_; }
  // Case-insensitive (ASCII) lookup; nullptr when absent.
  const FileEntry* find(const std::string& path) const;

  // The file that SYSTEM.CNF names with BOOT2 (cdrom0:\SLPS_254.00;1 -> "SLPS_254.00"); empty when the
  // volume has no SYSTEM.CNF or no BOOT2 line (a CVM, a data disc).
  const std::string& boot_path() const { return boot_path_; }
  // The product code derived from boot_path(): "SLPS_254.00" -> "SLPS-25400". Empty when boot_path() is.
  const std::string& serial() const { return serial_; }

  void read(std::uint64_t offset, void* dst, std::size_t length);
  // Streams [offset, offset+length) in chunks of at most 1 MiB.
  void read_chunks(std::uint64_t offset, std::uint64_t length,
                   const std::function<void(const std::uint8_t*, std::size_t)>& sink);
  std::vector<std::uint8_t> read_file(const FileEntry& f);

  // Opens a file of this volume as a nested volume (the CVM archives of a PS2 disc).
  Image open_member(const FileEntry& f) const;

private:
  void parse();
  void walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth);

  std::filesystem::path path_;
  std::ifstream in_;
  std::uint64_t base_ = 0;  // file offset of volume byte 0
  std::uint64_t size_ = 0;
  bool cvm_ = false;
  std::string volume_id_, boot_path_, serial_;
  std::vector<FileEntry> files_;
};

// Whole-file SHA-1, what Redump lists for a PS2 disc.
std::string hash_whole_image(Image& image, const Progress& progress = {});

// Extracts every file of the volume into `out_dir` (must not exist or be empty) as
// files/<host path> plus paths.tsv, with the same name mapping as the GameCube extraction.
// Returns the SHA-1 of the manifest text ("<size>\t<sha1>\t<path>\n" per file in path order).
std::string extract(Image& image, const std::filesystem::path& out_dir, const Progress& progress = {});

}  // namespace torecomp::iso9660
