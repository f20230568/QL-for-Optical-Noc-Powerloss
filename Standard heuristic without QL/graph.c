#include <stdlib.h>
#include <stdio.h>
#include <math.h>
#include "graph.h"
#include "predictive.h" // Assuming predictive.h has the read_graph declaration

// --- Global Variable Definitions ---
struct graph_info Gr;
struct edge_info *edges = NULL;
float **G_raw = NULL;

// --- Function Implementations ---

void intialize_graph_info(unsigned short int no_nodes, unsigned short int no_rows, unsigned short int no_colums, unsigned short int no_edges)
{
    Gr.nodes = no_nodes;
    Gr.rows = no_rows;
    Gr.colums = no_colums;
    Gr.edges = no_edges;
}

float** allocate_memory(unsigned short int no_nodes)
{
    if (no_nodes == 0) return NULL;
    float** graph = (float **)malloc(no_nodes * sizeof(float*));
    if (!graph) {
        fprintf(stderr, "Error allocating graph rows.\n");
        return NULL;
    }
    for(unsigned short i=0; i<no_nodes; i++) {
        graph[i] = (float*)malloc(no_nodes * sizeof(float));
        if (!graph[i]) {
            fprintf(stderr, "Error allocating graph cols for row %d.\n", i);
            for (unsigned short j = 0; j < i; ++j) free(graph[j]);
            free(graph);
            return NULL;
        }
        // Initialize memory to zero
        for(unsigned short j=0; j<no_nodes; ++j) graph[i][j] = 0.0f;
    }
    return graph;
}

static void free_graph(float **graph, unsigned short int no_nodes)
{
    if (!graph) return;
    for (unsigned short i = 0; i < no_nodes; ++i) free(graph[i]);
    free(graph);
}

void task_directions(unsigned short a, unsigned short b, int *ab, int *ba)
{
    *ab = 1;
    *ba = 1;
    if (G_raw && a < Gr.nodes && b < Gr.nodes) {
        *ab = (G_raw[a][b] != 0);
        *ba = (G_raw[b][a] != 0);
        if (!*ab && !*ba) { *ab = 1; *ba = 1; }
    }
}

unsigned short int find_edges(float** graph, unsigned short int no_nodes)
{
    unsigned short int no_edges = 0;
    for(unsigned short i=0; i<no_nodes; i++)
    {
        for(unsigned short j=i+1; j<no_nodes; j++)
        {
            if (graph[i][j] != 0)
            {
                no_edges++;
            }
        }
     }
    return no_edges;
}

void intialize_edges(float** graph)
{
    if (!graph || !edges) return;
    unsigned short int edge_index = 0;
    for(unsigned short i=0; i<Gr.nodes; i++) {
        for(unsigned short j=i+1; j<Gr.nodes; j++) {
            if (graph[i][j] != 0)
            {
                if (edge_index < Gr.edges) { // Safety check
                    edges[edge_index].source = i;
                    edges[edge_index].destination = j;
                    edges[edge_index].edge_weight = graph[i][j];
                    edge_index++;
                } else {
                    fprintf(stderr, "Warning: More edges found than allocated space.\n");
                    return;
                }
            }
        }
    }
}

/*
 * Mesh sizes (cores = rows x columns) that the optical data is generated for.
 * Same grids as the old per-graph-ID table, so e.g. 12 cores stays 4 rows x 3
 * columns and the power-loss / crosstalk files still line up.
 */
static const unsigned short MESHES[][3] = {
    /* cores, rows, colums */
    {   8, 2,  4 },
    {  12, 4,  3 },
    {  16, 4,  4 },
    {  24, 4,  6 },
    {  30, 5,  6 },
    {  32, 4,  8 },
    {  64, 8,  8 },
    {  72, 8,  9 },
    {  81, 9,  9 },
    { 128, 8, 16 },
};

/* Picks the smallest mesh with at least `tasks` cores (13 or 14 tasks -> 4x4).
   Above 128 tasks: a near-square grid. */
