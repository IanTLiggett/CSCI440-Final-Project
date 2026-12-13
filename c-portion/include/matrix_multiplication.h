#ifndef MATRIXMULTIPLICATION
#define MATRIXMULTIPLICATION

#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>

typedef struct MatrixMult MatrixMult;
typedef struct MatrixWorkerStats MatrixWorkerStats;

struct MatrixMult {
    pthread_t *tids;
    MatrixWorkerStats *w_stats;
    size_t worker_count;

    double *matrix_a;
    double *matrix_b;
    double *matrix_c;

    size_t height_a;
    size_t shared_axis;
    size_t width_b;

    pthread_mutex_t warmup_guard;
    pthread_barrier_t warmup_barrier;
};

bool matrix_init(MatrixMult *mult, size_t height_a, size_t shared_axis, size_t width_b,
                 size_t worker_count);
void matrix_process(MatrixMult *mult);
void matrix_destroy(MatrixMult *mult);

#endif
