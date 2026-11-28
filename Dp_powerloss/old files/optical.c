#include "graph.h"
#include "optical.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern struct graph_info Gr;
extern struct edge_info *edges;

/**
 * Reads the powerloss matrix from the specific file path.
 * The path is hardcoded to: opticalData/powerloss/cruxrouter/appGraph<N>_loss.txt
 */
void read_powerloss(double **powerloss, int graph_number) {
    int i, j;
    FILE *ptr;
    char arg[10];
    char file_name[250];
    
    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/XY_Crux_opticalData/opticalData/powerloss/cruxrouter/appGraph");
    strcat(file_name, arg);
    strcat(file_name, "_loss.txt");
    
    printf("Opening Powerloss file: %s\n", file_name);
    ptr = fopen(file_name, "r");
    if (ptr == NULL) {
        printf("Error: Powerloss file %s can't be opened\n", file_name);
        return;
    }

    int total_tiles = Gr.rows * Gr.colums;
    for (i = 0; i < total_tiles; i++) {
        for (j = 0; j < total_tiles; j++) {
            if (fscanf(ptr, "%lf\t", &powerloss[i][j]) != 1) {
                powerloss[i][j] = -200.0; // Default bad value if read fails
            }
        }
    }
    fclose(ptr);
}

/**
 * Calculates the worst-case (most negative) power loss for all active
 * communication edges in the application graph.
 */
double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix) {
    double loss_wc = 0.0; // Best possible dB is 0
    int total_tiles = Gr.rows * Gr.colums;

    // Build inverse map: task_id -> core_id
    unsigned short *inv_map = (unsigned short*)malloc(Gr.nodes * sizeof(unsigned short));
    for (int i = 0; i < Gr.nodes; i++) {
        inv_map[i] = (unsigned short)-1;
    }
    
    for (int i = 0; i < total_tiles; i++) {
        unsigned short task = mapping[i];
        if (task != (unsigned short)-1 && task < Gr.nodes) {
            inv_map[task] = (unsigned short)i;
        }
    }   

    // Evaluate every edge defined in the task graph
    for (int i = 0; i < Gr.edges; i++) {
        unsigned short src_task = edges[i].source;
        unsigned short dst_task = edges[i].destination;

        // Check if both tasks in the edge are currently mapped
        if (inv_map[src_task] != (unsigned short)-1 && inv_map[dst_task] != (unsigned short)-1) {
            double loss = powerlossmatrix[inv_map[src_task]][inv_map[dst_task]];
            // We are looking for the "Worst Case" (the most signal drop)
            if (loss < loss_wc) {
                loss_wc = loss;
            }
        }
    }
    
    free(inv_map);
    return loss_wc;
}