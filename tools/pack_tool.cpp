// SPDX-License-Identifier: GPL-3.0-or-later
// torecomp-pack: list and extract game archives (CRI AFS2 / .awb, Tales of TLDAT with its TOFHDB index, TLZC files).
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "torecomp/afs2.hpp"
#include "torecomp/tldat.hpp"
#include "torecomp/tlzc.hpp"

using namespace torecomp;

static std::vector<std::uint8_t> slurp(const char* path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) throw Error(std::string("cannot open ") + path);
  return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

static void spit(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
  std::filesystem::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
  if (!out) throw Error("cannot write " + path.string());
}

int main(int argc, char** argv) {
  try {
    if (argc >= 3 && std::string(argv[1]) == "list") {
      const afs2::Archive a(argv[2]);
      std::printf("AFS2, %zu entries, alignment %u\n", a.entries().size(), a.alignment());
      for (std::size_t i = 0; i < a.entries().size(); ++i) {
        const auto& e = a.entries()[i];
        std::printf("%5zu  id %5u  offset %12llu  size %10llu\n", i, e.id, static_cast<unsigned long long>(e.offset),
                    static_cast<unsigned long long>(e.size));
      }
      return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "extract") {
      const afs2::Archive a(argv[2]);
      for (std::size_t i = 0; i < a.entries().size(); ++i) {
        char name[64];
        std::snprintf(name, sizeof name, "%05u.bin", a.entries()[i].id);
        a.extract(argv[2], i, std::filesystem::path(argv[3]) / name);
      }
      std::printf("extracted %zu entries\n", a.entries().size());
      return 0;
    }
    if (argc == 3 && std::string(argv[1]) == "list-tldat") {
      const auto h = tldat::Header::parse(slurp(argv[2]));
      std::printf("TOFHDB, %zu files, %u-bit %s endian\n", h.entries().size(), h.word_bits(), h.big_endian() ? "big" : "little");
      for (std::size_t i = 0; i < h.entries().size(); ++i) {
        const auto& e = h.entries()[i];
        std::printf("%6zu  %s  offset %12llu  stored %10llu  size %10llu\n", i, tldat::file_name(e).c_str(),
                    static_cast<unsigned long long>(e.offset), static_cast<unsigned long long>(e.compressed_size),
                    static_cast<unsigned long long>(e.size));
      }
      return 0;
    }
    if ((argc == 5 || (argc == 6 && std::string(argv[5]) == "--raw")) && std::string(argv[1]) == "extract-tldat") {
      const auto h = tldat::Header::parse(slurp(argv[2]));
      const bool raw = argc == 6;
      for (std::size_t i = 0; i < h.entries().size(); ++i) {
        spit(std::filesystem::path(argv[4]) / tldat::file_name(h.entries()[i]), h.read(argv[3], i, raw));
      }
      std::printf("extracted %zu files\n", h.entries().size());
      return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "check-tldat") {  // decompress every file, write nothing
      const auto h = tldat::Header::parse(slurp(argv[2]));
      std::uint64_t bytes = 0;
      for (std::size_t i = 0; i < h.entries().size(); ++i) bytes += h.read(argv[3], i).size();
      std::printf("%zu files decode to %llu bytes, sizes match the index\n", h.entries().size(), static_cast<unsigned long long>(bytes));
      return 0;
    }
    if (argc == 4 && std::string(argv[1]) == "unpack-tlzc") {
      const auto in = slurp(argv[2]);
      spit(argv[3], tlzc::decompress(in.data(), in.size()));
      return 0;
    }
    std::fputs(
        "usage: torecomp-pack list <archive.awb> | extract <archive.awb> <out-dir>\n"
        "       torecomp-pack list-tldat <FILEHEADER.TOFHDB>\n"
        "       torecomp-pack extract-tldat <FILEHEADER.TOFHDB> <TLFILE.TLDAT> <out-dir> [--raw]\n"
        "       torecomp-pack check-tldat <FILEHEADER.TOFHDB> <TLFILE.TLDAT>\n"
        "       torecomp-pack unpack-tlzc <file> <out>\n",
        stderr);
    return 2;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "error: %s\n", e.what());
    return 1;
  }
}
