#include "lab.h"
#include <errno.h>
#include <float.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int32_t parse_uint(const char *text, uint64_t *value)
{
    char *end;
    uint64_t number;
    const char *p;
    if (!*text) return 0;
    for (p = text; *p; ++p) if (*p < '0' || *p > '9') return 0;
    errno = 0;
    number = (uint64_t)strtoumax(text, &end, 10);
    if (errno || *end) return 0;
    *value = number;
    return 1;
}

static int32_t invalid_argument(const char *argument)
{
    fprintf(stderr, "ERROR: invalid, duplicate or incomplete argument: %s\n", argument);
    return -1;
}

void print_usage(const char *program)
{
    printf("Usage: %s --radius R --threads T [--samples N] [--seed S]\n"
           "       [--quiet]\n"
           "  R: positive finite radius, decimal dot\n"
           "  T: maximum TOTAL threads, including main (1..4096)\n"
           "  N: samples (default 1000000, 1..9223372036854775807)\n"
           "  S: unsigned 64-bit seed (default 17)\n"
           "  --quiet: omit per-thread logs for benchmarking\n", program);
}

int32_t parse_options(int32_t argc, char **argv, Options *o)
{
    int32_t i, have_radius = 0, have_threads = 0;
    uint32_t seen = 0;
    *o = (Options){0.0, UINT64_C(1000000), UINT64_C(17), 0, 0};
    for (i = 1; i < argc; ++i) {
        const char *key = argv[i];
        uint64_t value;
        uint32_t bit;
        if (!strcmp(key, "--help") || !strcmp(key, "-h")) {
            print_usage(argv[0]);
            return 1;
        }
        if (!strcmp(key, "--quiet")) {
            if (o->quiet) return invalid_argument(argv[i]);
            o->quiet = 1;
            continue;
        }
        if (!strcmp(key, "--radius") || !strcmp(key, "-r")) bit = 1;
        else if (!strcmp(key, "--threads") || !strcmp(key, "-t")) bit = 2;
        else if (!strcmp(key, "--samples") || !strcmp(key, "-n")) bit = 4;
        else if (!strcmp(key, "--seed")) bit = 8;
        else return invalid_argument(argv[i]);
        if ((seen & bit) || i + 1 >= argc) return invalid_argument(argv[i]);
        seen |= bit;
        ++i;
        if (bit == 1) {
            char *end;
            double square_area;
            errno = 0;
            o->radius = strtod(argv[i], &end);
            square_area = 4.0 * o->radius * o->radius;
            if (errno || end == argv[i] || *end ||
                !(o->radius > 0.0 && o->radius <= DBL_MAX) ||
                !(square_area > 0.0 && square_area <= DBL_MAX))
                return invalid_argument(argv[i]);
            have_radius = 1;
        } else {
            if (!parse_uint(argv[i], &value)) return invalid_argument(argv[i]);
            if (bit == 2) {
                if (!value || value > 4096) return invalid_argument(argv[i]);
                o->threads = (uint32_t)value;
                have_threads = 1;
            } else if (bit == 4) {
                if (!value || value > UINT64_MAX / 2) return invalid_argument(argv[i]);
                o->samples = value;
            } else if (bit == 8) o->seed = value;
        }
    }
    if (!have_radius || !have_threads) {
        fprintf(stderr, "ERROR: --radius and --threads are required.\n");
        return -1;
    }
    return 0;
}
