#ifndef IO_H
#define IO_H
#include <stddef.h>
void die(const char *message);
void write_all(int fd, const void *data, size_t size);
size_t utf8_length(const char *data, size_t size);
#endif
