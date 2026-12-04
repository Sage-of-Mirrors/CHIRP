#include "Cmpr.hpp"

#include <algorithm>
#include <limits>
#include <optional>

namespace chirp::gx::detail {
namespace {
using Color = std::array< u8, 4 >;
using Palette = std::array< Color, 4 >;

struct Endpoints {
  u16 first;
  u16 second;
};

u8 ExpandChannel(unsigned value, unsigned bits) {
  return (value << (8 - bits)) | (value >> (2 * bits - 8));
}

std::array< u8, 4 > ChannelPalette(u8 first, u8 second, bool fourColors) {
  if (fourColors)
    return {first, second, u8((5 * first + 3 * second) / 8), u8((3 * first + 5 * second) / 8)};
  const u8 middle = (first + second) / 2;
  return {first, second, middle, middle};
}

Palette MakePalette(Endpoints endpoints) {
  const bool fourColors = endpoints.first > endpoints.second;
  Palette palette{};
  for (unsigned c = 0; c < 3; ++c) {
    const unsigned bits = c == 1 ? 6 : 5;
    const unsigned shift = c == 0 ? 11 : c == 1 ? 5 : 0;
    const unsigned mask = (1u << bits) - 1;
    const auto values =
        ChannelPalette(ExpandChannel((endpoints.first >> shift) & mask, bits),
                       ExpandChannel((endpoints.second >> shift) & mask, bits), fourColors);
    for (unsigned i = 0; i < 4; ++i)
      palette[i][c] = values[i];
  }
  for (unsigned i = 0; i < 4; ++i)
    palette[i][3] = !fourColors && i == 3 ? 0 : 255;
  return palette;
}

struct Block {
  Endpoints endpoints;
  std::array< u8, 4 > rows;

