#include "contract.h"
#include <dlfcn.h>
#include <stdio.h>

int main(void) {
    const char *paths[] = {"./lib1.so", "./lib2.so"};
    int current = 0, command, a, b;
    float left, right, step;
    void *library = dlopen(paths[current], RTLD_NOW);
    if (!library) { fprintf(stderr, "%s\n", dlerror()); return 1; }

    while (scanf("%d", &command) == 1) {
        if (command == 0) {
            int next = 1 - current;
            void *new_library = dlopen(paths[next], RTLD_NOW);
            if (!new_library) { fprintf(stderr, "%s\n", dlerror()); continue; }
            dlclose(library);
            library = new_library;
            current = next;
            printf("Библиотека %d\n", current + 1);
        } else if (command == 1 && scanf("%f%f%f", &left, &right, &step) == 3) {
            float (*integral)(float, float, float) = dlsym(library, "SinIntegral");
            if (!integral) { fprintf(stderr, "%s\n", dlerror()); break; }
            if (step <= 0 || left > right || left + step == left)
                puts("Некорректный отрезок или шаг");
            else printf("%.6f\n", integral(left, right, step));
        } else if (command == 2 && scanf("%d%d", &a, &b) == 2) {
            int (*gcf)(int, int) = dlsym(library, "GCF");
            if (!gcf) { fprintf(stderr, "%s\n", dlerror()); break; }
            if (a <= 0 || b <= 0) puts("Нужны натуральные числа");
            else printf("%d\n", gcf(a, b));
        } else {
            puts("Некорректная команда");
            break;
        }
    }
    dlclose(library);
    return 0;
}
