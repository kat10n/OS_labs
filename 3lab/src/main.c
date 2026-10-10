#include "msort.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int main(int argc, char *argv[])
{
    int threads = 0;
    long n = 1000000;
    int opt;

    /* -t N - максимум потоков одновременно, -n N - размер массива */
    while ((opt = getopt(argc, argv, "t:n:")) != -1) {
        switch (opt) {
        case 't': threads = atoi(optarg); break;
        case 'n': n = atol(optarg); break;
        default:  threads = 0; break;
        }
    }
    if (threads < 1 || n < 1) {
        fprintf(stderr, "Использование: %s -t ПОТОКИ [-n РАЗМЕР]\n", argv[0]);
        return EXIT_FAILURE;
    }

    int *arr = malloc(n * sizeof(int));
    if (arr == NULL) {
        perror("malloc");
        return EXIT_FAILURE;
    }
    srand(time(NULL));
    for (long i = 0; i < n; i++)
        arr[i] = rand();

    printf("PID %d, элементов: %ld, лимит потоков: %d\n", getpid(), n, threads);

    double t0 = now_ms();
    if (parallel_merge_sort(arr, n, threads) != 0) {
        free(arr);
        return EXIT_FAILURE;
    }
    double t1 = now_ms();

    for (long i = 1; i < n; i++) {
        if (arr[i - 1] > arr[i]) {
            fprintf(stderr, "Ошибка: массив не отсортирован\n");
            free(arr);
            return EXIT_FAILURE;
        }
    }

    printf("Время сортировки: %.3f мс\n", t1 - t0);
    free(arr);
    return EXIT_SUCCESS;
}
