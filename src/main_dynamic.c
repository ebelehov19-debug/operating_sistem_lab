#include "contracts.h"
#include <dlfcn.h>
#include <stdio.h>

typedef float (*SquareFunction)(float, float);
typedef char *(*TranslationFunction)(long);

struct Library
{
    void *handle;
    SquareFunction square;
    TranslationFunction translate;
};

static int load_library(const char *path, struct Library *library)
{
    void *handle = dlopen(path, RTLD_NOW);
    if (handle == NULL)
    {
        fprintf(stderr, "Не удалось загрузить %s: %s\n", path, dlerror());
        return 0;
    }

    SquareFunction square = (SquareFunction)dlsym(handle, "Square");
    TranslationFunction translate = (TranslationFunction)dlsym(handle, "translation");
    if (square == NULL || translate == NULL)
    {
        fprintf(stderr, "В %s должны быть функции Square и translation.\n", path);
        dlclose(handle);
        return 0;
    }

    *library = (struct Library){handle, square, translate};
    return 1;
}

int main(void)
{
    const char *paths[] = {"./libimplementation_1.so", "./libimplementation_2.so"};
    int current_library = 0;
    struct Library library;
    if (!load_library(paths[current_library], &library))
    {
        return 1;
    }

    int command;
    int result = 0;

    while (result == 0 && scanf("%d", &command) == 1) 
    {
        switch (command)
        {
        case 0:
        {
            int next_library = 1 - current_library;
            struct Library next;
            if (load_library(paths[next_library], &next))
            {
                dlclose(library.handle);
                library = next;
                current_library = next_library;
            }
            break;
        }
        case 1:
        {
            float a, b;
            if (scanf("%f %f", &a, &b) != 2)
            {
                fprintf(stderr, "Введите две стороны после команды 1.\n");
                result = 1;
                break;
            }
            if (a < 0.0f || b < 0.0f)
            {
                fprintf(stderr, "Длины сторон не могут быть отрицательными.\n");
                break;
            }
            printf("%g\n", library.square(a, b));
            break;
        }
        case 2:
        {
            long x;
            if (scanf("%ld", &x) != 1)
            {
                fprintf(stderr, "Введите целое число после команды 2.\n");
                result = 1;
                break;
            }
            printf("%s\n", library.translate(x));
            break;
        }

        default:
            fprintf(stderr, "Неизвестная команда: %d\n", command);
            result = 1;
            break;
        }
    }
    dlclose(library.handle);
    return result;
}
