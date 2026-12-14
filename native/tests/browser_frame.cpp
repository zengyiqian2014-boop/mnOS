// SPDX-License-Identifier: GPL-3.0-or-later
#include "browser_frame.hpp"
#include <iostream>
#include <sstream>

using mnos_test::BrowserFrame;

static void check(bool condition, const char *message) {
    if (!condition) throw std::runtime_error(message);
}

static bool observe(BrowserFrame &view, const std::string &data) {
    std::istringstream frame(data);
    return view.ready(frame);
}

static void invalid(BrowserFrame view, const std::string &data) {
    try {
        observe(view, data);
    } catch (const std::runtime_error &) {
        return;
    }
    throw std::runtime_error("invalid capture was accepted");
}

static void exercise(unsigned width, unsigned height, unsigned left, unsigned right, unsigned rows) {
    const unsigned x = 12, y = 8, stride = width + x + 16, lines = height + y + 16;
    const auto header = "P6\n" + std::to_string(stride) + " " + std::to_string(lines) + "\n255\n";
    const std::string blank = header + std::string(3 * stride * lines, '\0');
    auto draw = [&](unsigned first, unsigned second, unsigned tall, unsigned col,
                    unsigned top, bool swap = false, unsigned gap = 0) {
        auto image = blank;
        for (unsigned r = 0; r < tall; ++r) {
            for (unsigned c = 0; c < first + second; ++c) {
                unsigned i = (top + r) * stride + col + c + (c >= first ? gap : 0);
                image.replace(header.size() + 3 * i, 3,
                              (c < first) != swap ? "\xe3\x43\x97" : "\x59\xd6\xea", 3);
            }
        }
        return image;
    };
    BrowserFrame view(x, y, width, height);
    const auto painted = draw(left, right, rows, x + 3, y + 5);
    auto reject = [&](const std::string &frame) {
        check(!observe(view, frame) && !observe(view, frame) && !view.has_candidate(), "incomplete canvas");
    };
    reject(blank);
    // Both colors were already visible for 17 rows in an early AMD64 screen.
    reject(draw(left, right, 17, x, y));
    reject(draw(left, right, rows, x, y, true));
    reject(draw(left, right, rows, x, y, false, 1));
    reject(draw(left / 2, right, rows, x, y));
    reject(draw(left, right, rows, 0, 0));
    reject(draw(left, right, rows + 3, x, y));
    auto split = painted;
    split.replace(header.size() + 3 * stride * (y + rows / 2), 3 * stride, 3 * stride, '\0');
    reject(split);
    check(!observe(view, painted) && view.has_candidate(), "first paint");
    check(!observe(view, blank) && !observe(view, painted), "nonconsecutive paints");
    const auto moved = draw(left, right, rows, x + 4, y + 5);
    check(!observe(view, moved) && observe(view, moved), "moved canvas");
    const auto edge = draw(left, right, rows, x + width - left - right, y + height - rows);
    check(!observe(view, edge) && observe(view, edge), "viewport edge");
    invalid(view, "P3\n1 1\n255\n");
    invalid(view, painted.substr(0, painted.size() - 1));
    invalid(view, painted + "x");
    invalid(BrowserFrame(stride, y, width, height), painted);
}

int main() {
    exercise(545, 409, 107, 106, 75);
    exercise(545, 409, 106, 106, 74);
    exercise(510, 383, 100, 99, 70);
    exercise(510, 383, 100, 100, 69);
    std::cout << "BROWSER FRAME PASS full scaled canvas in two consecutive screenshots\n";
}
