#define _GNU_SOURCE
#include "io.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static int input[2] = {-1, -1}, output[2] = {-1, -1};
static pid_t children[2] = {-1, -1};
static size_t used[2], capacity[2];
static char *mapping[2];
static char *names[2], *line;
static pid_t owner;

static int close_fd(int *fd, const char *message)
{
    if (*fd < 0) return 0;
    int old = *fd;
    *fd = -1;
    if (close(old) < 0) { perror(message); return -1; }
    return 0;
}

static void cleanup(void)
{
    if (getpid() != owner) return;
    for (int i = 0; i < 2; ++i) {
        if (mapping[i] && munmap(mapping[i], capacity[i]) < 0) perror("munmap");
        close_fd(&input[i], "close input");
        close_fd(&output[i], "close output");
        if (children[i] > 0) {
            pid_t pid;
            do { pid = waitpid(children[i], NULL, 0); } while (pid < 0 && errno == EINTR);
            if (pid < 0) perror("waitpid cleanup");
        }
        free(names[i]);
    }
    free(line);
}

static void append(int index, const char *data, size_t size)
{
    if (!size) return;
    if (size > SIZE_MAX - used[index]) { errno = EOVERFLOW; die("input size"); }
    size_t needed = used[index] + size;
    if (needed > capacity[index]) {
        size_t next = capacity[index] ? capacity[index] : 4096;
        while (next < needed) {
            if (next > SIZE_MAX / 2) { next = needed; break; }
            next *= 2;
        }
        off_t length = (off_t)next;
        if (length < 0 || (uintmax_t)length != next) { errno = EOVERFLOW; die("file size"); }
        if (ftruncate(input[index], length) < 0) die("ftruncate");
        int allocation_error;
        do {
            allocation_error = posix_fallocate(input[index], (off_t)capacity[index],
                                                (off_t)(next - capacity[index]));
        } while (allocation_error == EINTR);
        if (allocation_error) { errno = allocation_error; die("posix_fallocate"); }
        if (mapping[index] && munmap(mapping[index], capacity[index]) < 0) die("munmap");
        mapping[index] = NULL;
        void *p = mmap(NULL, next, PROT_READ | PROT_WRITE, MAP_SHARED, input[index], 0);
        if (p == MAP_FAILED) die("mmap parent");
        mapping[index] = p;
        capacity[index] = next;
    }
    memcpy(mapping[index] + used[index], data, size);
    used[index] += size;
}

