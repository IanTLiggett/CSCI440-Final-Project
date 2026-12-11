#include "montecarlo.h"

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

void *conway_worker_loop(void *arg) {
    MonteWorkerStats *stats = (MonteWorkerStats *)arg;
    MonteSim *sim = stats->sim;

    pcg32_t rng;
    rng.inc = ((uint64_t)(stats->sid + 1) << 1u) | 1u;
    rng.state = 0U;
    pcg32_random(&rng);
    rng.state += sim->seed + (uint64_t)stats->sid * 0x9E3779B97F4A7C15ULL;
    pcg32_random(&rng);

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

bool monte_estimate_pi(double *estimate, size_t estimate_count, size_t worker_count, int seed) {
    if (estimate_count % worker_count != 0) {
        fprintf(stderr, "estimate_count must be integer divisible by worker_count\n");
        return false;
    }
    
    MonteSim sim;
    sim.tids = malloc(sizeof(pthread_t) * worker_count);
    sim.estimate_count = estimate_count;
    sim.worker_count = worker_count;
    sim.seed = seed;
    sim.total_inside = 0;
    pthread_mutex_init(&sim.est_guard, NULL);

    MonteWorkerStats *stats_l = malloc(sizeof(MonteWorkerStats) * worker_count);

    for (size_t i = 0; i < worker_count; i++) {
        stats_l[i] = (MonteWorkerStats){
            .sim = &sim,
            .sid = i
        };
        if (pthread_create(&sim.tids[i], NULL, conway_worker_loop, &stats_l[i]) != 0) {
            for (size_t j = 0; j < i; j++) {
                fprintf(stderr, "Failed to initialize a thread, aborting\n");
                pthread_join(sim.tids[i], NULL);
            }

            pthread_mutex_destroy(&sim.est_guard);
            free(sim.tids);

            return false;
        }
    }

    for (size_t i = 0; i < worker_count; i++) {
        pthread_join(sim.tids[i], NULL);
    }

    *estimate = 4.0 * ((double)sim.total_inside / (double)estimate_count);

    pthread_mutex_destroy(&sim.est_guard);
    free(sim.tids);
    free(stats_l);

    return true;
}
