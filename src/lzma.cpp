// SPDX-License-Identifier: GPL-3.0-or-later
#include "torecomp/lzma.hpp"

#include <vector>

namespace torecomp::lzma {

namespace {

constexpr unsigned kBits = 11, kMove = 5;
constexpr std::uint16_t kInit = 1u << (kBits - 1);
constexpr unsigned kStates = 12, kPosBitsMax = 4, kLenToPos = 4, kAlignBits = 4, kEndPosModel = 14, kFullDistances = 1u << (kEndPosModel >> 1);

struct Len {
  std::uint16_t choice = kInit, choice2 = kInit;
  std::uint16_t low[1 << kPosBitsMax][8], mid[1 << kPosBitsMax][8], high[256];
  Len() {
    for (auto& a : low) for (auto& p : a) p = kInit;
    for (auto& a : mid) for (auto& p : a) p = kInit;
    for (auto& p : high) p = kInit;
  }
};

class Decoder {
public:
  Decoder(const std::uint8_t* in, std::size_t n) : in_(in), end_(in + n) {
    if (n < 5 || in[0] != 0) throw Error("lzma: bad range coder start");
    for (int i = 1; i < 5; ++i) code_ = (code_ << 8) | in[i];
    in_ += 5;
  }

  unsigned bit(std::uint16_t& p) {
    const std::uint32_t bound = (range_ >> kBits) * p;
    unsigned b;
    if (code_ < bound) {
      range_ = bound;
      p = static_cast<std::uint16_t>(p + (((1u << kBits) - p) >> kMove));
      b = 0;
    } else {
      range_ -= bound;
      code_ -= bound;
      p = static_cast<std::uint16_t>(p - (p >> kMove));
      b = 1;
    }
    normalize();
    return b;
  }

  unsigned tree(std::uint16_t* probs, unsigned bits) {
    unsigned m = 1;
    for (unsigned i = 0; i < bits; ++i) m = (m << 1) | bit(probs[m]);
    return m - (1u << bits);
  }

  unsigned reverse_tree(std::uint16_t* probs, unsigned bits) {
    unsigned m = 1, sym = 0;
    for (unsigned i = 0; i < bits; ++i) {
      const unsigned b = bit(probs[m]);
      m = (m << 1) | b;
      sym |= b << i;
    }
    return sym;
  }

  std::uint32_t direct(unsigned bits) {
    std::uint32_t res = 0;
    do {
      range_ >>= 1;
      code_ -= range_;
      const std::uint32_t t = 0u - (code_ >> 31);
      code_ += range_ & t;
      if (code_ == range_) throw Error("lzma: corrupt stream");
      normalize();
      res = (res << 1) + (t + 1);
    } while (--bits);
    return res;
  }