static void mesh_for_tasks(int tasks, unsigned short *rows, unsigned short *colums)
{
    int count = (int)(sizeof(MESHES) / sizeof(MESHES[0]));
    for (int i = 0; i < count; i++) {
        if (MESHES[i][0] >= tasks) {
            *rows = MESHES[i][1];
            *colums = MESHES[i][2];
            return;
        }
    }
    int r = (int)floor(sqrt((double)tasks));
    if (r < 1) r = 1;
    int c = (tasks + r - 1) / r;
    *rows = (unsigned short)r;
    *colums = (unsigned short)c;
}

/* Reads the task count from App/Graph<arg>.txt and checks that the file holds
   a full tasks x tasks matrix. Returns the count, or 0 if the file is unusable. */
static int read_task_count(const char *arg)
{
    char file_name[300];
    snprintf(file_name, sizeof(file_name), "App/Graph%s.txt", arg);
    FILE *fp = fopen(file_name, "r");
    if (!fp) {
        fprintf(stderr, "Error: application graph file %s not found.\n", file_name);
        return 0;
    }
    int tasks = 0;
    if (fscanf(fp, "%d", &tasks) != 1 || tasks <= 0) {
        fprintf(stderr, "Error: %s does not start with a valid task count.\n", file_name);
        fclose(fp);
        return 0;
    }
    long entries = 0;
    char tok[64];
    while (fscanf(fp, "%63s", tok) == 1) entries++;
    fclose(fp);
    if (entries != (long)tasks * tasks) {
        /* A short or long row shifts every following row, so the matrix
           would be read wrongly: refuse the graph instead. */
        fprintf(stderr, "Error: %s declares %d tasks but has %ld matrix values (expected %ld).\n",
                file_name, tasks, entries, (long)tasks * tasks);
        return 0;
    }
    return tasks;
}

float** intialize_graph(char* arg, char* name)
{
    (void)name;
    float **graph = NULL;
    unsigned short int no_nodes = 0, no_rows = 0, no_colums = 0, no_edges = 0;
    unsigned short devider = 2;

    /* Grid size comes from the number of tasks in the graph file. */
    int tasks = read_task_count(arg);
    if (tasks == 0)
        return NULL;
    mesh_for_tasks(tasks, &no_rows, &no_colums);

    /* The mapping code needs exactly one task per tile: if the graph has fewer
       tasks than cores, the remaining tasks are idle (no communication). */
    no_nodes = no_rows * no_colums;
    printf("Graph %s: %d tasks on a %dx%d mesh (%d cores)\n", arg, tasks, no_rows, no_colums, no_nodes);

    graph = allocate_memory(no_nodes);
    if (!graph) return NULL;

    intialize_graph_info(no_nodes, no_rows, no_colums, 0);
    if (!read_graph(graph, arg)) {
        free_graph(graph, no_nodes);
        return NULL;
    }

    // Keep the directed graph before it is made undirected
    if (G_raw) free_graph(G_raw, no_nodes);
    G_raw = allocate_memory(no_nodes);
    if (!G_raw) {
        free_graph(graph, no_nodes);
        return NULL;
    }
    for(unsigned short i=0; i<no_nodes; i++)
        for(unsigned short j=0; j<no_nodes; j++)
            G_raw[i][j] = graph[i][j];

    // Make the graph undirected
    for(unsigned short i=0; i<no_nodes; i++)
    {
       for(unsigned short j=i+1; j<no_nodes; j++)
       {
          graph[i][j] = (graph[i][j] + graph[j][i]) / devider;
          graph[j][i] = graph[i][j];
       }
    }

    no_edges = find_edges(graph, no_nodes);
    if (no_edges == 0) {
        fprintf(stderr, "Error: graph %s has no edges.\n", arg);
        free_graph(graph, no_nodes);
        return NULL;
    }
    intialize_graph_info(no_nodes, no_rows, no_colums, no_edges);

    // Free old memory before reallocating
    if (edges) free(edges);
    edges = (struct edge_info*)malloc(no_edges * sizeof(struct edge_info));
    if (!edges) {
        fprintf(stderr, "Error: Failed to allocate memory for edges.\n");
        free_graph(graph, no_nodes);
        return NULL;
    }

    intialize_edges(graph);

    return graph;
}
