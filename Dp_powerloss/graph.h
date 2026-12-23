#ifndef graph_h
#define graph_h

/* Task graph (IP core graph) and mesh size. */

struct graph_info
{
    unsigned short int nodes;    /* IP cores */
    unsigned short int rows;     /* mesh rows */
    unsigned short int colums;   /* mesh columns */
    unsigned short int edges;    /* undirected edges */
};

/* Traffic directions of an undirected edge (source < destination). */
#define EDGE_FWD 1   /* source -> destination carries traffic */
#define EDGE_BWD 2   /* destination -> source carries traffic */

struct edge_info
{
    unsigned short int source;       /* always source < destination */
    unsigned short int destination;
    float edge_weight;               /* (G[s][d] + G[d][s]) / 2, used for ordering */
    unsigned char dir;               /* EDGE_FWD | EDGE_BWD: directions with traffic */
};

extern struct graph_info Gr;
extern struct edge_info *edges;

/* Reads <GRAPH_DIR>/Graph<N>.txt (GRAPH_DIR defaults to "App"): the task count,
   then an n x n matrix (INF = no edge). The graph is made undirected with
   weight (G[i][j] + G[j][i]) / 2, and each edge records which directions
   carry traffic in the original (directed) matrix. Gr and edges are filled in, and the mesh is
   set from the task count. Exits with a message if the file is missing or the
   matrix has the wrong number of values. Returns the n x n weight matrix. */
float** intialize_graph(const char* graph_number);

/* Mesh shape for a given number of IP cores / routers. */
void set_grid_for_nodes(int nodes);
void set_grid_for_tiles(int tiles);

/* Total traffic in and out of a node. */
float get_cumulative_bandwidth(unsigned short node, float** G);

void free_graph(float** G);

#endif
