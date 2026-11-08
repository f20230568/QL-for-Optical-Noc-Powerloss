#include "graph.h"
#include "optical.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

extern struct graph_info Gr;
extern struct edge_info *edges;

void read_powerloss(double **powerloss, int graph_number) {
    int i, j;
    FILE *ptr;
    char arg[10], file_name[250];
    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/XY_Crux_opticalData/opticalData/powerloss/cruxrouter/appGraph");
    strcat(file_name, arg); strcat(file_name, "_loss.txt");
    ptr = fopen(file_name, "r");
    if (!ptr) return;
    int N = Gr.rows * Gr.colums;
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++)
            if (fscanf(ptr, "%lf\t", &powerloss[i][j]) != 1) powerloss[i][j] = -200.0;
    fclose(ptr);
}

void read_validcomm(bool ****validcomm, int graph_number) {
    int i, j, k, l;
    FILE *ptr;
    char arg[10], file_name[250];
    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/XY_Crux_opticalData/opticalData/crosstalk/cruxrouter/appGraph");
    strcat(file_name, arg); strcat(file_name, "_valid.txt");
    ptr = fopen(file_name, "r");
    if (!ptr) return;
    int N = Gr.rows * Gr.colums;
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++)
            for (k = 0; k < N; k++)
                for (l = 0; l < N; l++) {
                    int tmp; 
                    if (fscanf(ptr, "%d\t", &tmp) == 1)
                        validcomm[i][j][k][l] = (bool)tmp;
                }
    fclose(ptr);
}

void read_crosstalk(double ****crosstalk, int graph_number) {
    int i, j, k, l;
    FILE *ptr;
    char arg[10], file_name[250];
    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/XY_Crux_opticalData/opticalData/crosstalk/cruxrouter/appGraph");
    strcat(file_name, arg); strcat(file_name, "_crosstalk.txt");
    ptr = fopen(file_name, "r");
    if (!ptr) return;
    int N = Gr.rows * Gr.colums;
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++)
            for (k = 0; k < N; k++)
                for (l = 0; l < N; l++)
                    if (fscanf(ptr, "%lf\t", &crosstalk[i][j][k][l]) != 1) crosstalk[i][j][k][l] = -200.0;
    fclose(ptr);
}

double dbToVal(double db) { return pow(10, (db * 0.1)); }
double valToDb(double val) { return (val > 0) ? 10 * log10(val) : -200.0; }

double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix) {
    double loss_wc = 0.0;
    unsigned short *inv_map = (unsigned short*)malloc(Gr.nodes * sizeof(unsigned short));
    for (int i = 0; i < Gr.nodes; i++) inv_map[i] = -1;
    for (int i = 0; i < Gr.rows * Gr.colums; i++) if (mapping[i] != (unsigned short)-1) inv_map[mapping[i]] = i;

    for (int i = 0; i < Gr.edges; i++) {
        int s = inv_map[edges[i].source];
        int d = inv_map[edges[i].destination];
        if (s != -1 && d != -1) {
            double loss = powerlossmatrix[s][d];
            if (loss < loss_wc) loss_wc = loss;
        }
    }
    free(inv_map);
    return loss_wc;
}

void evaluateSNR(unsigned short *mapping, double **powerlossmatrix, bool ****validcomm, double ****crosstalk, double *SNR) {
    double snrWC = 9999.0;
    int total_tiles = Gr.rows * Gr.colums;
    unsigned short *inv_map = (unsigned short*)malloc(total_tiles * sizeof(unsigned short));
    for (int i = 0; i < total_tiles; i++) inv_map[i] = -1;
    for (int i = 0; i < total_tiles; i++) if (mapping[i] != (unsigned short)-1) inv_map[mapping[i]] = i;

    for (int i = 0; i < Gr.edges; i++) {
        int src = inv_map[edges[i].source];
        int dst = inv_map[edges[i].destination];
        if (src == -1 || dst == -1) continue;
        
        double P_sig_db = powerlossmatrix[src][dst];
        double total_noise_linear = 0.0;

        for (int j = 0; j < Gr.edges; j++) {
            if (i == j) continue;
            int n_src = inv_map[edges[j].source];
            int n_dst = inv_map[edges[j].destination];
            if (n_src != -1 && n_dst != -1) {
                if (validcomm[src][dst][n_src][n_dst]) {
                    total_noise_linear += dbToVal(crosstalk[src][dst][n_src][n_dst]);
                }
            }
        }
        if (total_noise_linear > 0) {
            double snr = P_sig_db - valToDb(total_noise_linear);
            if (snr < snrWC) snrWC = snr;
        }
    }
    *SNR = (snrWC == 9999.0) ? 100.0 : snrWC;
    free(inv_map);
}