  static Block Read(std::span< const u8 > bytes) {
    return {{u16(bytes[0] | bytes[1] << 8), u16(bytes[2] | bytes[3] << 8)},
            {bytes[4], bytes[5], bytes[6], bytes[7]}};
  }
  void Write(std::vector< u8 >& out) const {
    for (u16 endpoint : {endpoints.first, endpoints.second}) {
      out.push_back(u8(endpoint));
      out.push_back(u8(endpoint >> 8));
    }
    out.insert(out.end(), rows.begin(), rows.end());
  }
  unsigned Selector(unsigned x, unsigned y) const { return (rows[y] >> (2 * x)) & 3; }
};

template < typename Visit >
void VisitBlocks(std::span< const u8 > blocks, unsigned width, unsigned height, Visit visit) {
  for (unsigned y = 0; y < height; y += 4)
    for (unsigned x = 0; x < width; x += 4) {
      visit(Block::Read(blocks.first(8)), x, y);
      blocks = blocks.subspan(8);
    }
}

u16 Pack565(const Color& color) {
  return u16((color[0] >> 3) << 11 | (color[1] >> 2) << 5 | color[2] >> 3);
}

// With selectors fixed, each RGB565 channel can be solved independently. Choose the
// largest (or smallest) endpoint difference per channel to satisfy the packed block mode.
std::optional< Endpoints > MatchChannel(std::span< const Color > colors,
                                        const std::array< unsigned, 4 >& slots, unsigned channel,
                                        bool fourColors) {
  const unsigned bits = channel == 1 ? 6 : 5;
  const unsigned count = 1u << bits;
  // When an endpoint is visible, its expanded component determines its bits exactly.
  std::array< unsigned, 2 > begin{};
  std::array< unsigned, 2 > end{count, count};
  for (size_t i = 0; i < colors.size(); ++i) {
    const auto slot = slots[i];
    if (slot >= 2)
      continue;
    const auto value = colors[i][channel];
    begin[slot] = value >> (8 - bits);
    if (ExpandChannel(begin[slot], bits) != value)
      return {};
    end[slot] = begin[slot] + 1;
  }
  std::optional< Endpoints > best;
  int bestDifference = std::numeric_limits< int >::min();
  for (unsigned a = begin[0]; a < end[0]; ++a) {
    const u8 first = ExpandChannel(a, bits);
    for (unsigned b = begin[1]; b < end[1]; ++b) {
      const int difference = fourColors ? int(a) - int(b) : int(b) - int(a);
      if (difference <= bestDifference)
        continue;
      const auto palette = ChannelPalette(first, ExpandChannel(b, bits), fourColors);
      bool matches = true;
      for (size_t i = 0; i < colors.size(); ++i)
        if (palette[slots[i]] != colors[i][channel]) {
          matches = false;
          break;
        }
      if (matches) {
        best = Endpoints{u16(a), u16(b)};
        bestDifference = difference;
      }
    }
  }
  return best;
}

std::optional< Endpoints > FindExactEndpoints(std::span< const Color > colors) {
  if (colors.size() > 4)
    return {};
  for (bool fourColors : {false, true}) {
    std::array< unsigned, 4 > slots{0, 1, 2, 3};
    do {
      bool matchesAlpha = true;
      for (size_t i = 0; i < colors.size(); ++i)
        if (colors[i][3] != (!fourColors && slots[i] == 3 ? 0 : 255))
          matchesAlpha = false;
      if (!matchesAlpha)
        continue;
      Endpoints result{};
      bool matchesRgb = true;
      for (unsigned c = 0; c < 3; ++c) {
        auto pair = MatchChannel(colors, slots, c, fourColors);
        if (!pair) {
          matchesRgb = false;
          break;
        }
        const unsigned bits = c == 1 ? 6 : 5;
        result.first = u16((result.first << bits) | pair->first);
        result.second = u16((result.second << bits) | pair->second);
      }
      if (matchesRgb && (result.first > result.second) == fourColors)
        return result;
    } while (std::next_permutation(slots.begin(), slots.end()));
  }
  return {};
}

Block FitBlock(const std::array< Color, 16 >& pixels) {
  std::vector< Color > colors;
  for (auto pixel : pixels)
    if (std::ranges::find(colors, pixel) == colors.end())
      colors.push_back(pixel);
  Block best{};
  int bestError = std::numeric_limits< int >::max();
  const bool transparent = std::ranges::any_of(colors, [](Color c) { return c[3] == 0; });
  auto tryEndpoints = [&](Endpoints pair) {
    if (transparent && pair.first > pair.second)
      return;
    const auto palette = MakePalette(pair);
    Block block{pair, {}};
    int error = 0;
    for (unsigned i = 0; i < pixels.size(); ++i) {
      int distance = std::numeric_limits< int >::max();
      unsigned selector = 0;
      for (unsigned j = 0; j < 4; ++j) {
        if (palette[j][3] != pixels[i][3])
          continue;
        int rgbError = 0;
        for (unsigned c = 0; c < 3; ++c) {
          const int difference = pixels[i][c] - palette[j][c];
          rgbError += difference * difference;
        }
        if (rgbError < distance) {
          distance = rgbError;
          selector = j;
        }
      }
      error += distance;
      if (error >= bestError)
        return;
      block.rows[i / 4] |= u8(selector << (2 * (i % 4)));
    }
    bestError = error;
    best = block;
  };
  for (const auto& a : colors)
    for (const auto& b : colors) {
      tryEndpoints({Pack565(a), Pack565(b)});
      if (bestError == 0)
        return best;
    }
  if (auto exact = FindExactEndpoints(colors))
    tryEndpoints(*exact);
  return best;
}
} // namespace

bool HasColoredTransparency(std::span< const u8 > blocks, unsigned width, unsigned height) {
  bool found = false;
  VisitBlocks(blocks, width, height, [&](const Block& block, unsigned x, unsigned y) {
    if (found || block.endpoints.first > block.endpoints.second || block.endpoints.second == 0)
      return;
    for (unsigned row = 0; row < std::min(4u, height - y); ++row)
      for (unsigned col = 0; col < std::min(4u, width - x); ++col)
        if (block.Selector(col, row) == 3)
          found = true;
  });
  return found;
}

std::vector< u8 > DecodeCmprLevel(std::span< const u8 > blocks, unsigned width, unsigned height) {
  std::vector< u8 > rgba(size_t(width) * height * 4);
  VisitBlocks(blocks, width, height, [&](const Block& block, unsigned x, unsigned y) {
    const auto palette = MakePalette(block.endpoints);
    for (unsigned row = 0; row < std::min(4u, height - y); ++row)
      for (unsigned col = 0; col < std::min(4u, width - x); ++col) {
        const size_t pos = (size_t(y + row) * width + x + col) * 4;
        std::ranges::copy(palette[block.Selector(col, row)], rgba.begin() + pos);
      }
  });
  return rgba;
}

std::vector< u8 > EncodeCmprLevel(std::span< const u8 > rgba, unsigned width, unsigned height) {
  std::vector< u8 > blocks;
  for (unsigned y = 0; y < height; y += 4)
    for (unsigned x = 0; x < width; x += 4) {
      std::array< Color, 16 > pixels;
      for (unsigned row = 0; row < 4; ++row)
        for (unsigned col = 0; col < 4; ++col) {
          // Replicate edge texels into the unused part of a partial block.
          const auto pos =
              (size_t(std::min(y + row, height - 1)) * width + std::min(x + col, width - 1)) * 4;
          auto& pixel = pixels[4 * row + col];
          std::ranges::copy(rgba.subspan(pos, 4), pixel.begin());
          pixel[3] = pixel[3] < 128 ? 0 : 255;
        }
      FitBlock(pixels).Write(blocks);
    }
  return blocks;
}
} // namespace chirp::gx::detail
