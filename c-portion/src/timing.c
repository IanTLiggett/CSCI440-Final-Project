#include "timing.h"

int RecordCpuState(CoreStats stats[], int max_cores) {
    FILE *fstats = fopen("/proc/stat", "r");
    if (!fstats) {
        fprintf(stderr, "Failed to open /proc/stat");
        return -1;
    }
    
    char line[256];
    int count = 0;
    
    while (fgets(line, sizeof(line), fstats) && count < max_cores) {
        if (strncmp(line, "cpu", 3) == 0 && line[3] >= 0 && line[3] <= 9) {
            sscanf(line, "%15s %llu %llu %llu %llu %llu %llu %llu %llu",
                   stats[count].name,
                   &stats[count].us, &stats[count].ni, &stats[count].sy,
                   &stats[count].id, &stats[count].wa, &stats[count].hi,
                   &stats[count].si, &stats[count].st);
            count++;
        }
    }
    
    fclose(fstats);
    
    return count;
}

double elapsed_ns(struct timespec start, struct timespec end) {
    return (double)(end.tv_sec - start.tv_sec) * 1e9 +
           (double)(end.tv_nsec - start.tv_nsec);
}

double elapsed_s(struct timespec start, struct timespec end) {
    return (double)(end.tv_sec - start.tv_sec) +
           (double)(end.tv_nsec - start.tv_nsec) / 1e9;
}
