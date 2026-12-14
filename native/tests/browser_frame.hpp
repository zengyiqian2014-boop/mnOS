// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <istream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace mnos_test {
// Firefox draws two adjacent 200 x 140 rectangles on a 1024 x 768 X11
// display. The native window scales the display to the guest viewport.
class BrowserFrame {
    using Span = std::array<unsigned, 3>; // left, color boundary, end
    using Bounds = std::array<unsigned, 5>;
    const unsigned x, y, width, height;
    std::optional<Bounds> previous;

    // Either rounding is possible depending on the first source pixel.
    static bool scaled(unsigned actual, unsigned source, unsigned extent, unsigned full) {
        const unsigned product = source * extent;
        return actual >= product / full && actual <= (product + full - 1) / full;
    }

    Span colors(const unsigned char *row) const {
        const auto pixel = [row](unsigned col) {
            const auto p = row + 3 * col;
            return (p[0] << 16) | (p[1] << 8) | p[2];
        };
        unsigned i = 0;
        while (i < width) {
            if (pixel(i) != 0xe34397) { ++i; continue; }
            const unsigned left = i;
            while (i < width && pixel(i) == 0xe34397) ++i;
            const unsigned middle = i;
            while (i < width && pixel(i) == 0x59d6ea) ++i;
            if (scaled(middle - left, 200, width, 1024) &&
                scaled(i - middle, 200, width, 1024) &&
                scaled(i - left, 400, width, 1024))
                return {left, middle, i};
        }
        return {};
    }

    std::optional<Bounds> capture(std::istream &image) const {
        std::string magic;
        unsigned w, h, peak;
        char separator;
        if (!(image >> magic >> w >> h >> peak) || magic != "P6" || !w || !h ||
            w > 8192 || h > 8192 || peak != 255 || !image.get(separator) ||
            (separator != '\n' && separator != ' ' && separator != '\t'))
            throw std::runtime_error("invalid browser PPM header");
        if (x >= w || y >= h || width < 6 || height < 6 || width > w - x || height > h - y)
            throw std::runtime_error("invalid browser viewport");

        std::vector<unsigned char> row(3 * w);
        Span last{};
        unsigned begin = y;
        std::optional<Bounds> found;
        auto finish = [&](unsigned end) {
            if (last[2] && scaled(end - begin, 140, height, 768))
                found = Bounds{last[0], last[1], last[2], begin, end};
        };
        for (unsigned line = 0; line < h; ++line) {
            if (!image.read(reinterpret_cast<char *>(row.data()), row.size()))
                throw std::runtime_error("truncated browser PPM");
            if (line < y || line >= y + height) continue;
            const auto span = colors(row.data() + 3 * x);
            if (span != last) {
                finish(line);
                last = span;
                begin = line;
            }
        }
        finish(y + height);
        if (image.peek() != std::char_traits<char>::eof() || image.bad())
            throw std::runtime_error("extra data in browser PPM");
        return found;
    }

public:
    BrowserFrame(unsigned left, unsigned top, unsigned w, unsigned h)
        : x(left), y(top), width(w), height(h) {}

    bool has_candidate() const { return previous.has_value(); }

    // QEMU can sample a partially repainted window. Require two consecutive
    // complete captures at the same position. The title bar may still change.
    bool ready(std::istream &image) {
        auto current = capture(image);
        const bool stable = current && current == previous;
        previous = current;
        return stable;
    }
};
} // namespace mnos_test
