#include "contracts.h"
#include <stdio.h>

int main(void)
{
    int command;

    while (scanf("%d", &command) == 1) 
    {
        switch (command)
        {
        case 1:
        {
            float a, b;
            if (scanf("%f %f", &a, &b) != 2)
            {
                fprintf(stderr, "Введите две стороны после команды 1.\n");
                return 1;
            }

            if (a < 0.0f || b < 0.0f)
            {
                fprintf(stderr, "Длины сторон не могут быть отрицательными.\n");
                break;
            }
            printf("%g\n", Square(a, b));
            break;
        }

        case 2:
        {
            long x;
            if (scanf("%ld", &x) != 1)
            {
                fprintf(stderr, "Введите целое число после команды 2\n");
                return 1;
            }
            printf("%s\n", translation(x));
            break;
        }
        default:
            fprintf(stderr, "Неизвестная команда: %d\n", command);
            return 1;
        }
    }

    return 0;
}
