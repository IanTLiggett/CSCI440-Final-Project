#ifndef TIMING
#define TIMING

#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
    char name[16];
    unsigned long long us, ni, sy, id, wa, hi, si, st;
    unsigned long long ticks;
} CoreStats;

typedef struct {
    char name[16];
    double us, ni, sy, id, wa, hi, si, st;
    unsigned long long ticks;
} CoreStatsPerc;

int cpu_record_state(CoreStats stats[], int max_cores);
void cpu_get_diff(CoreStats diff[], CoreStats start[], CoreStats end[], int core_count);
void cpu_get_percentages(CoreStatsPerc perc_stats[], CoreStats stats[], int core_count);
void cpu_print_state(CoreStats stats[], int core_count);
void cpu_print_state_perc(CoreStatsPerc stats[], int core_count);
/* Append nine CSV fields per array entry to an open row. Mask bits mark empty entries. */
void cpu_write_state_perc(FILE *csv, CoreStatsPerc stats[], int core_count, int ignore_mask);

double elapsed_ns(struct timespec start, struct timespec end);
double elapsed_s(struct timespec start, struct timespec end);

#endif
