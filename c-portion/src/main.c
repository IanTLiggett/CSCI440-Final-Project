#include "conway.h"
#include "montecarlo.h"
#include "timing.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOGICAL_THREADS 6
#define ACTUAL_CORES 3

typedef struct {
    CoreStatsPerc core_stats;
    double elapsed_time;
    size_t generations;
    double cells_calculated;
    double cells_per_second;
} ConwayRunStats;

void write_conway_stats(ConwayRunStats *stats) {

}

static void run_conway(const size_t counts[], size_t runs) {
    // warmup and sleep 0.1 seconds to recover
    ConwaySim sim;
    conway_sim_init(&sim, 100, ACTUAL_CORES * 1000, ACTUAL_CORES, false);
    conway_simulate(&sim, 1000);
    usleep(100000);

    for (size_t i = 0; i < runs; i++) {
        
        CoreStats cpu_start[LOGICAL_THREADS], cpu_end[LOGICAL_THREADS];
        int cores_recorded = cpu_record_state(cpu_start, LOGICAL_THREADS);
        struct timespec start, end;
        clock_gettime(CLOCK_MONOTONIC, &start);
        
        ConwaySim sim;
        conway_sim_init(&sim, 100, ACTUAL_CORES * 1000, ACTUAL_CORES, false);
        
        conway_set_cell(&sim, 20, 20);
        conway_set_cell(&sim, 21, 20);
        conway_set_cell(&sim, 22, 20);
        conway_set_cell(&sim, 20, 21);
        conway_set_cell(&sim, 21, 21);
        conway_set_cell(&sim, 22, 21);
        conway_set_cell(&sim, 20, 22);
        conway_set_cell(&sim, 21, 22);
        conway_set_cell(&sim, 22, 22);
        
        conway_simulate(&sim, generations);
        
        clock_gettime(CLOCK_MONOTONIC, &end);
        cpu_record_state(cpu_end, LOGICAL_THREADS);
        
        double elapsed_time = elapsed_s(start, end);
        double cells_calculated = (double)sim.active_w * 64 * sim.active_h * generations;

        CoreStats cpu_diff[LOGICAL_THREADS];
        cpu_get_diff(cpu_diff, cpu_start, cpu_end, cores_recorded);
        CoreStatsPerc cpu_diff_perc[LOGICAL_THREADS];
        cpu_get_percentages(cpu_diff_perc, cpu_diff, cores_recorded);

        printf("Cores: %d\n", cores_recorded);
        cpu_print_state_perc(cpu_diff_perc, cores_recorded);

        printf("Simulation construction and generations: %.2fs\n", elapsed_time);
        printf("Cell updates / second: %f\n", cells_calculated / elapsed_time);
        
        conway_sim_destroy(&sim, -1);
    }
}

static int run_monte(size_t counts[], size_t runs) {
    for (size_t i = 0; i < runs; i++) {
        
    }

    const size_t max_samples_per_worker = SIZE_MAX / LOGICAL_THREADS;
    if (samples_per_worker > max_samples_per_worker) {
        fprintf(stderr, "Monte samples per worker must be at most %zu.\n",
                max_samples_per_worker);
        return EXIT_FAILURE;
    }
    size_t estimate_count = samples_per_worker * LOGICAL_THREADS;

    CoreStats cpu_start[LOGICAL_THREADS], cpu_end[LOGICAL_THREADS];
    int cores_recorded = cpu_record_state(cpu_start, LOGICAL_THREADS);
    struct timespec t_start, t_end;
    clock_gettime(CLOCK_MONOTONIC, &t_start);

    double estimate;
    if (!monte_estimate_pi(&estimate, estimate_count, LOGICAL_THREADS, 1)) {
        fprintf(stderr, "Monte estimate failed!\n");
        return EXIT_FAILURE;
    }

    clock_gettime(CLOCK_MONOTONIC, &t_end);
    cpu_record_state(cpu_end, LOGICAL_THREADS);

    double elapsed_time = elapsed_s(t_start, t_end);
    CoreStats cpu_diff[LOGICAL_THREADS];
    cpu_get_diff(cpu_diff, cpu_start, cpu_end, cores_recorded);
    CoreStatsPerc cpu_diff_perc[LOGICAL_THREADS];
    cpu_get_percentages(cpu_diff_perc, cpu_diff, cores_recorded);
    
    printf("Cores: %d\n", cores_recorded);
    cpu_print_state_perc(cpu_diff_perc, cores_recorded);

    printf("Estimate: %f\n", estimate);
    printf("Time taken: %f\n", elapsed_time);
    return EXIT_SUCCESS;
}

static int usage_error(const char *program, const char *message) {
    fprintf(stderr, "%s\nUsage: %s [conway <generations> | monte <samples-per-worker>]\n"
                    "       %s <conway|monte> <runs> <count>... <output-path>\n",
            message, program, program);
    return EXIT_FAILURE;
}

static size_t parse_positive_count(const char *arg) {
    size_t digit_count = strspn(arg, "0123456789");
    if (digit_count == 0 || arg[digit_count] != '\0') {
        return 0;
    }

    errno = 0;
    uintmax_t count = strtoumax(arg, NULL, 10);
    if (errno == ERANGE || count > SIZE_MAX) {
        return 0;
    }
    return (size_t)count;
}

int main(int argc, char *argv[]) {
    if (argc == 1) {
        const size_t counts[] = {1000000000};
        return run_monte(counts, 1);
    }
    if (argc < 3 || argc == 4) {
        return usage_error(argv[0], "Expected an algorithm and a count, or batch arguments.");
    }

    bool is_monte = strcmp(argv[1], "monte") == 0;
    if (!is_monte && strcmp(argv[1], "conway") != 0) {
        return usage_error(argv[0], "Unknown algorithm.");
    }

    int first_count = 2;
    int end_count = argc;
    if (argc > 3) {
        size_t runs = parse_positive_count(argv[2]);
        if (runs != (size_t)(argc - 4)) {
            return usage_error(argv[0], "Expected one count per run, followed by an output path.");
        }
        first_count = 3;
        end_count = argc - 1;
        const char *output_path = argv[end_count];
        (void)output_path;
    }

    size_t runs = (size_t)(end_count - first_count);
    size_t *counts = calloc(runs, sizeof *counts);
    if (!counts) {
        perror("Could not allocate run counts");
        return EXIT_FAILURE;
    }

    size_t max_count = is_monte ? SIZE_MAX / LOGICAL_THREADS : SIZE_MAX;
    for (size_t i = 0; i < runs; i++) {
        counts[i] = parse_positive_count(argv[first_count + i]);
        if (counts[i] == 0 || counts[i] > max_count) {
            free(counts);
            return usage_error(argv[0], "Each count must be a positive decimal integer in range.");
        }
    }

    int result = EXIT_SUCCESS;
    if (is_monte) {
        result = run_monte(counts, runs);
    } else {
        run_conway(counts, runs);
    }
    free(counts);
    return result;
}
