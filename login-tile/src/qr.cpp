// qr.cpp - small QR Code generator (byte mode, versions 1-40)
// Based on the public algorithm described by Project Nayuki (MIT license).
#include "qr.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace qr {
namespace {

const int kEccCodewordsPerBlock[4][41] = {
    {-1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28},
    {-1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30},
    {-1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30}};

const int kNumErrorCorrectionBlocks[4][41] = {
    {-1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25},
    {-1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49},
    {-1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68},
    {-1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81}};

bool GetBit(long x, int i) { return ((x >> i) & 1) != 0; }

int NumRawDataModules(int ver) {
  int result = (16 * ver + 128) * ver + 64;
  if (ver >= 2) {
    int numAlign = ver / 7 + 2;
    result -= (25 * numAlign - 10) * numAlign - 55;
    if (ver >= 7) result -= 36;
  }
  return result;
}

int NumDataCodewords(int ver, Ecc ecl) {
  return NumRawDataModules(ver) / 8 - kEccCodewordsPerBlock[ecl][ver] * kNumErrorCorrectionBlocks[ecl][ver];
}

uint8_t RsMultiply(uint8_t x, uint8_t y) {
  int z = 0;
  for (int i = 7; i >= 0; i--) {
    z = (z << 1) ^ ((z >> 7) * 0x11D);
    z ^= ((y >> i) & 1) * x;
  }
  return static_cast<uint8_t>(z);
}

std::vector<uint8_t> RsDivisor(int degree) {
  std::vector<uint8_t> result(degree, 0);
  result[degree - 1] = 1;
  uint8_t root = 1;
  for (int i = 0; i < degree; i++) {
    for (size_t j = 0; j < result.size(); j++) {
      result[j] = RsMultiply(result[j], root);
      if (j + 1 < result.size()) result[j] ^= result[j + 1];
    }
    root = RsMultiply(root, 0x02);
  }
  return result;
}

std::vector<uint8_t> RsRemainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& divisor) {
  std::vector<uint8_t> result(divisor.size(), 0);
  for (uint8_t b : data) {
    uint8_t factor = b ^ result[0];
    result.erase(result.begin());
    result.push_back(0);
    for (size_t i = 0; i < result.size(); i++) result[i] ^= RsMultiply(divisor[i], factor);
  }
  return result;
}

class Symbol {
 public:
  Symbol(int ver, Ecc ecl, const std::vector<uint8_t>& dataCodewords)
      : version_(ver), size_(ver * 4 + 17), ecl_(ecl),
        modules_(size_ * size_, false), isFunction_(size_ * size_, false) {
    DrawFunctionPatterns();
    DrawCodewords(AddEccAndInterleave(dataCodewords));
    int bestMask = 0;
    long bestPenalty = -1;
    for (int m = 0; m < 8; m++) {
      ApplyMask(m);
      DrawFormatBits(m);
      long p = Penalty();
      if (bestPenalty < 0 || p < bestPenalty) { bestPenalty = p; bestMask = m; }
      ApplyMask(m);  // undo (XOR)
    }
    ApplyMask(bestMask);
    DrawFormatBits(bestMask);
  }
  int size() const { return size_; }
  const std::vector<bool>& modules() const { return modules_; }

 private:
  bool M(int x, int y) const { return modules_[y * size_ + x]; }
  bool F(int x, int y) const { return isFunction_[y * size_ + x]; }
  void SetFn(int x, int y, bool dark) {
    modules_[y * size_ + x] = dark;
    isFunction_[y * size_ + x] = true;
  }

  void DrawFunctionPatterns() {
    for (int i = 0; i < size_; i++) {
      SetFn(6, i, i % 2 == 0);
      SetFn(i, 6, i % 2 == 0);
    }
    DrawFinder(3, 3);
    DrawFinder(size_ - 4, 3);
    DrawFinder(3, size_ - 4);
    std::vector<int> pos = AlignmentPositions();
    int n = static_cast<int>(pos.size());
    for (int i = 0; i < n; i++)
      for (int j = 0; j < n; j++)
        if (!((i == 0 && j == 0) || (i == 0 && j == n - 1) || (i == n - 1 && j == 0))) DrawAlignment(pos[i], pos[j]);
    DrawFormatBits(0);
    DrawVersion();
  }

