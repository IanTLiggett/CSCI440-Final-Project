#include "conway.h"
#include "matrix_multiplication.h"
#include "montecarlo.h"
#include "timing.h"

#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#define LOGICAL_THREADS 6
#define ACTUAL_CORES 3

typedef enum {
    ALGORITHM_CONWAY,
    ALGORITHM_MONTE,
    ALGORITHM_MATRIX
} Algorithm;

typedef struct {
    CoreStatsPerc sim_cpu[LOGICAL_THREADS];
    double init_seconds;
    double sim_seconds;
    double cells_calculated;
    double cells_per_second;
    size_t samples_calculated;
    double pi_estimate;
} RunStats;

static bool run_conway(const size_t counts[], RunStats stats[], size_t runs, bool noisy) {
    // warmup
    ConwaySim warmup;
    if (!conway_sim_init(&warmup, 100, ACTUAL_CORES * 1000, ACTUAL_CORES, false)) {
        fprintf(stderr, "Conway warmup failed!\n");
        return false;
    }
    conway_simulate(&warmup, 1000);
    conway_sim_destroy(&warmup, -1);

    for (size_t i = 0; i < runs; i++) {
        size_t generations = counts[i];
        RunStats *run = &stats[i];

        CoreStats cpu_sim_start[LOGICAL_THREADS], cpu_sim_end[LOGICAL_THREADS];
        struct timespec t_init_start, t_init_end, t_sim_start, t_sim_end;

        clock_gettime(CLOCK_MONOTONIC, &t_init_start);
        
        ConwaySim sim;
        if (!conway_sim_init(&sim, 100, ACTUAL_CORES * 1000, ACTUAL_CORES, false)) {
            fprintf(stderr, "Conway initialization failed!\n");
            return false;
        }
        
        conway_set_cell(&sim, 20, 20);
        conway_set_cell(&sim, 21, 20);
        conway_set_cell(&sim, 22, 20);
        conway_set_cell(&sim, 20, 21);
        conway_set_cell(&sim, 21, 21);
        conway_set_cell(&sim, 22, 21);
        conway_set_cell(&sim, 20, 22);
        conway_set_cell(&sim, 21, 22);
        conway_set_cell(&sim, 22, 22);

        clock_gettime(CLOCK_MONOTONIC, &t_init_end);

        int cores_recorded = cpu_record_state(cpu_sim_start, LOGICAL_THREADS);
        clock_gettime(CLOCK_MONOTONIC, &t_sim_start);

        conway_simulate(&sim, generations);

        clock_gettime(CLOCK_MONOTONIC, &t_sim_end);
        int cores_at_end = cpu_record_state(cpu_sim_end, LOGICAL_THREADS);
        if (cores_at_end < cores_recorded) {
            cores_recorded = cores_at_end;
        }

        run->init_seconds = elapsed_s(t_init_start, t_init_end);
        run->sim_seconds = elapsed_s(t_sim_start, t_sim_end);
        run->cells_calculated = (double)sim.active_w * 64 * sim.active_h * generations;
        run->cells_per_second = run->cells_calculated / run->sim_seconds;
        CoreStats cpu_sim_diff[LOGICAL_THREADS];
        cpu_get_diff(cpu_sim_diff, cpu_sim_start, cpu_sim_end, cores_recorded);
        cpu_get_percentages(run->sim_cpu, cpu_sim_diff, cores_recorded);

        if (noisy) {
            printf("Cores: %d\n", cores_recorded);
            printf("Initialization time: %f\n", run->init_seconds);
            printf("Simulation time: %f\n", run->sim_seconds);
            printf("Cell updates / second: %f\n", run->cells_per_second);
            cpu_print_state_perc(run->sim_cpu, cores_recorded);
        }
        
        conway_sim_destroy(&sim, -1);
    }
    return true;
}

