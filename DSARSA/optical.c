#include "graph.h"
#include "optical.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

/* ------------------------------------------------------------------ */
/* Data-set location (one folder per routing heuristic)                */
/* ------------------------------------------------------------------ */

const char* optical_data_dir(void) {
    const char *env = getenv("OPTICAL_DATA_DIR");
    return (env && env[0]) ? env : OPTICAL_DATA_DIR_DEFAULT;
}

void optical_data_tag(char *buf, int buflen) {
    const char *d = optical_data_dir();
    int k = 0;
    for (int i = 0; d[i] && k < buflen - 1; i++) {
        char c = d[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_';
        if (ok) buf[k++] = c;
        else if (k > 0 && buf[k - 1] != '_') buf[k++] = '_';
    }
    while (k > 0 && buf[k - 1] == '_') k--;
    buf[k] = '\0';
    if (k == 0) {
        strncpy(buf, "default", buflen - 1);
        buf[buflen - 1] = '\0';
    }
}

static void build_path(char *out, size_t n, const char *sub, int graph_number, const char *suffix) {
    snprintf(out, n, "%s/%s/appGraph%d%s", optical_data_dir(), sub, graph_number, suffix);
}

/* ------------------------------------------------------------------ */
/* File readers                                                         */
/* ------------------------------------------------------------------ */

int read_powerloss(double **powerloss, int graph_number) {
    char file_name[1024];
    build_path(file_name, sizeof(file_name), "powerloss", graph_number, "_loss.txt");

    FILE *ptr = fopen(file_name, "r");
    if (!ptr) {
        fprintf(stderr, "Error: cannot open powerloss file %s\n", file_name);
        return -1;
    }
    printf("Power loss file : %s\n", file_name);

    int N = Gr.rows * Gr.colums;
    int missing = 0;
    for (int i = 0; i < N; i++) {
        for (int j = 0; j < N; j++) {
            if (fscanf(ptr, "%lf", &powerloss[i][j]) != 1) {
                powerloss[i][j] = -200.0;
                missing++;
            }
        }
    }
    fclose(ptr);
    if (missing) {
        fprintf(stderr, "Error: %s is missing %d of %d values (expected a %d x %d matrix).\n",
                file_name, missing, N * N, N, N);
        return -1;
    }
    return 0;
}

int read_validcomm(bool ****validcomm, int graph_number) {
    char file_name[1024];
    build_path(file_name, sizeof(file_name), "crosstalk", graph_number, "_valid.txt");

    FILE *ptr = fopen(file_name, "r");
    if (!ptr) {
        fprintf(stderr, "Error: cannot open validcomm file %s\n", file_name);
        return -1;
    }
    printf("Valid-comm file : %s\n", file_name);

    int N = Gr.rows * Gr.colums;
    long missing = 0;
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++)
            for (int k = 0; k < N; k++)
                for (int l = 0; l < N; l++) {
                    int tmp;
                    if (fscanf(ptr, "%d", &tmp) == 1) validcomm[i][j][k][l] = (tmp != 0);
                    else { validcomm[i][j][k][l] = false; missing++; }
                }
    fclose(ptr);
    if (missing) {
        fprintf(stderr, "Error: %s is missing %ld values.\n", file_name, missing);
        return -1;
    }
    return 0;
}

