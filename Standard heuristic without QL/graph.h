#ifndef graph_h
#define graph_h
#define graph_nodes 64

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
    //unsigned short int row;
	//unsigned short int colum;
};

/* Directed application graph exactly as read from App/Graph<N>.txt, before it
   is made undirected. G_raw[a][b] != 0 means task a sends data to task b.
   Needed because the power-loss and crosstalk files are directional
   (powerloss[src_tile][dst_tile] differs from powerloss[dst_tile][src_tile]). */
extern float **G_raw;

/* For the (undirected) task pair a-b, sets *ab = 1 if a sends to b and
   *ba = 1 if b sends to a. If the raw graph has neither, both are set. */
void task_directions(unsigned short a, unsigned short b, int *ab, int *ba);

void intialize_graph_info(unsigned short int,unsigned short int,unsigned short int,unsigned short int);
float** allocate_memory(unsigned short int);
void copy_graph(float**,float(*)[graph_nodes],unsigned short int);
unsigned short int find_edges(float**,unsigned short int);
void intialize_edges(float** );
float** intialize_graph(char*,char*);
#endif