static bool run_monte(const size_t counts[], RunStats stats[], size_t runs, bool noisy) {
    // warmup
    const size_t warmup_samples = 1000000000;
    MonteSim warmup;
    double tmp_estimate;
    if (!monte_sim_init(&warmup, warmup_samples - warmup_samples % ACTUAL_CORES,
                        ACTUAL_CORES, 1) || !monte_estimate_pi(&warmup, &tmp_estimate)) {
        fprintf(stderr, "Monte warmup failed!\n");
        return false;
    }

    // runs
    for (size_t i = 0; i < runs; i++) {
        RunStats *run = &stats[i];
        run->samples_calculated = counts[i] * ACTUAL_CORES;

        CoreStats cpu_sim_start[LOGICAL_THREADS], cpu_sim_end[LOGICAL_THREADS];
        struct timespec t_init_start, t_init_end, t_sim_start, t_sim_end;

        clock_gettime(CLOCK_MONOTONIC, &t_init_start);

        MonteSim sim;
        if (!monte_sim_init(&sim, run->samples_calculated, ACTUAL_CORES, 1)) {
            fprintf(stderr, "Monte initialization failed!\n");
            return false;
        }

        clock_gettime(CLOCK_MONOTONIC, &t_init_end);

        int cores_recorded = cpu_record_state(cpu_sim_start, LOGICAL_THREADS);
        clock_gettime(CLOCK_MONOTONIC, &t_sim_start);

        if (!monte_estimate_pi(&sim, &run->pi_estimate)) {
            fprintf(stderr, "Monte estimate failed!\n");
            return false;
        }

        clock_gettime(CLOCK_MONOTONIC, &t_sim_end);
        int cores_at_end = cpu_record_state(cpu_sim_end, LOGICAL_THREADS);
        if (cores_at_end < cores_recorded) {
            cores_recorded = cores_at_end;
        }

        run->init_seconds = elapsed_s(t_init_start, t_init_end);
        run->sim_seconds = elapsed_s(t_sim_start, t_sim_end);
        CoreStats cpu_sim_diff[LOGICAL_THREADS];
        cpu_get_diff(cpu_sim_diff, cpu_sim_start, cpu_sim_end, cores_recorded);
        cpu_get_percentages(run->sim_cpu, cpu_sim_diff, cores_recorded);

        if (noisy) {
            printf("Cores: %d\n", cores_recorded);
            printf("Initialization time: %f\n", run->init_seconds);
            printf("Simulation time: %f\n", run->sim_seconds);
            printf("Estimate: %f\n", run->pi_estimate);
            cpu_print_state_perc(run->sim_cpu, cores_recorded);
        }
    }
    return true;
}