int read_crosstalk(double ****crosstalk, int graph_number) {
    char file_name[1024];
    build_path(file_name, sizeof(file_name), "crosstalk", graph_number, "_crosstalk.txt");

    FILE *ptr = fopen(file_name, "r");
    if (!ptr) {
        fprintf(stderr, "Error: cannot open crosstalk file %s\n", file_name);
        return -1;
    }
    printf("Crosstalk file  : %s\n", file_name);

    int N = Gr.rows * Gr.colums;
    long missing = 0;
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++)
            for (int k = 0; k < N; k++)
                for (int l = 0; l < N; l++)
                    if (fscanf(ptr, "%lf", &crosstalk[i][j][k][l]) != 1) {
                        crosstalk[i][j][k][l] = -200.0;
                        missing++;
                    }
    fclose(ptr);
    if (missing) {
        fprintf(stderr, "Error: %s is missing %ld values.\n", file_name, missing);
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Helpers                                                              */
/* ------------------------------------------------------------------ */

double dbToVal(double db) { return pow(10.0, db * 0.1); }
double valToDb(double val) { return (val > 1e-18) ? 10.0 * log10(val) : -200.0; }

double powerloss_scale(double **powerloss) {
    int N = Gr.rows * Gr.colums;
    double m = 0.0;
    for (int i = 0; i < N; i++)
        for (int j = 0; j < N; j++)
            if (i != j && isfinite(powerloss[i][j]) && fabs(powerloss[i][j]) > m)
                m = fabs(powerloss[i][j]);
    return (m > 1e-9) ? m : 1.0;
}

/* Which directions of the (undirected) pair a-b carry traffic. If the raw
   graph has neither (should not happen for a real edge), assume both. */
static void pair_directions(unsigned short a, unsigned short b, int *ab, int *ba) {
    *ab = 1; *ba = 1;
    if (G_raw) {
        *ab = fabs(G_raw[a][b]) > GRAPH_EPS;
        *ba = fabs(G_raw[b][a]) > GRAPH_EPS;
        if (!*ab && !*ba) { *ab = 1; *ba = 1; }
    }
}

double link_worst_loss(double **powerloss, unsigned short task_a, unsigned short task_b,
                       unsigned short tile_a, unsigned short tile_b) {
    int ab, ba;
    pair_directions(task_a, task_b, &ab, &ba);
    double w = 0.0;
    int have = 0;
    if (ab) { w = powerloss[tile_a][tile_b]; have = 1; }
    if (ba) {
        double x = powerloss[tile_b][tile_a];
        if (!have || fabs(x) > fabs(w)) w = x;
    }
    return w;
}

static unsigned short* build_inv_map(unsigned short *mapping) {
    int total_tiles = Gr.rows * Gr.colums;
    unsigned short *inv_map = (unsigned short*)malloc(Gr.nodes * sizeof(unsigned short));
    for (int i = 0; i < Gr.nodes; i++) inv_map[i] = (unsigned short)-1;
    for (int t = 0; t < total_tiles; t++)
        if (mapping[t] != (unsigned short)-1 && mapping[t] < Gr.nodes)
            inv_map[mapping[t]] = (unsigned short)t;
    return inv_map;
}

/* ------------------------------------------------------------------ */
/* Power-loss evaluation: target is the worst link as close to 0 dB     */
/* ------------------------------------------------------------------ */

double evaluatePowerLossEx(unsigned short *mapping, double **powerlossmatrix,
                           double *sum_abs, int *wc_src_tile, int *wc_dst_tile) {
    unsigned short *inv_map = build_inv_map(mapping);
    double worst = 0.0, sum = 0.0;
    int have = 0, ws = -1, wd = -1;

    for (int e = 0; e < Gr.edges; e++) {
        unsigned short a = edges[e].source, b = edges[e].destination;
        unsigned short ta = inv_map[a], tb = inv_map[b];
        if (ta == (unsigned short)-1 || tb == (unsigned short)-1) continue;

        int ab, ba;
        pair_directions(a, b, &ab, &ba);
        for (int d = 0; d < 2; d++) {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            int s = (d == 0) ? ta : tb;
            int t = (d == 0) ? tb : ta;
            double l = powerlossmatrix[s][t];
            sum += fabs(l);
            if (!have || fabs(l) > fabs(worst)) {
                worst = l; ws = s; wd = t; have = 1;
            }
        }
    }
    free(inv_map);
    if (sum_abs) *sum_abs = sum;
    if (wc_src_tile) *wc_src_tile = ws;
    if (wc_dst_tile) *wc_dst_tile = wd;
    return have ? worst : 0.0;
}

double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix) {
    return evaluatePowerLossEx(mapping, powerlossmatrix, NULL, NULL, NULL);
}

