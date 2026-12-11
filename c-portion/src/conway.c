#include "conway.h"

static inline void half_adder(uint64_t a, uint64_t b, uint64_t *sum, uint64_t *carry) {
    *sum = a ^ b;
    *carry = a & b;
}

static inline void full_adder(uint64_t a, uint64_t b, uint64_t cin, uint64_t *sum, uint64_t *carry) {
    uint64_t s = a ^ b;
    *sum = s ^ cin;
    *carry = (a & b) | (s & cin);
}

static inline uint64_t step_64(uint64_t center, uint64_t nw, uint64_t n, uint64_t ne, uint64_t w, uint64_t e, uint64_t sw, uint64_t s, uint64_t se) {
    uint64_t s0, c0, s1, c1, s2, c2;
    full_adder(nw, n, ne, &s0, &c0);
    full_adder(w, e, sw, &s1, &c1);
    half_adder(s, se, &s2, &c2);
    
    uint64_t b0, c3;
    full_adder(s0, s1, s2, &b0, &c3);
    
    uint64_t s3, c4, b1, c5, b2, b3;
    full_adder(c0, c1, c2, &s3, &c4);
    half_adder(s3, c3, &b1, &c5);
    half_adder(c4, c5, &b2, &b3);
    
    return ~b3 & ~b2 & b1 & (b0 | center);
}

void compute_rows(const uint64_t * restrict buf_a, uint64_t *buf_b, size_t start_row, size_t end_row, size_t stride, size_t active_words) {
    for (size_t y = start_row; y < end_row; y++) {
        const uint64_t *up = buf_a + (y - 1) * stride;
        const uint64_t *mid = buf_a + y * stride;
        const uint64_t *down = buf_a + (y + 1) * stride;
        uint64_t *dst = buf_b + y * stride;
        
        uint64_t up_l = up[0], up_c = up[1];
        uint64_t mid_l = mid[0], mid_c = mid[1];
        uint64_t down_l = down[0], down_c = down[1];
        
        for (size_t x = 1; x <= active_words; x++) {
            uint64_t up_r = up[x + 1];
            uint64_t mid_r = mid[x + 1];
            uint64_t down_r = down[x + 1];
            
            uint64_t nw = (up_c >> 1) | (up_l << 63);
            uint64_t n = up_c;
            uint64_t ne = (up_c << 1) | (up_r >> 63);
            
            uint64_t w = (mid_c >> 1) | (mid_l << 63);
            uint64_t e = (mid_c << 1) | (mid_r >> 63);
            
            uint64_t sw = (down_c >> 1) | (down_l << 63);
            uint64_t s = down_c;
            uint64_t se = (down_c << 1) | (down_r >> 63);
            
            dst[x] = step_64(mid_c, nw, n, ne, w, e, sw, s, se);
            
            up_l = up_c; up_c = up_r;
            mid_l = mid_c; mid_c = mid_r;
            down_l = down_c; down_c = down_r;
        }
    }
}

void *worker_loop(void *arg) {
    ConwayWorkerStats *stats = (ConwayWorkerStats *)arg;
    ConwaySim *sim = stats->sim;
    
    while (true) {
        pthread_barrier_wait(&sim->start_barrier);
        
        if (sim->shutdown) break;
        
        compute_rows(sim->buf_a, sim->buf_b, stats->start_row, stats->end_row, sim->stride, sim->active_words);
        
        pthread_barrier_wait(&sim->end_barrier);
    }
    
    return NULL;
}

void swap_buffers(ConwaySim *sim) {
    uint64_t *tmp = sim->buf_a;
    sim->buf_a = sim->buf_b;
    sim->buf_b = tmp;
}

void conway_simulate(ConwaySim *sim, size_t generations) {
    if (sim->debug) {
        printf("Beginning simulation of %ld generations\n", generations);
        fflush(stdout);
    }
    
    pthread_barrier_wait(&sim->start_barrier);
    for (size_t i = 0; i < generations - 1; i++) {
        pthread_barrier_wait(&sim->end_barrier);
        
        swap_buffers(sim);
        
        if (sim->debug) {
            printf("Completed generation %ld\n", i);
            fflush(stdout);
        }
        
        pthread_barrier_wait(&sim->start_barrier);
    }
    pthread_barrier_wait(&sim->end_barrier);
    
    swap_buffers(sim);
    
    if (sim->debug) {
        printf("Completed generation %ld\n", generations - 1);
        printf("Finished simulation of %ld generations\n", generations);
        fflush(stdout);
    }
}

