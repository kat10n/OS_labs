#include "contract.h"
#include <math.h>

float SinIntegral(float A, float B, float e) {
    float result = 0;
    for (double x = A; x < B; x += e) {
        double width = fmin(e, B - x);
        result += sin(x) * width;
    }
    return result;
}

int GCF(int A, int B) {
    while (B != 0) {
        int rest = A % B;
        A = B;
        B = rest;
    }
    return A;
}
