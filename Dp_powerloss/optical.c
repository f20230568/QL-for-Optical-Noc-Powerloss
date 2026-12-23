#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include "graph.h"
#include "optical.h"

/* ---------------- Power-loss data ---------------- */

double** load_powerloss(const char* graph_number)
{
    char file_name[1024];
    const char* pf = getenv("PLOSS_FILE");
    const char* pd = getenv("PLOSS_DIR");

    if (pf != NULL && pf[0] != '\0') {
        snprintf(file_name, sizeof(file_name), "%s", pf);
    } else if (pd != NULL && pd[0] != '\0') {
        snprintf(file_name, sizeof(file_name), "%s/appGraph%s_loss.txt", pd, graph_number);
    } else {
        fprintf(stderr, "Error: set PLOSS_FILE (or PLOSS_DIR) to the power-loss data for graph %s\n",
                graph_number);
        exit(1);
    }

    printf("Opening Powerloss file: %s\n", file_name);
    FILE* ptr = fopen(file_name, "r");
    if (ptr == NULL) {
        fprintf(stderr, "Error: Powerloss file %s can't be opened\n", file_name);
        exit(1);
    }

    /* Read every value first: the count gives the number of routers. */
    size_t cap = 4096, n = 0;
    double* vals = (double*)malloc(cap * sizeof(double));
    char tok[128];
    while (fscanf(ptr, "%127s", tok) == 1) {
        char* end = NULL;
        double v = strtod(tok, &end);
        if (end == tok) {
            fprintf(stderr, "Error: bad value '%s' in %s\n", tok, file_name);
            exit(1);
        }
        if (n == cap) {
            cap *= 2;
            vals = (double*)realloc(vals, cap * sizeof(double));
        }
        vals[n++] = v;
    }
    fclose(ptr);

    int tiles = (int)llround(sqrt((double)n));
    if (n == 0 || (size_t)tiles * tiles != n) {
        fprintf(stderr, "Error: %s has %zu values, which is not a square matrix\n", file_name, n);
        exit(1);
    }
    if (tiles < Gr.nodes) {
        fprintf(stderr, "Error: %s is for %d routers but the graph has %d tasks\n",
                file_name, tiles, Gr.nodes);
        exit(1);
    }
    if (tiles != Gr.rows * Gr.colums) {
        int old_r = Gr.rows, old_c = Gr.colums;
        set_grid_for_tiles(tiles);
        printf("Note: power-loss data is for %d routers; mesh changed from %dx%d to %dx%d\n",
               tiles, old_r, old_c, Gr.rows, Gr.colums);
    }

    double** powerloss = (double**)malloc(tiles * sizeof(double*));
    for (int i = 0; i < tiles; i++) {
        powerloss[i] = (double*)malloc(tiles * sizeof(double));
        for (int j = 0; j < tiles; j++) powerloss[i][j] = vals[(size_t)i * tiles + j];
    }
    free(vals);
    return powerloss;
}

void free_powerloss(double** powerloss)
{
    if (!powerloss) return;
    int tiles = Gr.rows * Gr.colums;
    for (int i = 0; i < tiles; i++) free(powerloss[i]);
    free(powerloss);
}

double evaluatePowerLoss(unsigned short* mapping, double** powerlossmatrix)
{
    double loss_wc = 0.0; /* best possible is 0 dB */
    int total_tiles = Gr.rows * Gr.colums;

    unsigned short* inv_map = (unsigned short*)malloc(Gr.nodes * sizeof(unsigned short));
    for (int i = 0; i < Gr.nodes; i++) inv_map[i] = (unsigned short)-1;
    for (int i = 0; i < total_tiles; i++) {
        unsigned short task = mapping[i];
        if (task != (unsigned short)-1 && task < Gr.nodes) inv_map[task] = (unsigned short)i;
    }

    /* Every direction that carries traffic is checked */
    for (int i = 0; i < Gr.edges; i++) {
        unsigned short s = edges[i].source, d = edges[i].destination;
        if (inv_map[s] != (unsigned short)-1 && inv_map[d] != (unsigned short)-1) {
            double loss = edgePowerLoss(powerlossmatrix, edges[i].dir, inv_map[s], inv_map[d]);
            if (loss < loss_wc) loss_wc = loss;
        }
    }

    free(inv_map);
    return loss_wc;
}

/* ---------------- Zobrist memo cache ---------------- */

void plMemoInit(struct PLMemoCache* mc, int nodes, int tiles, unsigned int seed_mix)
{
    mc->nodes = nodes;
    mc->tiles = tiles;
    mc->hits = 0;
    mc->misses = 0;
    mc->table = (struct PLMemoEntry*)calloc(PL_MEMO_SLOTS, sizeof(struct PLMemoEntry));
    mc->Z = (uint64_t*)malloc((size_t)nodes * tiles * sizeof(uint64_t));

    unsigned int seed = (unsigned int)time(NULL) ^ (seed_mix * 0x9E3779B9u);
    for (size_t k = 0; k < (size_t)nodes * tiles; k++) {
        seed = seed * 1103515245u + 12345u;
        uint64_t hi = (uint64_t)seed;
        seed = seed * 1103515245u + 12345u;
        uint64_t lo = (uint64_t)seed;
        mc->Z[k] = (hi << 32) | lo;
    }
}

void plMemoFree(struct PLMemoCache* mc)
{
    if (!mc) return;
    free(mc->table);
    free(mc->Z);
    mc->table = NULL;
    mc->Z = NULL;
}

int plMemoLookup(struct PLMemoCache* mc, uint64_t hash, double* loss, int* wc_edge)
{
    struct PLMemoEntry* e = &mc->table[hash & PL_MEMO_MASK];
    if (e->valid && e->hash == hash) {
        *loss = e->loss;
        if (wc_edge) *wc_edge = e->wc_edge;
        mc->hits++;
        return 1;
    }
    mc->misses++;
    return 0;
}

void plMemoStore(struct PLMemoCache* mc, uint64_t hash, double loss, int wc_edge)
{
    struct PLMemoEntry* e = &mc->table[hash & PL_MEMO_MASK];
    e->hash = hash;
    e->loss = loss;
    e->wc_edge = wc_edge;
    e->valid = 1;
}
