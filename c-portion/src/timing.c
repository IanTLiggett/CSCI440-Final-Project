#include "timing.h"

#include <limits.h>

int cpu_record_state(CoreStats stats[], int max_cores) {
    FILE *fstats = fopen("/proc/stat", "r");
    if (!fstats) {
        fprintf(stderr, "Failed to open /proc/stat");
        return -1;
    }
    
    char line[256];
    int count = 0;
    
    while (fgets(line, sizeof(line), fstats) && count < max_cores) {
        if (strncmp(line, "cpu", 3) == 0 && line[3] >= '0' && line[3] <= '9') {
            sscanf(line, "%15s %llu %llu %llu %llu %llu %llu %llu %llu",
                   stats[count].name,
                   &stats[count].us, &stats[count].ni, &stats[count].sy,
                   &stats[count].id, &stats[count].wa, &stats[count].hi,
                   &stats[count].si, &stats[count].st);
            stats[count].ticks = stats[count].us + stats[count].ni + stats[count].sy + 
                                 stats[count].id + stats[count].wa + stats[count].hi + 
                                 stats[count].si + stats[count].st;
            count++;
        }
    }
    
    fclose(fstats);
    
    return count;
}

void cpu_get_diff(CoreStats diff[], CoreStats start[], CoreStats end[], int core_count) {
    for (int i = 0; i < core_count; i++) {
        memcpy(diff[i].name, start[i].name, sizeof diff[i].name);

        diff[i].us = end[i].us - start[i].us;
        diff[i].ni = end[i].ni - start[i].ni;
        diff[i].sy = end[i].sy - start[i].sy;
        diff[i].id = end[i].id - start[i].id;
        diff[i].wa = end[i].wa - start[i].wa;
        diff[i].hi = end[i].hi - start[i].hi;
        diff[i].si = end[i].si - start[i].si;
        diff[i].st = end[i].st - start[i].st;

        diff[i].ticks = end[i].ticks - start[i].ticks;
    }
}

void cpu_get_percentages(CoreStatsPerc perc_stats[], CoreStats stats[], int core_count) {
    for (int i = 0; i < core_count; i++) {
        memcpy(perc_stats[i].name, stats[i].name, sizeof perc_stats[i].name);

        perc_stats[i].us = 100.0 * stats[i].us / stats[i].ticks;
        perc_stats[i].ni = 100.0 * stats[i].ni / stats[i].ticks;
        perc_stats[i].sy = 100.0 * stats[i].sy / stats[i].ticks;
        perc_stats[i].id = 100.0 * stats[i].id / stats[i].ticks;
        perc_stats[i].wa = 100.0 * stats[i].wa / stats[i].ticks;
        perc_stats[i].hi = 100.0 * stats[i].hi / stats[i].ticks;
        perc_stats[i].si = 100.0 * stats[i].si / stats[i].ticks;
        perc_stats[i].st = 100.0 * stats[i].st / stats[i].ticks;

        perc_stats[i].ticks = stats[i].ticks;
    }
}

void cpu_print_state(CoreStats stats[], int core_count) {
    for (int i = 0; i < core_count; i++) {
        printf("%s: %llu ticks\n", stats[i].name, stats[i].ticks);
        printf("us: %llu, ni: %llu, sy: %llu, id: %llu, wa: %llu, hi: %llu, si: %llu, st: %llu\n", 
                stats[i].us, stats[i].ni, stats[i].sy, stats[i].id, stats[i].wa, stats[i].hi, stats[i].si, stats[i].st);
    }
}

void cpu_write_state_perc(FILE *csv, CoreStatsPerc stats[], int core_count, int ignore_mask) {
    for (int i = 0; i < core_count; i++) {
        if ((size_t)i < sizeof(unsigned int) * CHAR_BIT &&
            ((unsigned int)ignore_mask & (1u << i))) {
            fputs(",,,,,,,,,", csv);
            continue;
        }

        const CoreStatsPerc *core = &stats[i];
        if (core->ticks == 0) {
            fputs(",,,,,,,,,0", csv);
            continue;
        }
        fprintf(csv, ",%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%llu",
                core->us, core->ni, core->sy, core->id,
                core->wa, core->hi, core->si, core->st, core->ticks);
    }
}

void cpu_print_state_perc(CoreStatsPerc stats[], int core_count) {
    for (int i = 0; i < core_count; i++) {
        printf("%s: %llu ticks\n", stats[i].name, stats[i].ticks);
        printf("us: %.2f%%, ni: %.2f%%, sy: %.2f%%, id: %.2f%%, wa: %.2f%%, hi: %.2f%%, si: %.2f%%, st: %.2f%%\n", 
                stats[i].us, stats[i].ni, stats[i].sy, stats[i].id, stats[i].wa, stats[i].hi, stats[i].si, stats[i].st);
    }
}

double elapsed_ns(struct timespec start, struct timespec end) {
    return (double)(end.tv_sec - start.tv_sec) * 1e9 +
           (double)(end.tv_nsec - start.tv_nsec);
}

double elapsed_s(struct timespec start, struct timespec end) {
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) / 1e9;
}
