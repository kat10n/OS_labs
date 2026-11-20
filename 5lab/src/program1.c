#include "contract.h"
#include <stdio.h>

int main(void) {
    int command, a, b;
    float left, right, step;
    while (scanf("%d", &command) == 1) {
        if (command == 1 && scanf("%f%f%f", &left, &right, &step) == 3) {
            if (step <= 0 || left > right || left + step == left)
                puts("Некорректный отрезок или шаг");
            else
                printf("%.6f\n", SinIntegral(left, right, step));
        } else if (command == 2 && scanf("%d%d", &a, &b) == 2) {
            if (a <= 0 || b <= 0) puts("Нужны натуральные числа");
            else printf("%d\n", GCF(a, b));
        } else {
            puts("Некорректная команда");
            break;
        }
    }
    return 0;
}
