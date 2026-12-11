#ifndef CONWAY
#define CONWAY

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <pthread.h>
#include <stdbool.h>

typedef struct ConwaySim ConwaySim;
typedef struct ConwayWorkerStats ConwayWorkerStats;

struct ConwaySim {
    uint64_t *buf_a;
    uint64_t *buf_b;
    
    size_t active_w;
    size_t active_h;
    size_t active_words;
    size_t stride;
    size_t total_rows;
    
    pthread_t *workers;
    ConwayWorkerStats *worker_stats;
    size_t worker_count;
    
    pthread_barrier_t start_barrier;
    pthread_barrier_t end_barrier;
    
    bool shutdown;
    bool debug;
};

struct ConwayWorkerStats {
    ConwaySim *sim;
    size_t start_row;
    size_t end_row;
};

bool conway_sim_init(ConwaySim *sim, size_t row_words, size_t row_count, size_t worker_count, bool debug);
void conway_sim_destroy(ConwaySim *sim, int workers_deployed);

void conway_set_cell(ConwaySim *sim, size_t x, size_t y);
void conway_simulate(ConwaySim *sim, size_t generations);
void conway_print(const ConwaySim *sim);

#endif
