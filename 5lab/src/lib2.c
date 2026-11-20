#include "contract.h"
#include <math.h>

float SinIntegral(float A, float B, float e) {
    float result = 0;
    for (double x = A; x < B; x += e) {
        double width = fmin(e, B - x);
        result += (sin(x) + sin(x + width)) * width / 2;
    }
    return result;
}

int GCF(int A, int B) {
    int result = 1;
    for (long long i = 2; i <= A && i <= B; ++i)
        if (A % i == 0 && B % i == 0)
            result = i;
    return result;
}
