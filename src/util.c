#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#include "core.h"

void sb_addn(sbuf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1) cap *= 2;
        char *p = realloc(b->s, cap);
        if (!p) return;
        b->s = p, b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void sb_add(sbuf *b, const char *s) { sb_addn(b, s, strlen(s)); }

void sb_addf(sbuf *b, const char *fmt, ...)
{
    char small[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(small, sizeof(small), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n < sizeof(small)) {
        sb_addn(b, small, (size_t)n);
        return;
    }
    char *big = malloc((size_t)n + 1);
    if (!big) return;
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    sb_addn(b, big, (size_t)n);
    free(big);
}

void sb_free(sbuf *b)
{
    free(b->s);
    b->s = NULL, b->len = b->cap = 0;
}

void sb_clear(sbuf *b)
{
    b->len = 0;
    if (b->s) b->s[0] = 0;
}

char *sh_quote(const char *s, char *out, size_t cap)
{
    size_t o = 0;
    if (cap < 3) return NULL;
    out[o++] = '\'';
    for (; *s; s++) {
        if (*s == '\'') {
            if (o + 5 >= cap) return NULL;
            memcpy(out + o, "'\\''", 4);
            o += 4;
        } else {
            if (o + 2 >= cap) return NULL;
            out[o++] = *s;
        }
    }
    out[o++] = '\'';
    out[o] = 0;
    return out;
}

int read_file(const char *path, sbuf *out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) sb_addn(out, buf, n);
    fclose(f);
    if (!out->s) sb_add(out, "");
    return 0;
}

int write_file(const char *path, const char *data, int mode)
{
    char tmp[1100];
    snprintf(tmp, sizeof(tmp), "%s.tmp%d", path, (int)getpid());
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return -1;
    size_t len = strlen(data), off = 0;
    while (off < len) {
        ssize_t w = write(fd, data + off, len - off);
        if (w <= 0) {
            close(fd);
            unlink(tmp);
            return -1;
        }
        off += (size_t)w;
    }
    fchmod(fd, (mode_t)mode);
    close(fd);
    return rename(tmp, path);
}

int mkdirs(const char *path, int mode)
{
    char p[1024];
    snprintf(p, sizeof(p), "%s", path);
    for (char *s = p + 1; *s; s++) {
        if (*s != '/') continue;
        *s = 0;
        if (mkdir(p, (mode_t)mode) && errno != EEXIST) return -1;
        *s = '/';
    }
    if (mkdir(p, (mode_t)mode) && errno != EEXIST) return -1;
    return 0;
}

void random_hex(char *out, int nbytes)
{
    unsigned char raw[64];
    if (nbytes > 64) nbytes = 64;
    int fd = open("/dev/urandom", O_RDONLY);
    ssize_t got = fd >= 0 ? read(fd, raw, (size_t)nbytes) : -1;
    if (fd >= 0) close(fd);
    if (got != nbytes) {
        struct timeval tv;
        gettimeofday(&tv, NULL);
        srand((unsigned)(tv.tv_usec ^ tv.tv_sec ^ getpid()));
        for (int i = 0; i < nbytes; i++) raw[i] = (unsigned char)(rand() & 255);
    }
    for (int i = 0; i < nbytes; i++) sprintf(out + i * 2, "%02x", raw[i]);
    out[nbytes * 2] = 0;
}

long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}
