#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "graph.h"
#include "predictive.h"

struct graph_info Gr;
struct edge_info *edges = NULL;

extern void read_graph(float** G, char* data);

void intialize_graph_info(unsigned short int no_nodes, unsigned short int no_rows, unsigned short int no_colums, unsigned short int no_edges) {
    Gr.nodes = no_nodes;
    Gr.rows = no_rows;
    Gr.colums = no_colums;
    Gr.edges = no_edges;
}

float** allocate_memory(unsigned short int no_nodes) {
    if (no_nodes == 0) return NULL;
    float** graph = (float **)malloc(no_nodes * sizeof(float*));
    for(unsigned short i=0; i<no_nodes; i++) {
        graph[i] = (float*)malloc(no_nodes * sizeof(float));
        for(unsigned short j=0; j<no_nodes; j++) graph[i][j] = 0.0f;
    }
    return graph;
}

unsigned short int find_edges(float** graph, unsigned short int no_nodes) {
    unsigned short int no_edges = 0;
    for(unsigned short i=0; i<no_nodes; i++) {
        for(unsigned short j=i+1; j<no_nodes; j++) {
            if (fabs(graph[i][j]) > 1e-6) no_edges++;
        }
    }
    return no_edges;
}

void intialize_edges(float** graph) {
    if (!graph || !edges) return;
    unsigned short int edge_index = 0;
    for(unsigned short i=0; i<Gr.nodes; i++) {
        for(unsigned short j=i+1; j<Gr.nodes; j++) {
            if (fabs(graph[i][j]) > 1e-6) {
                if (edge_index < Gr.edges) {
                    edges[edge_index].source = i;
                    edges[edge_index].destination = j;
                    edges[edge_index].edge_weight = graph[i][j];
                    edge_index++;
                }
            }
        }
    }
}

float** intialize_graph(char* arg, char* name) {
    float **graph = NULL;
    unsigned short int no_nodes = 0, no_rows = 0, no_colums = 0;
    int choice = atoi(arg);

    // MESH SIZE CONFIGURATION
    if(choice==3) { no_nodes=8; no_rows=2; no_colums=4; }
    else if(choice==1 || choice==15 || choice==8) { no_nodes=16; no_rows=4; no_colums=4; }
    else if(choice==2 || choice==5 || choice==6 || choice==7 || choice==9 || choice==10 || choice==14) { no_nodes=12; no_rows=4; no_colums=3; }
    else if(choice==4) { no_nodes=32; no_rows=4; no_colums=8; }
    else if(choice==12) { no_nodes=24; no_rows=4; no_colums=6; }
    else if(choice==13) { no_nodes=30; no_rows=5; no_colums=6; }
    // ADDED 110 AND 113 TO 64-NODE (8x8) MESH
    else if(choice==17 || choice==19 || choice==20 || choice==21 || choice==22 || choice==23 || choice==62 || choice==100 || choice==104 || choice==116 || choice==102 || choice==103 || choice==105 || choice==106 || choice==107 || choice==108 || choice==110 || choice==113) { 
        no_nodes=64; no_rows=8; no_colums=8; 
    }
    else if(choice==40 || choice ==41 || choice==42) { no_nodes=72; no_rows=8; no_colums=9; }
    else if(choice==50 || choice ==51 || choice==52) { no_nodes=81; no_rows=9; no_colums=9; }
    else if(choice>=25 && choice<=30) { no_nodes=128; no_rows=8; no_colums=16; }
    else { 
        printf("Error: Graph ID %d is not configured in graph.c mapping table.\n", choice);
        return NULL; 
    }

    graph = allocate_memory(no_nodes);
    intialize_graph_info(no_nodes, no_rows, no_colums, 0);
    read_graph(graph, arg);

    for(unsigned short i=0; i<no_nodes; i++) {
        for(unsigned short j=i+1; j<no_nodes; j++) {
            float avg = (graph[i][j] + graph[j][i]) / 2.0f;
            graph[i][j] = graph[j][i] = avg;
        }
    }

    unsigned short no_edges = find_edges(graph, no_nodes);
    intialize_graph_info(no_nodes, no_rows, no_colums, no_edges);
    
    if (edges) free(edges);
    edges = (struct edge_info*)malloc(no_edges * sizeof(struct edge_info));
    intialize_edges(graph);
    
    return graph;
}