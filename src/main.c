#include "lab.h"
#include <inttypes.h>
#include <math.h>
#include <stdio.h>

int32_t main(int32_t argc, char **argv)
{
    Options options;
    uint64_t hits;
    uint32_t actual_threads;
    double seconds, p, square_area, area, exact, error, center, half, denom;
    const double z = 1.959963984540054;
    int32_t parsed = parse_options(argc, argv, &options);
    if (parsed != 0) return parsed > 0 ? 0 : 2;
    if (!run_parallel(&options, &hits, &seconds, &actual_threads)) return 3;
    p = (double)hits / (double)options.samples;
    square_area = 4.0 * options.radius * options.radius;
    area = square_area * p;
    exact = acos(-1.0) * options.radius * options.radius;
    error = fabs(area - exact) / exact;

    denom = 1.0 + z * z / (double)options.samples;
    center = (p + z * z / (2.0 * (double)options.samples)) / denom;
    half = z * sqrt(p * (1.0 - p) / (double)options.samples +
                    z * z / (4.0 * (double)options.samples * (double)options.samples)) / denom;
    printf("Результат:\n"
           "радиус=%.17g\n"
           "точек=%" PRIu64 "\n"
           "начальное значение генератора=%" PRIu64 "\n"
           "максимум потоков=%" PRIu32 "\n"
           "использовано потоков=%" PRIu32 "\n"
           "попаданий=%" PRIu64 "\n"
           "площадь=%.17g\n"
           "точная площадь=%.17g\n"
           "относительная ошибка (доля)=%.9g\n"
           "нижняя граница 95%% интервала=%.17g\n"
           "верхняя граница 95%% интервала=%.17g\n"
           "время=%.9f с\n",
           options.radius, options.samples, options.seed, options.threads,
           actual_threads, hits, area, exact, error,
           square_area * fmax(0.0, center - half),
           square_area * fmin(1.0, center + half), seconds);
    if (ferror(stdout) || fflush(stdout) == EOF) {
        fprintf(stderr, "ERROR: stdout write failed.\n");
        return 4;
    }
    return 0;
}
