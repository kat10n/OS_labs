#ifndef MSORT_H
#define MSORT_H

#include <stddef.h>

/*
 * Параллельная сортировка слиянием массива arr длины n.
 * max_threads - максимум потоков, работающих одновременно (включая главный).
 * Возвращает 0 при успехе, -1 при ошибке.
 */
int parallel_merge_sort(int *arr, size_t n, int max_threads);

#endif
