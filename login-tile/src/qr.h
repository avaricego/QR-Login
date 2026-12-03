// qr.h - small QR Code generator (byte mode, versions 1-40)
// Based on the public algorithm described by Project Nayuki (MIT license).
#pragma once
#include <string>
#include <vector>

namespace qr {

enum Ecc { LOW = 0, MEDIUM = 1, QUARTILE = 2, HIGH = 3 };

// Returns the module grid: grid[y * size + x] = true for dark. size is written to outSize.
// Returns an empty vector if the text is too long.
std::vector<bool> Encode(const std::string& utf8, Ecc ecc, int& outSize);

}  // namespace qr
