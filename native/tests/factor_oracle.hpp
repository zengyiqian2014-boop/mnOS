// SPDX-License-Identifier: GPL-3.0-or-later
// Independent host-side QR decoder and OpenSSL authenticator used by both VM tests.
#pragma once
#include <array>
#include <ctime>
#include <openssl/hmac.h>
static std::string scan(const fs::path &path) {
    int pipefd[2];
    require(!pipe(pipefd), "QR pipe");
    pid_t child = fork();
    require(child >= 0, "QR fork");
    if (child == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], 1) < 0)
            _exit(127);
        close(pipefd[1]);
        execlp("zbarimg", "zbarimg", "--quiet", "--raw", path.c_str(), (char *)0);
        _exit(127);
    }
    close(pipefd[1]);
    std::string result;
    char bytes[1024];
    ssize_t n;
    while ((n = read(pipefd[0], bytes, sizeof bytes)) > 0) {
        result.append(bytes, size_t(n));
        require(result.size() < 4096, "QR result size");
    }
    close(pipefd[0]);
    int status;
    require(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0,
            "QR screenshot did not decode");
    return result;
}
static std::array<uint8_t, 32> seed(const std::string &uri) {
    require(uri.find("otpauth://totp/mnOS:demo?") == 0 &&
                uri.find("algorithm=SHA1") != std::string::npos,
            "Authenticator URI parameters");
    size_t begin = uri.find("secret=");
    require(begin != std::string::npos, "QR has no key");
    begin += 7;
    size_t end = uri.find('&', begin);
    require(end - begin == 52, "QR key length");
    std::array<uint8_t, 32> result{};
    uint32_t value = 0;
    unsigned bits = 0, at = 0;
    const std::string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    for (size_t i = begin; i < end; ++i) {
        auto digit = alphabet.find(uri[i]);
        require(digit != std::string::npos, "QR base32");
        value = (value << 5) | uint32_t(digit);
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            require(at < 32, "QR key bounds");
            result[at++] = uint8_t(value >> bits);
        }
    }
    require(at == 32, "QR seed bytes");
    return result;
}
static std::string otp(const std::array<uint8_t, 32> &key, uint64_t &last) {
    while (uint64_t(std::time(nullptr)) / 30 <= last)
        std::this_thread::sleep_for(200ms);
    last = uint64_t(std::time(nullptr)) / 30;
    uint8_t counter[8], digest[EVP_MAX_MD_SIZE];
    unsigned length;
    for (unsigned i = 0; i < 8; ++i)
        counter[7 - i] = uint8_t(last >> (8 * i));
    require(HMAC(EVP_sha1(), key.data(), 32, counter, 8, digest, &length) && length == 20,
            "OpenSSL HMAC");
    unsigned at = digest[19] & 15;
    uint32_t n = ((uint32_t(digest[at]) & 127) << 24) | (uint32_t(digest[at + 1]) << 16) |
                 (uint32_t(digest[at + 2]) << 8) | digest[at + 3];
    char text[7];
    snprintf(text, sizeof text, "%06u", n % 1000000);
    OPENSSL_cleanse(digest, sizeof digest);
    return text;
}
