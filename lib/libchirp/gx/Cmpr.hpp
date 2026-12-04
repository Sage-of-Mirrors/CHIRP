#pragma once

#include "libchirp/ChirpCommon.hpp"
#include <span>
#include <vector>

namespace chirp::gx::detail {
// Blocks are in DDS scan order with little-endian endpoints and low-bit-first selectors.
bool HasColoredTransparency(std::span< const u8 > blocks, unsigned width, unsigned height);
std::vector< u8 > DecodeCmprLevel(std::span< const u8 > blocks, unsigned width, unsigned height);
std::vector< u8 > EncodeCmprLevel(std::span< const u8 > rgba, unsigned width, unsigned height);
} // namespace chirp::gx::detail
