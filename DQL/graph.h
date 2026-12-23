#ifndef graph_h
#define graph_h

#define graph_nodes 64

/* Threshold below which a communication weight is treated as "no edge". */
#define GRAPH_EPS 1e-6f

struct graph_info
{
    unsigned short int nodes;
    unsigned short int rows;
    unsigned short int colums;
    unsigned short int edges;
};

struct edge_info
{
    unsigned short int source;
    unsigned short int destination;
    float edge_weight;
};

struct virtual_address
{
    unsigned short int *row;
    unsigned short int *colum;
};

/* Globals defined in graph.c */
extern struct graph_info Gr;
extern struct edge_info *edges;

/* Directed application graph exactly as read from App/Graph<N>.txt
   (before symmetrisation). G_raw[a][b] > 0 means task a sends to task b.
   Needed because the power-loss matrix is directional (powerloss[src][dst]),
   e.g. with Odd-Even routing the path a->b differs from b->a. */
extern float **G_raw;

void intialize_graph_info(unsigned short int, unsigned short int, unsigned short int, unsigned short int);
float** allocate_memory(unsigned short int);
void free_graph_memory(float**, unsigned short int);
unsigned short int find_edges(float**, unsigned short int);
void intialize_edges(float**);
float** intialize_graph(char*, char*);

#endif
