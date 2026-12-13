#include "montecarlo.h"

#include <limits.h>

static inline uint32_t pcg32_random(pcg32_t* rng) {
    uint64_t oldstate = rng->state;
    rng->state = oldstate * 6364136223846793005ULL + rng->inc;
    uint32_t xorshifted = ((oldstate >> 18u) ^ oldstate) >> 27u;
    uint32_t rot = oldstate >> 59u;
    return (xorshifted >> rot) | (xorshifted << ((-rot) & 31));
}

// Fast conversion to [0.0, 1.0) without division
static inline double pcg32_double(pcg32_t* rng) {
    return pcg32_random(rng) * 0x1.0p-32;
}

static void *monte_worker_loop(void *arg) {
    // init and setup
    MonteWorkerStats *stats = (MonteWorkerStats *)arg;
    MonteSim *sim = stats->sim;

    // Wait until initialization has created every worker or reported a failure.
    pthread_mutex_lock(&sim->est_guard);
    bool start = sim->worker_count != 0;
    pthread_mutex_unlock(&sim->est_guard);
    if (!start) {
        return NULL;
    }

    // shenanigans for thread local rng
    pcg32_t rng;
    rng.inc = ((uint64_t)(stats->sid + 1) << 1u) | 1u;
    rng.state = 0U;
    pcg32_random(&rng);
    rng.state += sim->seed + (uint64_t)stats->sid * 0x9E3779B97F4A7C15ULL;
    pcg32_random(&rng);

    // double barrier used so that monte_sim_init returning is an accurate measure of time to init
    // threads ready
    pthread_barrier_wait(&sim->warmup_barrier);
    // begin calculations
    pthread_barrier_wait(&sim->warmup_barrier);

    size_t chunk_size = sim->estimate_count / sim->worker_count;

    uint64_t inside = 0;

    for (uint64_t i = 0; i < chunk_size; i++) {
        double x = pcg32_double(&rng);
        double y = pcg32_double(&rng);
        if (x * x + y * y <= 1.0) {
            inside++;
        }
    }

    pthread_mutex_lock(&sim->est_guard);
    sim->total_inside += inside;
    pthread_mutex_unlock(&sim->est_guard);

    return NULL;
}

static void monte_sim_destroy(MonteSim *sim, size_t workers_deployed) {
    for (size_t i = 0; i < workers_deployed; i++) {
        pthread_join(sim->tids[i], NULL);
    }

    pthread_mutex_destroy(&sim->est_guard);
    pthread_barrier_destroy(&sim->warmup_barrier);
    free(sim->tids);
    sim->tids = NULL;
}

bool monte_sim_init(MonteSim *sim, size_t estimate_count, size_t worker_count, int seed) {
    if (!sim) {
        return false;
    }
    sim->tids = NULL;

    if (worker_count == 0 || worker_count > INT_MAX ||
        estimate_count == 0 || estimate_count % worker_count != 0) {
        fprintf(stderr, "estimate_count must be positive and divisible by worker_count\n");
        return false;
    }

    pthread_t *tids = calloc(worker_count, sizeof *tids);
    MonteWorkerStats *stats = calloc(worker_count, sizeof *stats);
    if (!tids || !stats) {
        free(tids);
        free(stats);
        return false;
    }
    if (pthread_mutex_init(&sim->est_guard, NULL) != 0) {
        free(tids);
        free(stats);
        return false;
    }
    if (pthread_barrier_init(&sim->warmup_barrier, NULL, (unsigned int)worker_count + 1) != 0) {
        pthread_mutex_destroy(&sim->est_guard);
        free(tids);
        free(stats);
        return false;
    }

    sim->tids = tids;
    sim->estimate_count = estimate_count;
    sim->worker_count = worker_count;
    sim->seed = seed;
    sim->total_inside = 0;

    pthread_mutex_lock(&sim->est_guard);
    for (size_t i = 0; i < worker_count; i++) {
        stats[i] = (MonteWorkerStats){.sim = sim, .sid = (int)i};
        if (pthread_create(&tids[i], NULL, monte_worker_loop, &stats[i]) != 0) {
            fprintf(stderr, "Failed to initialize a thread, aborting\n");
            sim->worker_count = 0;
            pthread_mutex_unlock(&sim->est_guard);
            monte_sim_destroy(sim, i);
            free(stats);
            return false;
        }
    }
    pthread_mutex_unlock(&sim->est_guard);

    // Each worker has read its startup data by the time it reaches this barrier.
    pthread_barrier_wait(&sim->warmup_barrier);
    free(stats);
    return true;
}

bool monte_estimate_pi(MonteSim *sim, double *estimate) {
    if (!sim || !sim->tids || !estimate) {
        return false;
    }

    pthread_barrier_wait(&sim->warmup_barrier);
    monte_sim_destroy(sim, sim->worker_count);
    *estimate = 4.0 * sim->total_inside / (double)sim->estimate_count;
    return true;
}
