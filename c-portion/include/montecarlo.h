#ifndef MONTECARLO
#define MONTECARLO

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include <pthread.h>
#include <stdbool.h>

// Thread-local PCG32 state
typedef struct {
    uint64_t state;
    uint64_t inc;
} pcg32_t;

typedef struct MonteSim MonteSim;
typedef struct MonteWorkerStats MonteWorkerStats;

struct MonteSim {
    pthread_t *tids;
    size_t estimate_count;
    size_t worker_count;
    int seed;
    
    double total_inside;
    pthread_mutex_t est_guard;
    pthread_barrier_t warmup_barrier;
};

struct MonteWorkerStats {
    MonteSim *sim;
    int sid;
};

/* Initialize the workers and leave them waiting until the estimate begins. */
bool monte_sim_init(MonteSim *sim, size_t estimate_count, size_t worker_count, int seed);
/* Run the estimate and release the initialized simulation's resources. */
bool monte_estimate_pi(MonteSim *sim, double *estimate);

#endif