int main(void)
{
    owner = getpid();
    if (atexit(cleanup)) { fprintf(stderr, "Не удалось зарегистрировать очистку ресурсов\n"); return 1; }
    for (int fd = STDIN_FILENO; fd <= STDERR_FILENO; ++fd)
        if (fcntl(fd, F_GETFD) < 0) die("fcntl standard descriptor");
    fprintf(stderr, "[parent %ld] запущен\n", (long)owner);
    for (int i = 0; i < 2; ++i) {
        fprintf(stderr, "Введите имя файла для результатов child%d: ", i + 1);
        size_t cap = 0;
        ssize_t n = getline(&names[i], &cap, stdin);
        if (n < 0) {
            if (ferror(stdin) || !feof(stdin)) {
                if (!errno) errno = EIO;
                die("getline filename");
            }
            fprintf(stderr, "Не введено имя выходного файла\n"); return 1;
        }
        if (memchr(names[i], '\0', (size_t)n)) {
            fprintf(stderr, "Имя файла содержит нулевой байт\n"); return 1;
        }
        while (n && (names[i][n-1] == '\n' || names[i][n-1] == '\r')) names[i][--n] = 0;
        if (!n) { fprintf(stderr, "Имя выходного файла не должно быть пустым\n"); return 1; }
        output[i] = open(names[i], O_WRONLY | O_CREAT, 0644);
        if (output[i] < 0) die("open output");
    }
    struct stat a, b;
    if (fstat(output[0], &a) < 0 || fstat(output[1], &b) < 0) die("fstat");
    if (a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
        fprintf(stderr, "Для дочерних процессов нужны разные выходные файлы\n"); return 1;
    }
    for (int i = 0; i < 2; ++i) {
        if (ftruncate(output[i], 0) < 0) die("truncate output");
        char path[] = "/tmp/lab4-XXXXXX";
        input[i] = mkstemp(path);
        if (input[i] < 0) die("mkstemp");
    }
    fprintf(stderr, "[parent %ld] введите строки (Ctrl+D для завершения). "
                    "Строки длиннее 10 символов уходят в child2, остальные - в child1.\n",
                    (long)owner);
    size_t cap = 0;
    ssize_t n;
    while ((n = getline(&line, &cap, stdin)) >= 0) {
        size_t size = (size_t)n;
        if (size && line[size-1] == '\n') --size;
        size_t character_count = utf8_length(line, size);
        int index = character_count > 10;
        append(index, line, size);
        append(index, "\n", 1);
        fprintf(stderr, "[parent %ld] строка длиной %zu символов записана для child%d\n",
                        (long)owner, character_count, index + 1);
    }
    if (ferror(stdin) || !feof(stdin)) {
        if (!errno) errno = EIO;
        die("getline");
    }
    for (int i = 0; i < 2; ++i) {
        if (mapping[i]) {
            if (msync(mapping[i], capacity[i], MS_SYNC) < 0) die("msync");
            if (munmap(mapping[i], capacity[i]) < 0) die("munmap");
            mapping[i] = NULL;
        }
        if (ftruncate(input[i], (off_t)used[i]) < 0) die("ftruncate final");
    }
    char executable[4096];
    ssize_t length = readlink("/proc/self/exe", executable, sizeof executable - 1);
    if (length < 0) die("readlink");
    if ((size_t)length == sizeof executable - 1) { errno = ENAMETOOLONG; die("child path"); }
    executable[length] = 0;
    char *slash = strrchr(executable, '/');
    if (!slash || (size_t)(slash - executable) + sizeof "/child" > sizeof executable) {
        errno = ENAMETOOLONG; die("child path");
    }
    strcpy(slash, "/child");
    for (int i = 0; i < 2; ++i) {
        pid_t pid = fork();
        if (pid < 0) die("fork");
        if (!pid) {
            char fd[32];
            snprintf(fd, sizeof fd, "%d", input[i]);
            if (dup2(output[i], STDOUT_FILENO) < 0) { perror("dup2"); _exit(1); }
            for (int j = 0; j < 2; ++j) {
                if (j != i && close(input[j]) < 0) { perror("close unused input"); _exit(1); }
                if (close(output[j]) < 0) { perror("close inherited output"); _exit(1); }
            }
            execl(executable, "child", fd, (char *)NULL);
            perror("exec child"); _exit(1);
        }
        children[i] = pid;
        fprintf(stderr, "[parent %ld] создан child%d, pid=%ld\n",
                        (long)owner, i + 1, (long)pid);
    }
    int result = 0;
    for (int i = 0; i < 2; ++i) {
        if (close_fd(&input[i], "close input") < 0) result = 1;
        if (close_fd(&output[i], "close output") < 0) result = 1;
    }
    for (int i = 0; i < 2; ++i) {
        int status;
        pid_t pid;
        do { pid = waitpid(children[i], &status, 0); } while (pid < 0 && errno == EINTR);
        if (pid < 0) die("waitpid");
        children[i] = -1;
        if (WIFEXITED(status)) {
            fprintf(stderr, "[parent %ld] процесс child%d (pid %ld) завершился с кодом %d\n",
                    (long)owner, i + 1, (long)pid, WEXITSTATUS(status));
            if (WEXITSTATUS(status)) result = 1;
        } else {
            if (WIFSIGNALED(status))
                fprintf(stderr, "[parent %ld] процесс child%d (pid %ld) завершён сигналом %d\n",
                        (long)owner, i + 1, (long)pid, WTERMSIG(status));
            result = 1;
        }
    }
    fprintf(stderr, "[parent %ld] оба дочерних процесса завершены, выход\n", (long)owner);
    return result;
}
