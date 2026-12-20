// SPDX-License-Identifier: GPL-3.0-or-later
// torecomp-disc: inspect, verify and extract GameCube and PlayStation 2 disc images.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "torecomp/content.hpp"
#include "torecomp/dumps.hpp"
#include "torecomp/gcm.hpp"
#include "torecomp/iso9660.hpp"

using namespace torecomp;

namespace {

void usage() {
  std::fputs(
      "usage: torecomp-disc <command> ...\n"
      "  info <disc>                       header, apploader, main.dol and file count\n"
      "  hash <disc>                       whole-image SHA-1 (what Redump lists)\n"
      "  manifest <disc>                   content manifest and content_sha1 for dumps.toml\n"
      "  identify <dumps.toml> <disc>...   match discs against the database, report missing discs\n"
      "  extract <dumps.toml> <disc> <out> extract a disc that the database recognises\n"
      "  extract --unverified <disc> <out> extract without a database (no hash check)\n"
      "  list <image> [member]             files of a PlayStation 2 disc or CVM; `member` (a CVM on the disc) lists that\n"
      "  extract --unverified <image> <out> [member]   a PlayStation 2 disc (or one CVM of it) needs no database\n"
      "\n"
      "PlayStation 2 images (ISO 9660 / CVM) are recognised automatically by info, hash, identify and extract.\n",
      stderr);
}

Progress make_progress(const char* label) {
  return [label, last = std::uint64_t(101)](std::uint64_t done, std::uint64_t total) mutable {
    const std::uint64_t pct = total ? done * 100 / total : 100;
    if (pct != last) {
      last = pct;
      std::fprintf(stderr, "\r%s %3llu%%", label, static_cast<unsigned long long>(pct));
      if (pct == 100) std::fputc('\n', stderr);
    }
  };
}

// A PlayStation 2 disc or CVM (ISO 9660 volume descriptor at sector 16, or a CVMH header), as opposed
// to a GameCube image of any container format.
bool is_ps2_image(const char* path) {
  std::ifstream in(path, std::ios::binary);
  char magic[4] = {};
  in.read(magic, 4);
  if (in.gcount() == 4 && std::string(magic, 4) == "CVMH") return true;
  char vd[6] = {};
  in.clear();
  in.seekg(16 * 2048);
  in.read(vd, 6);
  return in.gcount() == 6 && vd[0] == 1 && std::string(vd + 1, 5) == "CD001";
}

int cmd_info_ps2(const char* path) {
  iso9660::Image img(path);
  std::printf("file:       %s\n", path);
  std::printf("format:     %s\n", img.is_cvm() ? "CVM" : "ISO 9660");
  std::printf("size:       %llu\n", static_cast<unsigned long long>(img.size()));
  std::printf("volume:     %s\n", img.volume_id().c_str());
  std::printf("boot:       %s\n", img.boot_path().empty() ? "(none)" : img.boot_path().c_str());
  std::printf("serial:     %s\n", img.serial().empty() ? "(none)" : img.serial().c_str());
  std::printf("files:      %zu\n", img.files().size());
  return 0;
}

int cmd_list_ps2(const char* path, const char* member) {
  iso9660::Image disc(path);
  const auto print = [](const iso9660::Image& img) {
    for (const auto& f : img.files()) {
      std::printf("%12llu  %s\n", static_cast<unsigned long long>(f.size), f.path.c_str());
    }
  };
  if (!member) {
    print(disc);
    return 0;
  }
  const iso9660::FileEntry* f = disc.find(member);
  if (!f) throw Error(std::string("no such file on the disc: ") + member);
  print(disc.open_member(*f));
  return 0;
}

int cmd_extract_ps2(const char* disc, const char* out, const char* member) {
  iso9660::Image img(disc);
  std::string manifest;
  if (member) {
    const iso9660::FileEntry* f = img.find(member);
    if (!f) throw Error(std::string("no such file on the disc: ") + member);
    iso9660::Image nested = img.open_member(*f);
    manifest = iso9660::extract(nested, out, make_progress("extracting"));
  } else {
    manifest = iso9660::extract(img, out, make_progress("extracting"));
  }
  std::printf("extracted, manifest sha1 %s\n", manifest.c_str());
  return 0;
}

int cmd_identify_ps2(const Database& db, const char* db_path, const std::vector<std::string>& discs) {
  std::vector<Identification> found;
  int rc = 0;
  for (const auto& p : discs) {
    iso9660::Image img(p);
    Identification id = identify(db, img, make_progress("hashing"));
    std::printf("%s\n  serial %s\n", p.c_str(), img.serial().empty() ? "(none)" : img.serial().c_str());
    if (id.level != Level::Unknown) {
      std::printf("  %s: %s\n", to_string(id.level), id.release->title.c_str());
    } else if (id.release) {
      std::printf("  Unknown: the serial matches '%s' but the image differs from the known dump\n  whole-image SHA-1 %s\n",
                  id.release->title.c_str(), id.sha1.c_str());
      rc = 1;
    } else {
      std::printf("  Unknown: not in %s\n", db_path);
      rc = 1;
    }
    found.push_back(std::move(id));
  }
  return rc;
}

int cmd_info(const char* path) {
  if (is_ps2_image(path)) return cmd_info_ps2(path);
  gcm::Image img(path);
  std::printf("file:       %s\n", path);
  std::printf("format:     %s\n", img.format());
  std::printf("size:       %llu\n", static_cast<unsigned long long>(img.size()));
  std::printf("game id:    %s (maker %s)\n", img.game_id().c_str(), img.maker().c_str());
  std::printf("disc:       %u (0-based), version %u\n", img.disc_number(), img.version());
  std::printf("title:      %s\n", img.title().c_str());
  std::printf("apploader:  0x%llx, %llu bytes\n", static_cast<unsigned long long>(img.apploader().offset),
              static_cast<unsigned long long>(img.apploader().size));
  std::printf("main.dol:   0x%llx, %llu bytes\n", static_cast<unsigned long long>(img.main_dol().offset),
              static_cast<unsigned long long>(img.main_dol().size));
  std::printf("files:      %zu\n", img.files().size());
  return 0;
}

int cmd_identify(const char* db_path, const std::vector<std::string>& discs) {
  const Database db = Database::load(db_path);
  if (!discs.empty() && is_ps2_image(discs.front().c_str())) return cmd_identify_ps2(db, db_path, discs);
  std::vector<Identification> found;
  int rc = 0;
  for (const auto& p : discs) {
    gcm::Image img(p);
    Identification id = identify(db, img, make_progress("hashing"));
    std::printf("%s\n  game id %s, disc %u, version %u\n", p.c_str(), img.game_id().c_str(), img.disc_number() + 1,
                img.version());
    if (id.level != Level::Unknown) {
      std::printf("  %s: %s, disc %u of %zu\n", to_string(id.level), id.release->title.c_str(),
                  id.disc->disc_number + 1u, id.release->discs.size());
    } else if (id.release) {
      std::printf("  Unknown: the header matches '%s' but the game files differ from the known dump\n",
                  id.release->title.c_str());
      std::printf("  whole-image SHA-1 %s\n  content_sha1      %s\n", id.sha1.c_str(), id.content_sha1.c_str());
      rc = 1;
    } else {
      std::printf("  Unknown: not in %s\n", db_path);
      rc = 1;
    }
    found.push_back(std::move(id));
  }
  // Report missing discs for every release that was recognised at least once.
  std::vector<const Release*> seen;
  for (const auto& f : found) {
    if (f.release && std::find(seen.begin(), seen.end(), f.release) == seen.end()) seen.push_back(f.release);
  }
  for (const Release* r : seen) {
    const auto missing = missing_discs(*r, found);
    if (missing.empty()) {
      std::printf("%s: all %zu disc(s) present\n", r->title.c_str(), r->discs.size());
    } else {
      std::printf("%s: missing disc(s):", r->title.c_str());
      for (unsigned m : missing) std::printf(" %u", m + 1);
      std::printf("\n");
      rc = 1;
    }
  }
  return rc;
}

int cmd_extract(const char* db_path, const char* disc, const char* out) {
  if (is_ps2_image(disc)) {
    if (db_path) {
      const Database db = Database::load(db_path);
      iso9660::Image img(disc);
      if (identify(db, img, make_progress("verifying")).level == Level::Unknown) {
        std::fprintf(stderr, "refusing to extract: %s is not a known dump (see `identify`)\n", disc);
        return 1;
      }
    }
    return cmd_extract_ps2(disc, out, nullptr);
  }
  gcm::Image img(disc);
  std::string expected;
  if (db_path) {
    const Database db = Database::load(db_path);
    const Identification id = identify(db, img, make_progress("verifying"));
    if (id.level == Level::Unknown) {
      std::fprintf(stderr, "refusing to extract: %s is not a known dump (see `identify`)\n", disc);
      return 1;
    }
    expected = id.disc->content_sha1;
  }
  const Manifest m = extract(img, out, expected, make_progress("extracting"));
  std::printf("extracted %zu entries, content_sha1 %s\n", m.lines.size(), m.content_sha1.c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  try {
    if (argc < 3) {
      usage();
      return 2;
    }
    const std::string cmd = argv[1];
    if (cmd == "info" && argc == 3) return cmd_info(argv[2]);
    if (cmd == "hash" && argc == 3) {
      if (is_ps2_image(argv[2])) {
        iso9660::Image img(argv[2]);
        std::printf("%s\n", iso9660::hash_whole_image(img, make_progress("hashing")).c_str());
        return 0;
      }
      gcm::Image img(argv[2]);
      std::printf("%s\n", hash_whole_image(img, make_progress("hashing")).c_str());
      return 0;
    }
    if (cmd == "manifest" && argc == 3) {
      gcm::Image img(argv[2]);
      const Manifest m = build_manifest(img, make_progress("hashing"));
      std::fputs(m.text().c_str(), stdout);
      std::fprintf(stderr, "content_sha1 = \"%s\"\n", m.content_sha1.c_str());
      return 0;
    }
    if (cmd == "identify" && argc >= 4) return cmd_identify(argv[2], std::vector<std::string>(argv + 3, argv + argc));
    if (cmd == "list" && (argc == 3 || argc == 4)) return cmd_list_ps2(argv[2], argc == 4 ? argv[3] : nullptr);
    if (cmd == "extract" && (argc == 5 || argc == 6) && std::string(argv[2]) == "--unverified" && is_ps2_image(argv[3])) {
      return cmd_extract_ps2(argv[3], argv[4], argc == 6 ? argv[5] : nullptr);
    }
    if (cmd == "extract" && argc == 5) {
      if (std::string(argv[2]) == "--unverified") return cmd_extract(nullptr, argv[3], argv[4]);
      return cmd_extract(argv[2], argv[3], argv[4]);
    }
    usage();
    return 2;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
}
