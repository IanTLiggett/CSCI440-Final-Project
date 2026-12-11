#include "conway.h"
#include "timing.h"

int main(int argc, char *argv[]) {
    struct timespec start, end;
    clock_gettime(CLOCK_MONOTONIC, &start);
    
    int generations = 1000;
    
    ConwaySim sim;
    conway_sim_init(&sim, 100, 6400, 2, false);
    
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
    
    double elapsed_time = elapsed_s(start, end);
    double cells_calculated = sim.active_w * 64 * sim.active_h * generations;
    
    printf("Simulation construction and generations: %.2fs\n", elapsed_time);
    printf("Cell updates / second: %f\n", cells_calculated / elapsed_time);
    
//     conway_print(&sim);
    
    conway_sim_destroy(&sim, -1);
    
    return 0;
}