  unsigned length(Len& l, unsigned pos_state) {
    if (!bit(l.choice)) return tree(l.low[pos_state], 3);
    if (!bit(l.choice2)) return 8 + tree(l.mid[pos_state], 3);
    return 16 + tree(l.high, 8);
  }

private:
  void normalize() {
    if (range_ < (1u << 24)) {
      if (in_ >= end_) throw Error("lzma: input ended early");
      range_ <<= 8;
      code_ = (code_ << 8) | *in_++;
    }
  }
  const std::uint8_t* in_;
  const std::uint8_t* end_;
  std::uint32_t range_ = 0xFFFFFFFFu, code_ = 0;
};

}  // namespace

void decode_raw(std::uint8_t props, const std::uint8_t* in, std::size_t in_size, std::uint8_t* out, std::size_t out_size) {
  if (props >= 9 * 5 * 5) throw Error("lzma: bad properties");
  const unsigned lc = props % 9, lp = (props / 9) % 5, pb = props / 45;
  Decoder d(in, in_size);

  std::vector<std::uint16_t> literal(static_cast<std::size_t>(0x300) << (lc + lp), kInit);
  std::uint16_t is_match[kStates << kPosBitsMax], is_rep0_long[kStates << kPosBitsMax];
  std::uint16_t is_rep[kStates], is_rep_g0[kStates], is_rep_g1[kStates], is_rep_g2[kStates];
  std::uint16_t pos_slot[kLenToPos][64], pos_decoders[1 + kFullDistances - kEndPosModel], align[1u << kAlignBits];
  for (auto& p : is_match) p = kInit;
  for (auto& p : is_rep0_long) p = kInit;
  for (auto& p : is_rep) p = kInit;
  for (auto& p : is_rep_g0) p = kInit;
  for (auto& p : is_rep_g1) p = kInit;
  for (auto& p : is_rep_g2) p = kInit;
  for (auto& a : pos_slot) for (auto& p : a) p = kInit;
  for (auto& p : pos_decoders) p = kInit;
  for (auto& p : align) p = kInit;
  Len match_len, rep_len;

  unsigned state = 0;
  std::uint32_t rep0 = 0, rep1 = 0, rep2 = 0, rep3 = 0;
  std::size_t pos = 0;
  while (pos < out_size) {
    const unsigned pos_state = static_cast<unsigned>(pos) & ((1u << pb) - 1);
    if (!d.bit(is_match[(state << kPosBitsMax) + pos_state])) {
      const unsigned prev = pos ? out[pos - 1] : 0;
      std::uint16_t* probs = &literal[static_cast<std::size_t>(0x300) * (((static_cast<unsigned>(pos) & ((1u << lp) - 1)) << lc) + (prev >> (8 - lc)))];
      unsigned sym = 1;
      if (state >= 7) {
        if (rep0 >= pos) throw Error("lzma: bad distance");
        unsigned match_byte = out[pos - rep0 - 1];
        do {
          const unsigned match_bit = (match_byte >> 7) & 1;
          match_byte <<= 1;
          const unsigned b = d.bit(probs[((1 + match_bit) << 8) + sym]);
          sym = (sym << 1) | b;
          if (match_bit != b) break;
        } while (sym < 0x100);
      }
      while (sym < 0x100) sym = (sym << 1) | d.bit(probs[sym]);
      out[pos++] = static_cast<std::uint8_t>(sym);
      state = state < 4 ? 0 : (state < 10 ? state - 3 : state - 6);
      continue;
    }
    unsigned len;
    if (d.bit(is_rep[state])) {
      if (pos == 0) throw Error("lzma: repeat at the start");
      if (!d.bit(is_rep_g0[state])) {
        if (!d.bit(is_rep0_long[(state << kPosBitsMax) + pos_state])) {
          if (rep0 >= pos) throw Error("lzma: bad distance");
          state = state < 7 ? 9 : 11;
          out[pos] = out[pos - rep0 - 1];
          ++pos;
          continue;
        }
      } else {
        std::uint32_t dist;
        if (!d.bit(is_rep_g1[state])) {
          dist = rep1;
        } else {
          if (!d.bit(is_rep_g2[state])) {
            dist = rep2;
          } else {
            dist = rep3;
            rep3 = rep2;
          }
          rep2 = rep1;
        }
        rep1 = rep0;
        rep0 = dist;
      }
      len = d.length(rep_len, pos_state);
      state = state < 7 ? 8 : 11;
    } else {
      rep3 = rep2;
      rep2 = rep1;
      rep1 = rep0;
      len = d.length(match_len, pos_state);
      state = state < 7 ? 7 : 10;
      const unsigned slot = d.tree(pos_slot[len < kLenToPos ? len : kLenToPos - 1], 6);
      if (slot < 4) {
        rep0 = slot;
      } else {
        const unsigned bits = (slot >> 1) - 1;
        std::uint32_t dist = (2u | (slot & 1)) << bits;
        if (slot < kEndPosModel) {
          dist += d.reverse_tree(pos_decoders + dist - slot, bits);
        } else {
          dist += d.direct(bits - kAlignBits) << kAlignBits;
          dist += d.reverse_tree(align, kAlignBits);
        }
        rep0 = dist;
      }
      if (rep0 == 0xFFFFFFFFu) throw Error("lzma: end marker before the expected size");
    }
    len += 2;
    if (rep0 >= pos) throw Error("lzma: bad distance");
    if (len > out_size - pos) throw Error("lzma: match runs past the expected size");
    for (unsigned i = 0; i < len; ++i, ++pos) out[pos] = out[pos - rep0 - 1];
  }
}

}  // namespace torecomp::lzma