  void DrawFinder(int x, int y) {
    for (int dy = -4; dy <= 4; dy++)
      for (int dx = -4; dx <= 4; dx++) {
        int dist = std::max(std::abs(dx), std::abs(dy));
        int xx = x + dx, yy = y + dy;
        if (0 <= xx && xx < size_ && 0 <= yy && yy < size_) SetFn(xx, yy, dist != 2 && dist != 4);
      }
  }

  void DrawAlignment(int x, int y) {
    for (int dy = -2; dy <= 2; dy++)
      for (int dx = -2; dx <= 2; dx++) SetFn(x + dx, y + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
  }

  std::vector<int> AlignmentPositions() const {
    if (version_ == 1) return {};
    int numAlign = version_ / 7 + 2;
    int step = ((version_ * 8 + numAlign * 3 + 5) / (numAlign * 4 - 4)) * 2;
    std::vector<int> result = {6};
    for (int pos = size_ - 7; static_cast<int>(result.size()) < numAlign; pos -= step)
      result.insert(result.begin() + 1, pos);
    return result;
  }

  void DrawFormatBits(int mask) {
    static const int kFormat[4] = {1, 0, 3, 2};
    int data = kFormat[ecl_] << 3 | mask;
    int rem = data;
    for (int i = 0; i < 10; i++) rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = (data << 10 | rem) ^ 0x5412;
    for (int i = 0; i <= 5; i++) SetFn(8, i, GetBit(bits, i));
    SetFn(8, 7, GetBit(bits, 6));
    SetFn(8, 8, GetBit(bits, 7));
    SetFn(7, 8, GetBit(bits, 8));
    for (int i = 9; i < 15; i++) SetFn(14 - i, 8, GetBit(bits, i));
    for (int i = 0; i < 8; i++) SetFn(size_ - 1 - i, 8, GetBit(bits, i));
    for (int i = 8; i < 15; i++) SetFn(8, size_ - 15 + i, GetBit(bits, i));
    SetFn(8, size_ - 8, true);
  }

  void DrawVersion() {
    if (version_ < 7) return;
    int rem = version_;
    for (int i = 0; i < 12; i++) rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    long bits = static_cast<long>(version_) << 12 | rem;
    for (int i = 0; i < 18; i++) {
      bool bit = GetBit(bits, i);
      int a = size_ - 11 + i % 3, b = i / 3;
      SetFn(a, b, bit);
      SetFn(b, a, bit);
    }
  }

  std::vector<uint8_t> AddEccAndInterleave(const std::vector<uint8_t>& data) const {
    int numBlocks = kNumErrorCorrectionBlocks[ecl_][version_];
    int blockEccLen = kEccCodewordsPerBlock[ecl_][version_];
    int rawCodewords = NumRawDataModules(version_) / 8;
    int numShortBlocks = numBlocks - rawCodewords % numBlocks;
    int shortBlockLen = rawCodewords / numBlocks;
    std::vector<std::vector<uint8_t>> blocks;
    std::vector<uint8_t> divisor = RsDivisor(blockEccLen);
    size_t k = 0;
    for (int i = 0; i < numBlocks; i++) {
      int datLen = shortBlockLen - blockEccLen + (i < numShortBlocks ? 0 : 1);
      std::vector<uint8_t> dat(data.begin() + k, data.begin() + k + datLen);
      k += datLen;
      std::vector<uint8_t> ecc = RsRemainder(dat, divisor);
      if (i < numShortBlocks) dat.push_back(0);
      dat.insert(dat.end(), ecc.begin(), ecc.end());
      blocks.push_back(dat);
    }
    std::vector<uint8_t> result;
    for (size_t i = 0; i < blocks[0].size(); i++)
      for (size_t j = 0; j < blocks.size(); j++)
        if (i != static_cast<size_t>(shortBlockLen - blockEccLen) || j >= static_cast<size_t>(numShortBlocks))
          result.push_back(blocks[j][i]);
    return result;
  }

  void DrawCodewords(const std::vector<uint8_t>& data) {
    size_t i = 0;
    for (int right = size_ - 1; right >= 1; right -= 2) {
      if (right == 6) right = 5;
      for (int vert = 0; vert < size_; vert++)
        for (int j = 0; j < 2; j++) {
          int x = right - j;
          bool upward = ((right + 1) & 2) == 0;
          int y = upward ? size_ - 1 - vert : vert;
          if (!F(x, y) && i < data.size() * 8) {
            modules_[y * size_ + x] = GetBit(data[i >> 3], 7 - static_cast<int>(i & 7));
            i++;
          }
        }
    }
  }

  void ApplyMask(int mask) {
    for (int y = 0; y < size_; y++)
      for (int x = 0; x < size_; x++) {
        bool invert;
        switch (mask) {
          case 0: invert = (x + y) % 2 == 0; break;
          case 1: invert = y % 2 == 0; break;
          case 2: invert = x % 3 == 0; break;
          case 3: invert = (x + y) % 3 == 0; break;
          case 4: invert = (x / 3 + y / 2) % 2 == 0; break;
          case 5: invert = x * y % 2 + x * y % 3 == 0; break;
          case 6: invert = (x * y % 2 + x * y % 3) % 2 == 0; break;
          default: invert = ((x + y) % 2 + x * y % 3) % 2 == 0; break;
        }
        if (invert && !F(x, y)) modules_[y * size_ + x] = !modules_[y * size_ + x];
      }
  }

  // Simplified penalty, only used to pick a readable mask.
  long Penalty() const {
    long result = 0;
    for (int pass = 0; pass < 2; pass++) {
      for (int a = 0; a < size_; a++) {
        auto m = [&](int t) { return pass == 0 ? M(t, a) : M(a, t); };
        bool runColor = false;
        int runLen = 0;
        for (int b = 0; b < size_; b++) {
          bool c = m(b);
          if (b == 0 || c != runColor) { runColor = c; runLen = 1; }
          else if (++runLen == 5) result += 3;
          else if (runLen > 5) result += 1;
        }
        for (int b = 0; b + 6 < size_; b++) {
          if (m(b) && !m(b + 1) && m(b + 2) && m(b + 3) && m(b + 4) && !m(b + 5) && m(b + 6)) {
            bool before = b >= 4 && !m(b - 1) && !m(b - 2) && !m(b - 3) && !m(b - 4);
            bool after = b + 10 < size_ && !m(b + 7) && !m(b + 8) && !m(b + 9) && !m(b + 10);
            if (before || after) result += 40;
          }
        }
      }
    }
    for (int y = 0; y + 1 < size_; y++)
      for (int x = 0; x + 1 < size_; x++) {
        bool c = M(x, y);
        if (c == M(x + 1, y) && c == M(x, y + 1) && c == M(x + 1, y + 1)) result += 3;
      }
    long dark = 0;
    for (bool b : modules_) if (b) dark++;
    long total = static_cast<long>(size_) * size_;
    long k = (std::labs(dark * 20 - total * 10) + total - 1) / total - 1;
    result += std::max(0L, k) * 10;
    return result;
  }

  int version_;
  int size_;
  Ecc ecl_;
  std::vector<bool> modules_;
  std::vector<bool> isFunction_;
};

void AppendBits(std::vector<bool>& bits, unsigned value, int count) {
  for (int i = count - 1; i >= 0; i--) bits.push_back(((value >> i) & 1) != 0);
}

}  // namespace

