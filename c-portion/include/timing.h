#ifndef TIMING
#define TIMING

// #define _POSIX_C_SOURCE 199309L

#include <stdio.h>
#include <string.h>
#include <time.h>

typedef struct {
    char name[16];
    unsigned long long us, ni, sy, id, wa, hi, si, st;
} CoreStats;

int RecordCpuState(CoreStats stats[], int max_cores);

double elapsed_ns(struct timespec start, struct timespec end);
double elapsed_s(struct timespec start, struct timespec end);

#endif
