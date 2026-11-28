#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "graph.h"

/* --- Global Variable Definitions --- */
struct graph_info Gr;
struct edge_info *edges = NULL;

/* Mesh shapes the optical data is generated for, by number of IP cores.
   Graphs with 14 tasks (e.g. 9, 10, 18) use a 4x4 mesh. */
static const int grid_by_nodes[][3] = {
    {   8, 2,  4 }, {  12, 4, 3 }, {  14, 4, 4 }, {  16, 4, 4 }, {  24, 4, 6 },
    {  30, 5,  6 }, {  32, 4, 8 }, {  64, 8, 8 }, {  72, 8, 9 }, {  81, 9, 9 },
    { 128, 8, 16 }
};

/* Same shapes, by number of routers. */
static const int grid_by_tiles[][3] = {
    {   8, 2,  4 }, {  12, 4, 3 }, {  16, 4, 4 }, {  24, 4, 6 }, {  30, 5, 6 },
    {  32, 4,  8 }, {  64, 8, 8 }, {  72, 8, 9 }, {  81, 9, 9 }, { 128, 8, 16 }
};

void set_grid_for_nodes(int nodes)
{
    int n = sizeof(grid_by_nodes) / sizeof(grid_by_nodes[0]);
    for (int i = 0; i < n; i++) {
        if (grid_by_nodes[i][0] == nodes) {
            Gr.rows = grid_by_nodes[i][1];
            Gr.colums = grid_by_nodes[i][2];
            return;
        }
    }
    /* Not a known size: the smallest near-square mesh that fits. The real
       number of routers is taken from the power-loss file (optical.c). */
    int r = (int)floor(sqrt((double)nodes));
    if (r < 1) r = 1;
    int c = (nodes + r - 1) / r;
    Gr.rows = r;
    Gr.colums = c;
}

void set_grid_for_tiles(int tiles)
{
    int n = sizeof(grid_by_tiles) / sizeof(grid_by_tiles[0]);
    for (int i = 0; i < n; i++) {
        if (grid_by_tiles[i][0] == tiles) {
            Gr.rows = grid_by_tiles[i][1];
            Gr.colums = grid_by_tiles[i][2];
            return;
        }
    }
    int r = 1;
    for (int k = 1; k * k <= tiles; k++) if (tiles % k == 0) r = k;
    Gr.rows = r;
    Gr.colums = tiles / r;
}

static void fail(const char* msg, const char* file)
{
    fprintf(stderr, "Error: %s %s\n", msg, file);
    exit(1);
}

float** intialize_graph(const char* graph_number)
{
    char file_name[512];
    const char* dir = getenv("GRAPH_DIR");
    if (dir == NULL || dir[0] == '\0') dir = "App";
    snprintf(file_name, sizeof(file_name), "%s/Graph%s.txt", dir, graph_number);

    FILE* fp = fopen(file_name, "r");
    if (fp == NULL) fail("could not open", file_name);

    int n = 0;
    if (fscanf(fp, "%d", &n) != 1 || n <= 0 || n > 65535) fail("could not read the task count from", file_name);

    /* Read the matrix */
    float** G = (float**)malloc(n * sizeof(float*));
    for (int i = 0; i < n; i++) G[i] = (float*)calloc(n, sizeof(float));

    char tok[128];
    long read = 0, total = (long)n * n;
    while (read < total && fscanf(fp, "%127s", tok) == 1) {
        int i = (int)(read / n), j = (int)(read % n);
        if (strcmp(tok, "INF") == 0 || strcmp(tok, "inf") == 0 || strcmp(tok, "Inf") == 0)
            G[i][j] = 0.0f;
        else
            G[i][j] = (float)atof(tok);
        read++;
    }
    if (read < total) {
        fprintf(stderr, "Error: %s ended early: read %ld of %ld values for a %dx%d matrix "
                        "(a row is probably short)\n", file_name, read, total, n, n);
        exit(1);
    }
    if (fscanf(fp, "%127s", tok) == 1) {
        fprintf(stderr, "Error: %s has more values than a %dx%d matrix (a row is probably long)\n",
                file_name, n, n);
        exit(1);
    }
    fclose(fp);

    /* Make the graph undirected */
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            float w = (G[i][j] + G[j][i]) / 2.0f;
            G[i][j] = w;
            G[j][i] = w;
        }
    }

    /* Edges (i < j) */
    int count = 0;
    for (int i = 0; i < n; i++)
        for (int j = i + 1; j < n; j++)
            if (G[i][j] != 0) count++;
    if (count > 65535) fail("too many edges in", file_name);

    if (edges) free(edges);
    edges = (struct edge_info*)malloc((count > 0 ? count : 1) * sizeof(struct edge_info));
    int k = 0;
    for (int i = 0; i < n; i++) {
        for (int j = i + 1; j < n; j++) {
            if (G[i][j] != 0) {
                edges[k].source = (unsigned short)i;
                edges[k].destination = (unsigned short)j;
                edges[k].edge_weight = G[i][j];
                k++;
            }
        }
    }

    Gr.nodes = (unsigned short)n;
    Gr.edges = (unsigned short)count;
    set_grid_for_nodes(n);

    return G;
}

float get_cumulative_bandwidth(unsigned short node, float** G)
{
    float comm = 0;
    for (int i = 0; i < Gr.nodes; i++) comm += G[node][i] + G[i][node];
    return comm;
}

void free_graph(float** G)
{
    if (!G) return;
    for (int i = 0; i < Gr.nodes; i++) free(G[i]);
    free(G);
}
