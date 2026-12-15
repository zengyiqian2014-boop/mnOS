/* SPDX-License-Identifier: GPL-3.0-or-later
 * One-time password setup on the selected local console of the legacy RAM
 * image. The shell and other processes never receive the password. */
#define _GNU_SOURCE
#include <crypt.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

struct secrets {
    char first[CRYPT_MAX_PASSPHRASE_SIZE + 1];
    char second[CRYPT_MAX_PASSPHRASE_SIZE + 1];
    char random[16], salt[CRYPT_GENSALT_OUTPUT_SIZE];
    struct crypt_data hash;
};
static struct secrets data;

static int read_secret(const char *prompt, char *buf, size_t size) {
    if (dprintf(STDOUT_FILENO, "%s", prompt) < 0) return -1;
    ssize_t n;
    do n = read(STDIN_FILENO, buf, size); while (n < 0 && errno == EINTR);
    if (dprintf(STDOUT_FILENO, "\n") < 0 || n <= 0) return -1;
    /* Accept only complete lines. Never silently provision a prefix. */
    if (n >= (ssize_t)size || buf[n-1] != '\n' || memchr(buf, 0, (size_t)n)) return 0;
    buf[n-1] = 0;
    return n >= 13;
}

static int commit_password(void) {
    size_t offset = 0;
    while (offset < sizeof data.random) {
        ssize_t n = getrandom(data.random + offset, sizeof data.random - offset, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        offset += (size_t)n;
    }
    if (!crypt_gensalt_rn("$6$", 100000, data.random, sizeof data.random,
                          data.salt, sizeof data.salt)) return -1;
    char *encoded = crypt_r(data.first, data.salt, &data.hash);
    if (!encoded || strncmp(encoded, "$6$", 3)) return -1;

    /* Only the fixed, locked user entry of this image may be initialized.
     * A partially written shadow file is never visible to login. */
    FILE *old = fopen("/etc/shadow", "re");
    if (!old) return -1;
    char line[1024];
    const char *temp = "/etc/.mnos-enroll";
    int fd = open(temp, O_WRONLY|O_NOFOLLOW|O_CREAT|O_TRUNC|O_CLOEXEC, 0600);
    if (fd < 0) { fclose(old); return -1; }
    int found = 0, ok = 1;
    while (fgets(line, sizeof line, old)) {
        if (!strchr(line, '\n')) { ok = 0; break; }
        if (!strncmp(line, "user:!:", 7)) {
            ++found;
            ok = dprintf(fd, "user:%s%s", encoded, line + 6) > 0;
        } else {
            ok = dprintf(fd, "%s", line) > 0;
        }
        if (!ok) break;
    }
    explicit_bzero(line, sizeof line);
    if (ferror(old) || found != 1) ok = 0;
    if (fclose(old) || fsync(fd)) ok = 0;
    if (close(fd)) ok = 0;
    if (ok && !rename(temp, "/etc/shadow")) return 0;
    unlink(temp);
    return -1;
}

int main(void) {
    struct termios saved;
    struct rlimit no_core = {0, 0};
    if (getuid() || geteuid() || !isatty(STDOUT_FILENO) ||
        tcgetattr(STDIN_FILENO, &saved) || setrlimit(RLIMIT_CORE, &no_core)) return 1;
    umask(077);
    struct termios private = saved;
    private.c_lflag |= ICANON;
    private.c_lflag &= ~(ECHO|ECHONL|ISIG);
    private.c_iflag |= ICRNL;
    private.c_iflag &= ~(INLCR|IGNCR);
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &private)) return 1;
    puts("Create a password for this boot's non-root user account. Root is locked.");
    puts("Use at least 12 characters. The password is discarded on reboot.");
    fflush(stdout);
    int ok = 0;
    for (;;) {
        explicit_bzero(&data, sizeof data);
        int first = read_secret("New password: ", data.first, sizeof data.first);
        if (first < 0) break;
        if (!first) {
            tcflush(STDIN_FILENO, TCIFLUSH);
            dprintf(STDOUT_FILENO, "Use 12 to %d bytes and enter a complete line.\n", CRYPT_MAX_PASSPHRASE_SIZE - 1);
            continue;
        }
        int second = read_secret("Confirm password: ", data.second, sizeof data.second);
        if (second < 0) break;
        if (!second || strcmp(data.first, data.second)) {
            tcflush(STDIN_FILENO, TCIFLUSH);
            dprintf(STDOUT_FILENO, "Passwords do not match.\n");
            continue;
        }
        ok = commit_password() == 0;
        break;
    }
    explicit_bzero(&data, sizeof data);
    if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved) || !ok) return 1;
    puts("Password set. Sign in as user.");
    return 0;
}
