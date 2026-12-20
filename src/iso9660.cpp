// SPDX-License-Identifier: GPL-3.0-or-later
#include "torecomp/iso9660.hpp"

#include <algorithm>
#include <array>
#include <cstring>

#include "torecomp/hostpath.hpp"
#include "torecomp/sha1.hpp"

namespace torecomp::iso9660 {

namespace fs = std::filesystem;

namespace {

constexpr std::uint32_t kSector = 2048;
constexpr std::uint64_t kCvmHeader = 0x1800;
constexpr int kMaxDepth = 32;
constexpr std::size_t kMaxFiles = 1u << 20;

std::uint32_t le32(const std::uint8_t* p) {
  return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

std::string trim_right(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
  return s;
}

std::string lower(std::string s) {
  for (char& c : s) {
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  }
  return s;
}

bool valid_component(const std::string& name) {
  if (name.empty() || name == "." || name == ".." || name.size() > 255) return false;
  for (unsigned char c : name) {
    if (c < 0x20 || c == '/' || c == '\\') return false;
  }
  return true;
}

// "SLPS_254.00" -> "SLPS-25400"; anything that is not "<4 letters>_<3 digits>.<2 digits>" -> "".
std::string serial_of(const std::string& boot) {
  if (boot.size() != 11 || boot[4] != '_' || boot[8] != '.') return {};
  for (int i : {0, 1, 2, 3}) {
    if (boot[i] < 'A' || boot[i] > 'Z') return {};
  }
  for (int i : {5, 6, 7, 9, 10}) {
    if (boot[i] < '0' || boot[i] > '9') return {};
  }
  return boot.substr(0, 4) + "-" + boot.substr(5, 3) + boot.substr(9, 2);
}

// BOOT2 = cdrom0:\SLPS_254.00;1  ->  SLPS_254.00
std::string boot2_of(const std::string& cnf) {
  std::size_t pos = 0;
  while (pos < cnf.size()) {
    std::size_t end = cnf.find_first_of("\r\n", pos);
    if (end == std::string::npos) end = cnf.size();
    std::string line = cnf.substr(pos, end - pos);
    pos = end + 1;
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    if (trim_right(line.substr(0, eq)) != "BOOT2") continue;
    std::string v = line.substr(eq + 1);
    const std::size_t colon = v.find(':');
    if (colon != std::string::npos) v.erase(0, colon + 1);
    v.erase(0, v.find_first_not_of(" \t\\/"));
    const std::size_t semi = v.find(';');
    if (semi != std::string::npos) v.erase(semi);
    return trim_right(v);
  }
  return {};
}

}  // namespace

Image::Image(const fs::path& path, std::uint64_t base, std::uint64_t length) : path_(path), base_(base) {
  in_.open(hostpath::long_path(path), std::ios::binary);
  if (!in_) throw Error("cannot open " + path.string());
  in_.seekg(0, std::ios::end);
  const std::uint64_t file_size = static_cast<std::uint64_t>(in_.tellg());
  if (base_ > file_size || (length != 0 && length > file_size - base_)) {
    throw Error(path.string() + ": volume lies outside the file");
  }
  size_ = length != 0 ? length : file_size - base_;

  std::array<std::uint8_t, 4> magic{};
  if (size_ >= 4) read(0, magic.data(), magic.size());
  if (std::memcmp(magic.data(), "CVMH", 4) == 0) {
    if (size_ <= kCvmHeader) throw Error(path.string() + ": truncated CVM archive");
    cvm_ = true;
    base_ += kCvmHeader;
    size_ -= kCvmHeader;
  }
  parse();
}

void Image::read(std::uint64_t offset, void* dst, std::size_t length) {
  if (offset > size_ || length > size_ - offset) throw Error(path_.string() + ": read past end of image");
  in_.clear();
  in_.seekg(static_cast<std::streamoff>(base_ + offset));
  in_.read(static_cast<char*>(dst), static_cast<std::streamsize>(length));
  if (static_cast<std::size_t>(in_.gcount()) != length) throw Error(path_.string() + ": read error");
}

void Image::read_chunks(std::uint64_t offset, std::uint64_t length,
                        const std::function<void(const std::uint8_t*, std::size_t)>& sink) {
  if (offset > size_ || length > size_ - offset) throw Error(path_.string() + ": read past end of image");
  static constexpr std::size_t kChunk = 1u << 20;
  std::vector<std::uint8_t> buf(static_cast<std::size_t>(std::min<std::uint64_t>(length, kChunk)));
  while (length > 0) {
    const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(length, buf.size()));
    read(offset, buf.data(), n);
    sink(buf.data(), n);
    offset += n;
    length -= n;
  }
}

std::vector<std::uint8_t> Image::read_file(const FileEntry& f) {
  std::vector<std::uint8_t> v(static_cast<std::size_t>(f.size));
  read(f.offset, v.data(), v.size());
  return v;
}

Image Image::open_member(const FileEntry& f) const { return Image(path_, base_ + f.offset, f.size); }

const FileEntry* Image::find(const std::string& path) const {
  const std::string key = lower(path);
  for (const auto& f : files_) {
    if (lower(f.path) == key) return &f;
  }
  return nullptr;
}

void Image::parse() {
  std::array<std::uint8_t, kSector> pvd{};
  if (size_ < 17ull * kSector) throw Error(path_.string() + ": too small to be an ISO 9660 volume");
  read(16ull * kSector, pvd.data(), pvd.size());
  if (pvd[0] != 1 || std::memcmp(&pvd[1], "CD001", 5) != 0) {
    throw Error(path_.string() + ": not an ISO 9660 volume (no primary volume descriptor at sector 16). "
                "Supported: PlayStation 2 ISO images and CVM archives.");
  }
  volume_id_ = trim_right(std::string(reinterpret_cast<const char*>(&pvd[40]), 32));
  const std::uint8_t* root = &pvd[156];
  walk(le32(root + 2), le32(root + 10), "", 0);

  std::sort(files_.begin(), files_.end(), [](const FileEntry& a, const FileEntry& b) { return a.path < b.path; });
  for (std::size_t i = 1; i < files_.size(); ++i) {
    if (files_[i].path == files_[i - 1].path) throw Error(path_.string() + ": duplicate path '" + files_[i].path + "'");
  }

  if (const FileEntry* cnf = find("SYSTEM.CNF"); cnf && cnf->size <= 4096) {
    const auto bytes = read_file(*cnf);
    boot_path_ = boot2_of(std::string(bytes.begin(), bytes.end()));
    serial_ = serial_of(boot_path_);
  }
}

void Image::walk(std::uint32_t lba, std::uint32_t size, const std::string& prefix, int depth) {
  if (depth > kMaxDepth) throw Error(path_.string() + ": directories nested too deeply");
  const std::uint64_t start = std::uint64_t(lba) * kSector;
  if (size == 0 || start > size_ || size > size_ - start) throw Error(path_.string() + ": directory out of range");
  std::vector<std::uint8_t> dir(size);
  read(start, dir.data(), dir.size());

  std::size_t pos = 0;
  while (pos < dir.size()) {
    const std::uint8_t len = dir[pos];
    if (len == 0) {  // records never straddle a sector: the rest of this one is padding
      pos = (pos / kSector + 1) * kSector;
      continue;
    }
    if (len < 34 || pos + len > dir.size()) throw Error(path_.string() + ": malformed directory record");
    const std::uint8_t* r = &dir[pos];
    pos += len;
    const std::uint8_t name_len = r[32];
    if (33u + name_len > len) throw Error(path_.string() + ": malformed directory record");
    if (name_len == 1 && (r[33] == 0 || r[33] == 1)) continue;  // "." and ".."
    std::string name(reinterpret_cast<const char*>(r + 33), name_len);
    const bool is_dir = (r[25] & 2) != 0;
    if (!is_dir) {
      const std::size_t semi = name.find(';');
      if (semi != std::string::npos) name.erase(semi);
    }
    if (!valid_component(name)) throw Error(path_.string() + ": unsafe file name in directory");
    const std::uint32_t child_lba = le32(r + 2);
    const std::uint32_t child_size = le32(r + 10);
    if (is_dir) {
      walk(child_lba, child_size, prefix + name + "/", depth + 1);
    } else {
      const std::uint64_t off = std::uint64_t(child_lba) * kSector;
      if (off > size_ || child_size > size_ - off) {
        throw Error(path_.string() + ": file '" + name + "' lies outside the image");
      }
      if (files_.size() >= kMaxFiles) throw Error(path_.string() + ": too many files");
      files_.push_back({prefix + name, off, child_size});
    }
  }
}

std::string hash_whole_image(Image& image, const Progress& progress) {
  Sha1 h;
  std::uint64_t done = 0;
  image.read_chunks(0, image.size(), [&](const std::uint8_t* p, std::size_t n) {
    h.update(p, n);
    done += n;
    if (progress) progress(done, image.size());
  });
  return Sha1::hex(h.finish());
}

std::string extract(Image& image, const fs::path& out_dir, const Progress& progress) {
  const fs::path long_out = hostpath::long_path(out_dir);
  const bool existed = fs::exists(long_out);
  if (existed && (!fs::is_directory(long_out) || !fs::is_empty(long_out))) {
    throw Error(out_dir.string() + " must not exist or must be an empty folder");
  }
  auto cleanup = [&] {
    std::error_code ec;
    if (existed) {
      for (const auto& e : fs::directory_iterator(long_out, ec)) fs::remove_all(e.path(), ec);
    } else {
      fs::remove_all(long_out, ec);
    }
  };

  try {
    fs::create_directories(long_out);
    std::vector<std::string> disc;
    std::uint64_t total = 0;
    for (const auto& f : image.files()) {
      disc.push_back(f.path);
      total += f.size;
    }
    const std::vector<std::string> host = hostpath::plan(disc);
    const fs::path base = (out_dir / "files").lexically_normal();

    std::string manifest, path_map;
    std::uint64_t done = 0;
    for (std::size_t i = 0; i < image.files().size(); ++i) {
      const FileEntry& f = image.files()[i];
      const fs::path dest = (base / hostpath::to_fs(host[i])).lexically_normal();
      auto b = base.begin();
      auto d = dest.begin();
      for (; b != base.end(); ++b, ++d) {
        if (d == dest.end() || *d != *b) throw Error("refusing to write outside the output folder: " + f.path);
      }
      fs::create_directories(hostpath::long_path(dest.parent_path()));
      if (fs::exists(hostpath::long_path(dest))) {
        throw Error("refusing to overwrite " + dest.string() + " (two disc paths map to the same host file)");
      }
      std::ofstream out(hostpath::long_path(dest), std::ios::binary | std::ios::trunc);
      if (!out) throw Error("cannot create " + dest.string());
      Sha1 h;
      image.read_chunks(f.offset, f.size, [&](const std::uint8_t* p, std::size_t n) {
        h.update(p, n);
        out.write(reinterpret_cast<const char*>(p), static_cast<std::streamsize>(n));
        done += n;
        if (progress) progress(done, total);
      });
      out.close();
      if (!out) throw Error("write error on " + dest.string());
      manifest += std::to_string(f.size) + '\t' + Sha1::hex(h.finish()) + '\t' + f.path + '\n';
      path_map += f.path + '\t' + host[i] + '\n';
    }

    const fs::path map_file = out_dir / hostpath::kPathMapFile;
    std::ofstream out(hostpath::long_path(map_file), std::ios::binary | std::ios::trunc);
    out.write(path_map.data(), static_cast<std::streamsize>(path_map.size()));
    out.close();
    if (!out) throw Error("cannot write " + map_file.string());
    return Sha1::hex_of(manifest.data(), manifest.size());
  } catch (const fs::filesystem_error& e) {
    cleanup();
    throw Error(std::string("extraction failed: ") + e.what());
  } catch (...) {
    cleanup();
    throw;
  }
}

}  // namespace torecomp::iso9660