double evaluatePowerLossKey(unsigned short *mapping, double **powerlossmatrix,
                            int *count_at_worst, double *sum_abs, unsigned char *worst_tiles) {
    /* Called many thousands of times by the local search, so it reuses one
       buffer instead of allocating (single-threaded use only). */
    static unsigned short *inv_map = NULL;
    static int inv_cap = 0;
    const int T = Gr.rows * Gr.colums;
    if (inv_cap < Gr.nodes) {
        free(inv_map);
        inv_map = (unsigned short*)malloc(Gr.nodes * sizeof(unsigned short));
        inv_cap = Gr.nodes;
    }
    for (int i = 0; i < Gr.nodes; i++) inv_map[i] = (unsigned short)-1;
    for (int t = 0; t < T; t++)
        if (mapping[t] != (unsigned short)-1 && mapping[t] < Gr.nodes)
            inv_map[mapping[t]] = (unsigned short)t;

    double worst = 0.0, sum = 0.0;
    int count = 0;

    /* pass 1: worst |loss|, how many links sit at that level, and sum */
    for (int e = 0; e < Gr.edges; e++) {
        unsigned short a = edges[e].source, b = edges[e].destination;
        unsigned short ta = inv_map[a], tb = inv_map[b];
        if (ta == (unsigned short)-1 || tb == (unsigned short)-1) continue;
        int ab, ba;
        pair_directions(a, b, &ab, &ba);
        for (int d = 0; d < 2; d++) {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            double l = fabs(d == 0 ? powerlossmatrix[ta][tb] : powerlossmatrix[tb][ta]);
            sum += l;
            if (l > worst + 1e-9) { worst = l; count = 1; }
            else if (l >= worst - 1e-9) count++;
        }
    }
    if (count_at_worst) *count_at_worst = count;
    if (sum_abs) *sum_abs = sum;
    if (!worst_tiles) return worst;

    /* pass 2 (only when asked): mark tiles on worst-level links */
    memset(worst_tiles, 0, T);
    for (int e = 0; e < Gr.edges; e++) {
        unsigned short a = edges[e].source, b = edges[e].destination;
        unsigned short ta = inv_map[a], tb = inv_map[b];
        if (ta == (unsigned short)-1 || tb == (unsigned short)-1) continue;
        int ab, ba;
        pair_directions(a, b, &ab, &ba);
        for (int d = 0; d < 2; d++) {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            double l = fabs(d == 0 ? powerlossmatrix[ta][tb] : powerlossmatrix[tb][ta]);
            if (l >= worst - 1e-9) { worst_tiles[ta] = 1; worst_tiles[tb] = 1; }
        }
    }
    return worst;
}

/* ------------------------------------------------------------------ */
/* Worst-case SNR over all mapped directed communications              */
/* ------------------------------------------------------------------ */

void evaluateSNR(unsigned short *mapping, double **powerlossmatrix, bool ****validcomm,
                 double ****crosstalk, double *SNR) {
    double snrWC = 9999.0;
    unsigned short *inv_map = build_inv_map(mapping);

    for (int i = 0; i < Gr.edges; i++) {
        unsigned short a = edges[i].source, b = edges[i].destination;
        unsigned short ta = inv_map[a], tb = inv_map[b];
        if (ta == (unsigned short)-1 || tb == (unsigned short)-1) continue;
        int ab, ba;
        pair_directions(a, b, &ab, &ba);

        for (int d = 0; d < 2; d++) {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            int src = (d == 0) ? ta : tb;
            int dst = (d == 0) ? tb : ta;
            double P_sig_db = powerlossmatrix[src][dst];
            double total_noise_linear = 0.0;

            for (int j = 0; j < Gr.edges; j++) {
                if (i == j) continue;
                unsigned short na = edges[j].source, nb = edges[j].destination;
                unsigned short tna = inv_map[na], tnb = inv_map[nb];
                if (tna == (unsigned short)-1 || tnb == (unsigned short)-1) continue;
                int nab, nba;
                pair_directions(na, nb, &nab, &nba);
                for (int dj = 0; dj < 2; dj++) {
                    if ((dj == 0 && !nab) || (dj == 1 && !nba)) continue;
                    int n_src = (dj == 0) ? tna : tnb;
                    int n_dst = (dj == 0) ? tnb : tna;
                    if (!validcomm[src][dst][n_src][n_dst]) continue;
                    /* 0 means "no crosstalk" and -1 means "not applicable" in these
                       files; they must not be counted as 0 dB / -1 dB of noise. */
                    double xt = crosstalk[src][dst][n_src][n_dst];
                    if (xt == 0.0 || xt == -1.0) continue;
                    total_noise_linear += dbToVal(xt);
                }
            }
            double snr = (total_noise_linear > 0) ? P_sig_db - valToDb(total_noise_linear) : 100.0;
            if (snr < snrWC) snrWC = snr;
        }
    }
    *SNR = (snrWC == 9999.0) ? -200.0 : snrWC;
    free(inv_map);
}