static bool run_matrix(const size_t counts[], RunStats stats[], size_t runs, bool noisy) {
    MatrixMult warmup;
    const size_t warmup_side = 667 * ACTUAL_CORES;
    if (!matrix_init(&warmup, warmup_side, warmup_side, warmup_side, ACTUAL_CORES)) {
        fprintf(stderr, "Matrix warmup failed!\n");
        return false;
    }
    matrix_process(&warmup);
    matrix_destroy(&warmup);

    for (size_t i = 0; i < runs; i++) {
        size_t side = counts[i];
        RunStats *run = &stats[i];

        CoreStats cpu_sim_start[LOGICAL_THREADS], cpu_sim_end[LOGICAL_THREADS];
        struct timespec t_init_start, t_init_end, t_calc_start, t_calc_end;

        clock_gettime(CLOCK_MONOTONIC, &t_init_start);

        MatrixMult mult;
        if (!matrix_init(&mult, side, side, side, ACTUAL_CORES)) {
            fprintf(stderr, "Matrix initialization failed!\n");
            return false;
        }

        clock_gettime(CLOCK_MONOTONIC, &t_init_end);

        int cores_recorded = cpu_record_state(cpu_sim_start, LOGICAL_THREADS);
        clock_gettime(CLOCK_MONOTONIC, &t_calc_start);

        matrix_process(&mult);

        clock_gettime(CLOCK_MONOTONIC, &t_calc_end);
        int cores_at_end = cpu_record_state(cpu_sim_end, LOGICAL_THREADS);
        if (cores_at_end < cores_recorded) {
            cores_recorded = cores_at_end;
        }

        run->init_seconds = elapsed_s(t_init_start, t_init_end);
        run->sim_seconds = elapsed_s(t_calc_start, t_calc_end);
        CoreStats cpu_sim_diff[LOGICAL_THREADS];
        cpu_get_diff(cpu_sim_diff, cpu_sim_start, cpu_sim_end, cores_recorded);
        cpu_get_percentages(run->sim_cpu, cpu_sim_diff, cores_recorded);

        if (noisy) {
            printf("Cores: %d\n", cores_recorded);
            printf("Matrix A: %zux%zu\n", mult.height_a, mult.shared_axis);
            printf("Matrix B: %zux%zu\n", mult.shared_axis, mult.width_b);
            printf("Initialization time: %f\n", run->init_seconds);
            printf("Calculation time: %f\n", run->sim_seconds);
            cpu_print_state_perc(run->sim_cpu, cores_recorded);
        }

        matrix_destroy(&mult);
    }
    return true;
}

static bool write_run_stats(const char *path, Algorithm algorithm, const size_t counts[],
                            RunStats stats[], size_t runs) {
    FILE *csv = fopen(path, "a");
    if (!csv) {
        perror(path);
        return false;
    }

    long length;
    if (flock(fileno(csv), LOCK_EX) == -1 || fseek(csv, 0, SEEK_END) != 0 ||
        (length = ftell(csv)) < 0) {
        perror(path);
        fclose(csv);
        return false;
    }

    if (length == 0) {
        const char *cpu_fields[] = {
            "us_pct", "ni_pct", "sy_pct", "id_pct", "wa_pct", "hi_pct", "si_pct", "st_pct", "ticks"
        };
        fputs("language,", csv);
        switch (algorithm) {
        case ALGORITHM_MONTE:
            fputs("samples_per_worker,samples_calculated,init_seconds,sim_seconds,pi_estimate", csv);
            break;
        case ALGORITHM_CONWAY:
            fputs("generations,init_seconds,sim_seconds,cells_calculated,cells_per_second", csv);
            break;
        case ALGORITHM_MATRIX:
            fputs("a_rows,a_cols,b_rows,b_cols,init_seconds,calc_seconds", csv);
            break;
        }
        for (int cpu = 0; cpu < LOGICAL_THREADS; cpu++) {
            for (size_t field = 0; field < sizeof cpu_fields / sizeof cpu_fields[0]; field++) {
                fprintf(csv, ",sim_cpu%d_%s", cpu, cpu_fields[field]);
            }
        }
        fputc('\n', csv);
    }

    for (size_t i = 0; i < runs && !ferror(csv); i++) {
        RunStats *run = &stats[i];
        fputs("C,", csv);
        if (algorithm == ALGORITHM_MONTE) {
            fprintf(csv, "%zu,%zu,%.9f,%.9f,%.17g", counts[i], run->samples_calculated,
                    run->init_seconds, run->sim_seconds, run->pi_estimate);
        } else if (algorithm == ALGORITHM_MATRIX) {
            size_t side = counts[i];
            fprintf(csv, "%zu,%zu,%zu,%zu,%.9f,%.9f", side, side, side, side,
                    run->init_seconds, run->sim_seconds);
        } else {
            fprintf(csv, "%zu,%.9f,%.9f,%.0f,%.17g", counts[i],
                    run->init_seconds, run->sim_seconds, run->cells_calculated, run->cells_per_second);
        }

        for (int cpu = 0; cpu < LOGICAL_THREADS; cpu++) {
            char name[16];
            snprintf(name, sizeof name, "cpu%d", cpu);
            int j = 0;
            while (j < LOGICAL_THREADS && strcmp(run->sim_cpu[j].name, name) != 0) {
                j++;
            }
            cpu_write_state_perc(csv, &run->sim_cpu[j], 1, j == LOGICAL_THREADS);
        }
        fputc('\n', csv);
    }

    bool success = !ferror(csv);
    if (fclose(csv) != 0 || !success) {
        perror(path);
        return false;
    }
    return true;
}

