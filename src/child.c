#include "io.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 2) { fprintf(stderr, "Использование: child дескриптор-файла\n"); return 1; }
    char *end;
    errno = 0;
    long value = strtol(argv[1], &end, 10);
    if (errno || !*argv[1] || *end || value < 0 || value > INT_MAX) return 1;
    int fd = (int)value;
    struct stat info;
    if (fstat(fd, &info) < 0) die("fstat input");
    if (info.st_size < 0 || (uintmax_t)info.st_size > SIZE_MAX) { errno = EOVERFLOW; die("input size"); }
    size_t size = (size_t)info.st_size;
    fprintf(stderr, "[child pid=%ld] запущен, результат записывается в стандартный вывод\n",
                    (long)getpid());
    if (size) {
        const char *data = mmap(NULL, size, PROT_READ, MAP_SHARED, fd, 0);
        if (data == MAP_FAILED) die("mmap child");
        char buffer[4096];
        size_t used = 0;
        for (size_t i = 0; i < size; ++i) {
            if (i == 0 || data[i - 1] == '\n')
                fprintf(stderr, "[child pid=%ld] -> \"", (long)getpid());
            if (data[i] == '\n') {
                write_all(STDOUT_FILENO, buffer, used);
                write_all(STDOUT_FILENO, "\n", 1);
                write_all(STDERR_FILENO, buffer, used);
                fprintf(stderr, "\"\n");
                used = 0;
                continue;
            }
            if (data[i] && strchr("aeiouAEIOU", data[i])) continue;
            buffer[used++] = data[i];
            if (used == sizeof buffer) {
                write_all(STDOUT_FILENO, buffer, used);
                write_all(STDERR_FILENO, buffer, used);
                used = 0;
            }
        }
        write_all(STDOUT_FILENO, buffer, used);
        write_all(STDERR_FILENO, buffer, used);
        if (data[size - 1] != '\n') fprintf(stderr, "\"\n");
        if (munmap((void *)data, size) < 0) die("munmap child");
    }
    if (close(fd) < 0) die("close input");
    if (close(STDOUT_FILENO) < 0) die("close output");
    fprintf(stderr, "[child pid=%ld] обработка завершена, завершаюсь\n", (long)getpid());
    return 0;
}
