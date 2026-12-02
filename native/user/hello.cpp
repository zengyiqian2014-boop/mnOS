// SPDX-License-Identifier: GPL-3.0-or-later
// Freestanding C++: original mnOS ABI, no Linux ABI or standard library.
#include "api.h"

template <size_t N> class Message {
    const char (&text)[N];
public:
    constexpr explicit Message(const char (&value)[N]) : text(value) {}
    bool print() const { return native_write(text, N - 1) == static_cast<int64_t>(N - 1); }
};

extern "C" [[noreturn]] void _start() {
    const Message message("CPP: native C++ program executed\n");
    native_exit(message.print() ? 0 : 1);
}
