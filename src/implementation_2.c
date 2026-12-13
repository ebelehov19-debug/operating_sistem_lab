#include "contracts.h"
#include <limits.h>

float Square(float A, float B)
{
    return A * B / 2.0f;
}

char *translation(long x)
{
    unsigned long ab = x < 0 ? 0UL - (unsigned long)x : (unsigned long)x;
    static char ternary[sizeof(unsigned long)*8 + 2];

    char *p = ternary + sizeof ternary - 1;
    *p = '\0';
    do
    {
        *--p = ab%3 == 0 ? '0' : (ab%3 == 1? '1' : '2');
        ab /= 3;
    } 
    while (ab!=0);
    if (x < 0) 
    {
        *--p = '-';
    }
    return p; 
}