static int usage_error(const char *program, const char *message) {
    fprintf(stderr, "%s\nUsage: %s <conway|monte|matrix> [noisy] <count>\n"
                    "       %s <conway|monte|matrix> [noisy] <runs> <count> [<runs> <count> ...] <output-path>\n",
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
    bool noisy = argc > 2 && strcmp(argv[2], "noisy") == 0;
    int first_arg = noisy ? 3 : 2;
    int argument_count = argc - first_arg;
    if (argument_count < 1 || argument_count % 2 == 0) {
        return usage_error(argv[0], "Expected a single count or <runs> <count> pairs followed by an output path.");
    }

    Algorithm algorithm;
    if (strcmp(argv[1], "monte") == 0) {
        algorithm = ALGORITHM_MONTE;
    } else if (strcmp(argv[1], "conway") == 0) {
        algorithm = ALGORITHM_CONWAY;
    } else if (strcmp(argv[1], "matrix") == 0) {
        algorithm = ALGORITHM_MATRIX;
    } else {
        return usage_error(argv[0], "Unknown algorithm.");
    }

    bool batch = argument_count > 1;
    int end_arg = batch ? argc - 1 : argc;
    int group_width = batch ? 2 : 1;
    const char *output_path = batch ? argv[end_arg] : NULL;
    size_t max_count = algorithm == ALGORITHM_CONWAY ? SIZE_MAX : SIZE_MAX / ACTUAL_CORES;
    size_t runs = 0;
    for (int i = first_arg; i < end_arg; i += group_width) {
        size_t group_runs = batch ? parse_positive_count(argv[i]) : 1;
        if (group_runs == 0 || group_runs > SIZE_MAX - runs) {
            return usage_error(argv[0], "Each run total must be a positive decimal integer in range.");
        }
        size_t count = parse_positive_count(argv[i + group_width - 1]);
        if (count == 0 || count > max_count) {
            return usage_error(argv[0], "Each count must be a positive decimal integer in range.");
        }
        runs += group_runs;
    }

    size_t *counts = calloc(runs, sizeof *counts);
    if (!counts) {
        perror("Could not allocate run counts");
        return EXIT_FAILURE;
    }

    RunStats *stats = calloc(runs, sizeof *stats);
    if (!stats) {
        perror("Could not allocate run stats");
        free(counts);
        return EXIT_FAILURE;
    }

    size_t run = 0;
    for (int i = first_arg; i < end_arg; i += group_width) {
        size_t group_runs = batch ? parse_positive_count(argv[i]) : 1;
        size_t count = parse_positive_count(argv[i + group_width - 1]);
        if (algorithm == ALGORITHM_MATRIX) {
            count *= ACTUAL_CORES;
        }
        for (size_t j = 0; j < group_runs; j++) {
            counts[run++] = count;
        }
    }

    bool success = false;
    switch (algorithm) {
    case ALGORITHM_CONWAY:
        success = run_conway(counts, stats, runs, noisy);
        break;
    case ALGORITHM_MONTE:
        success = run_monte(counts, stats, runs, noisy);
        break;
    case ALGORITHM_MATRIX:
        success = run_matrix(counts, stats, runs, noisy);
        break;
    }
    if (success && output_path) {
        success = write_run_stats(output_path, algorithm, counts, stats, runs);
    }
    free(stats);
    free(counts);

    return success ? EXIT_SUCCESS : EXIT_FAILURE;
}
