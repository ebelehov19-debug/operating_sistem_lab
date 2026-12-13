#include "contracts.h"
#include <limits.h>


float Square(float A, float B)
{
    return A*B;
}

char *translation(long x)
{
    unsigned long ab = x < 0 ? 0UL - (unsigned long)x : (unsigned long)x;
    static char bin[sizeof(unsigned long)*8 + 2];
    char *p = bin + sizeof bin - 1;
    *p = '\0';
    do
    {
        *--p = ab%2 ? '1': '0';
        ab/=2;   
    }
    while(ab!=0);
    if (x < 0) 
    {
        *--p = '-';
    }
    return p;
}



