#include "io.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

void die(const char *message)
{
    perror(message);
    exit(EXIT_FAILURE);
}

void write_all(int fd, const void *data, size_t size)
{
    const char *p = data;
    while (size) {
        ssize_t n = write(fd, p, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { if (!n) errno = EIO; die("write"); }
        p += n;
        size -= (size_t)n;
    }
}

size_t utf8_length(const char *data, size_t size)
{
    size_t count = 0;
    for (size_t i = 0; i < size; ++i)
        if (((unsigned char)data[i] & 0xc0) != 0x80) ++count;
    return count;
}
