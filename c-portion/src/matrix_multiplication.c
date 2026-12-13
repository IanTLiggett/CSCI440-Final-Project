#include "matrix_multiplication.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

struct MatrixWorkerStats {
    MatrixMult *mult;
    size_t start;
    size_t end;
};

static void *matrix_worker_loop(void *arg) {
    MatrixWorkerStats *stats = arg;
    MatrixMult *mult = stats->mult;

    // Wait until initialization has created every worker or reported a failure.
    pthread_mutex_lock(&mult->warmup_guard);
    bool start = mult->worker_count != 0;
    pthread_mutex_unlock(&mult->warmup_guard);
    if (!start) {
        return NULL;
    }

    pthread_barrier_wait(&mult->warmup_barrier); // workers ready
    pthread_barrier_wait(&mult->warmup_barrier); // begin calculation

    for (size_t i = stats->start; i < stats->end; i++) {
        const double *row_a = mult->matrix_a + i * mult->shared_axis;
        double *row_c = mult->matrix_c + i * mult->width_b;
        for (size_t k = 0; k < mult->shared_axis; k++) {
            const double *row_b = mult->matrix_b + k * mult->width_b;
            for (size_t j = 0; j < mult->width_b; j++) {
                row_c[j] += row_a[k] * row_b[j];
            }
        }
    }

    return NULL;
}

static double *matrix_alloc(size_t rows, size_t cols) {
    if (cols == 0 || rows > SIZE_MAX / sizeof(double) / cols) {
        return NULL;
    }
    return malloc(rows * cols * sizeof(double));
}

static void matrix_randomize_ab(MatrixMult *mult) {
    // Use the same input values for every run of a given size.
    uint32_t state = 1;
    for (size_t i = 0; i < mult->height_a * mult->shared_axis; i++) {
        state = state * 1664525u + 1013904223u;
        mult->matrix_a[i] = (double)((state >> 24) + 1);
    }
    for (size_t i = 0; i < mult->shared_axis * mult->width_b; i++) {
        state = state * 1664525u + 1013904223u;
        mult->matrix_b[i] = (double)((state >> 24) + 1);
    }
}

void matrix_destroy(MatrixMult *mult) {
    pthread_mutex_destroy(&mult->warmup_guard);
    pthread_barrier_destroy(&mult->warmup_barrier);
    free(mult->tids);
    free(mult->w_stats);
    free(mult->matrix_a);
    free(mult->matrix_b);
    free(mult->matrix_c);
}

bool matrix_init(MatrixMult *mult, size_t height_a, size_t shared_axis, size_t width_b, size_t worker_count) {
    if (worker_count == 0 || height_a % worker_count != 0) {
        fprintf(stderr, "Matrix A row count must be divisible by a positive worker count.\n");
        return false;
    }
    if (pthread_mutex_init(&mult->warmup_guard, NULL) != 0) {
        return false;
    }
    if (pthread_barrier_init(&mult->warmup_barrier, NULL, (unsigned int)worker_count + 1) != 0) {
        pthread_mutex_destroy(&mult->warmup_guard);
        return false;
    }

    mult->worker_count = worker_count;
    mult->height_a = height_a;
    mult->shared_axis = shared_axis;
    mult->width_b = width_b;
    mult->matrix_a = matrix_alloc(height_a, shared_axis);
    mult->matrix_b = matrix_alloc(shared_axis, width_b);
    mult->matrix_c = matrix_alloc(height_a, width_b);
    mult->tids = calloc(worker_count, sizeof *mult->tids);
    mult->w_stats = calloc(worker_count, sizeof *mult->w_stats);
    if (!mult->matrix_a || !mult->matrix_b || !mult->matrix_c || !mult->tids || !mult->w_stats) {
        matrix_destroy(mult);
        return false;
    }

    matrix_randomize_ab(mult);
    for (size_t i = 0; i < height_a * width_b; i++) {
        mult->matrix_c[i] = 0.0;
    }

    size_t rows_per_worker = height_a / worker_count;
    size_t start = 0;

    pthread_mutex_lock(&mult->warmup_guard);
    for (size_t i = 0; i < worker_count; i++) {
        size_t end = start + rows_per_worker;
        mult->w_stats[i] = (MatrixWorkerStats){
            .mult = mult, 
            .start = start,
            .end = end
        };
        if (pthread_create(&mult->tids[i], NULL, matrix_worker_loop, &mult->w_stats[i]) != 0) {
            mult->worker_count = 0;
            pthread_mutex_unlock(&mult->warmup_guard);
            for (size_t j = 0; j < i; j++) {
                pthread_join(mult->tids[j], NULL);
            }
            matrix_destroy(mult);
            return false;
        }
        start = end;
    }
    pthread_mutex_unlock(&mult->warmup_guard);
    pthread_barrier_wait(&mult->warmup_barrier);

    return true;
}

void matrix_process(MatrixMult *mult) {
    pthread_barrier_wait(&mult->warmup_barrier);
    for (size_t i = 0; i < mult->worker_count; i++) {
        pthread_join(mult->tids[i], NULL);
    }
}