// pass -1 to wait on all threads
void conway_sim_destroy(ConwaySim *sim, int workers_deployed) {
    if (!sim || !sim->workers) {
        return;
    }
    
    if (sim->debug) {
        printf("Beginning destruction of simulation\n");
        fflush(stdout);
    }
    
    sim->shutdown = true;
    
    if (workers_deployed == -1) {
        workers_deployed = sim->worker_count;
    } else {
        pthread_barrier_destroy(&sim->start_barrier);
        pthread_barrier_init(&sim->start_barrier, NULL, workers_deployed + 1);
    }
    
    pthread_barrier_wait(&sim->start_barrier);
    
    for (size_t i = 0; i < (size_t)workers_deployed; i++) {
        pthread_join(sim->workers[i], NULL);
    }
    
    pthread_barrier_destroy(&sim->start_barrier);
    pthread_barrier_destroy(&sim->end_barrier);
    
    free(sim->workers);
    sim->workers = NULL;
    free(sim->worker_stats);
    free(sim->buf_a);
    free(sim->buf_b);
    
    if (sim->debug) {
        printf("Finished destruction of simulation\n");
        fflush(stdout);
    }
}

bool conway_sim_init(ConwaySim *sim, size_t row_words, size_t row_count, size_t worker_count, bool debug) { 
    if (row_count % worker_count != 0) {
        fprintf(stderr, "row_count %ld is not cleanly divisible by worker count %ld\n", row_count, worker_count);
        return false;
    }
    
    sim->debug = debug;
    
    sim->active_w = row_words;
    sim->active_h = row_count;
    
    sim->active_words = row_words;
    
    size_t raw_words = sim->active_words + 2;
    sim->stride = (raw_words + 7) & ~(size_t)7;
    
    sim->total_rows = row_count + 2;
    
    pthread_barrier_init(&sim->start_barrier, NULL, worker_count + 1);
    pthread_barrier_init(&sim->end_barrier, NULL, worker_count + 1);
    
    size_t total_bytes = sim->total_rows * sim->stride * sizeof(uint64_t);
    sim->buf_a = (uint64_t *)aligned_alloc(64, total_bytes);
    sim->buf_b = (uint64_t *)aligned_alloc(64, total_bytes);
    
    memset(sim->buf_a, 0, total_bytes);
    memset(sim->buf_b, 0, total_bytes);
    
    sim->shutdown = false;
    
    sim->workers = malloc(sizeof(pthread_t) * worker_count);    
    sim->worker_stats = malloc(sizeof(ConwayWorkerStats) * worker_count);
    sim->worker_count = worker_count;
    
    for (size_t i = 0; i < worker_count; i++) {
        size_t assigned_rows = sim->active_h / worker_count;
        size_t start_row = 1 + i * assigned_rows;
        size_t end_row = start_row + assigned_rows;
        
        sim->worker_stats[i] = (ConwayWorkerStats){
            .sim = sim,
            .start_row = start_row,
            .end_row = end_row,
        };
        
        if (pthread_create(&sim->workers[i], NULL, worker_loop, &sim->worker_stats[i]) != 0) {
            conway_sim_destroy(sim, i);
            
            return false;
        }
    }
    
    return true;
}

void conway_set_cell(ConwaySim *sim, size_t x, size_t y) {
    size_t row = y + 1;
    size_t word_idx = (x / 64) + 1;
    
    uint64_t bit_mask = 1ULL << (63 - (x % 64));
    
    sim->buf_a[row * sim->stride + word_idx] |= bit_mask;
}

void conway_print(const ConwaySim *sim) {
    for (size_t y = 0; y < sim->active_h; y++) {
        const uint64_t *row = sim->buf_a + (y + 1) * sim->stride + 1;
        
        for (size_t x = 0; x < sim->active_w * 64; x++) {
            bool alive = (row[x / 64] >> (63 - x % 64)) & 1;
            putchar(alive ? '#' : '.');
        }
        
        putchar('\n');
    }
    
    fflush(stdout);
}
