#include "msort.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Куски меньше этого размера сортируем в текущем потоке:
 * создать поток дороже, чем отсортировать маленький кусок. */
#define PAR_THRESHOLD 8192

/* Аргумент нового потока: какой диапазон [lo, hi) ему сортировать. */
typedef struct {
    int *arr;
    int *tmp;
    size_t lo;
    size_t hi;
} task_t;

/* Сколько потоков сейчас работает (вместе с главным) и лимит из -t.
 * g_active меняют разные потоки, поэтому он защищён мьютексом. */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_active;
static int g_max;

/* Занять место под новый поток: 1 - получилось, 0 - лимит исчерпан. */
static int try_acquire_slot(void)
{
    int ok = 0;
    pthread_mutex_lock(&g_lock);
    if (g_active < g_max) {
        g_active++;
        ok = 1;
    }
    pthread_mutex_unlock(&g_lock);
    return ok;
}

static void release_slot(void)
{
    pthread_mutex_lock(&g_lock);
    g_active--;
    pthread_mutex_unlock(&g_lock);
}

/* Слить отсортированные [lo, mid) и [mid, hi) через буфер tmp. */
static void merge(int *arr, int *tmp, size_t lo, size_t mid, size_t hi)
{
    size_t i = lo, j = mid, k = lo;
    while (i < mid && j < hi)
        tmp[k++] = (arr[i] <= arr[j]) ? arr[i++] : arr[j++];
    while (i < mid)
        tmp[k++] = arr[i++];
    while (j < hi)
        tmp[k++] = arr[j++];
    memcpy(arr + lo, tmp + lo, (hi - lo) * sizeof(int));
}

static void sort_range(int *arr, int *tmp, size_t lo, size_t hi);

/* Функция, которую выполняет новый поток. */
static void *worker(void *p)
{
    task_t *t = p;
    sort_range(t->arr, t->tmp, t->lo, t->hi);
    return NULL;
}

/*
 * Рекурсивная сортировка [lo, hi).
 * Левую половину отдаём новому потоку (если лимит позволяет),
 * правую сортируем сами, потом ждём поток (join) и сливаем половины.
 * Половины не пересекаются, поэтому потоки не мешают друг другу.
 */
static void sort_range(int *arr, int *tmp, size_t lo, size_t hi)
{
    if (hi - lo < 2)
        return;

    size_t mid = lo + (hi - lo) / 2;
    task_t left = { arr, tmp, lo, mid };
    pthread_t th;
    int spawned = 0;

    if (hi - lo >= PAR_THRESHOLD && try_acquire_slot()) {
        if (pthread_create(&th, NULL, worker, &left) == 0)
            spawned = 1;
        else
            release_slot();   /* поток не создался - сортируем сами */
    }

    if (!spawned)
        sort_range(arr, tmp, lo, mid);
    sort_range(arr, tmp, mid, hi);

    if (spawned) {
        pthread_join(th, NULL);
        release_slot();   /* только после join: поток точно завершён */
    }

    merge(arr, tmp, lo, mid, hi);
}

int parallel_merge_sort(int *arr, size_t n, int max_threads)
{
    int *tmp = malloc(n * sizeof(int));
    if (tmp == NULL) {
        perror("malloc");
        return -1;
    }

    g_max = max_threads;
    g_active = 1;   /* главный поток уже работает */

    sort_range(arr, tmp, 0, n);

    free(tmp);
    return 0;
}