std::vector<bool> Encode(const std::string& utf8, Ecc ecc, int& outSize) {
  outSize = 0;
  int ver = 0;
  for (int v = 1; v <= 40; v++) {
    int countBits = v <= 9 ? 8 : 16;
    long used = 4 + countBits + static_cast<long>(utf8.size()) * 8;
    if (used <= static_cast<long>(NumDataCodewords(v, ecc)) * 8) { ver = v; break; }
  }
  if (ver == 0) return {};

  std::vector<bool> bits;
  AppendBits(bits, 4, 4);
  AppendBits(bits, static_cast<unsigned>(utf8.size()), ver <= 9 ? 8 : 16);
  for (unsigned char c : utf8) AppendBits(bits, c, 8);
  size_t capacity = static_cast<size_t>(NumDataCodewords(ver, ecc)) * 8;
  AppendBits(bits, 0, static_cast<int>(std::min<size_t>(4, capacity - bits.size())));
  AppendBits(bits, 0, static_cast<int>((8 - bits.size() % 8) % 8));
  for (unsigned pad = 0xEC; bits.size() < capacity; pad ^= 0xEC ^ 0x11) AppendBits(bits, pad, 8);

  std::vector<uint8_t> codewords(bits.size() / 8, 0);
  for (size_t i = 0; i < bits.size(); i++)
    if (bits[i]) codewords[i >> 3] |= static_cast<uint8_t>(1 << (7 - (i & 7)));

  Symbol s(ver, ecc, codewords);
  outSize = s.size();
  return s.modules();
}

}  // namespace qr
