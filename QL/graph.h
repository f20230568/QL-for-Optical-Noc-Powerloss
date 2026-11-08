#ifndef graph_h
#define graph_h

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

// Function Prototypes
void intialize_graph_info(unsigned short int,unsigned short int,unsigned short int,unsigned short int);
float** allocate_memory(unsigned short int);
unsigned short int find_edges(float**,unsigned short int);
void intialize_edges(float** );
float** intialize_graph(char*,char*);
void intialize_virtual_add(void);
void read_graph(float** G, char* data);

// <<< FIXED >>>: Added missing function declarations
void intialize_mapping_var(unsigned short* map);
void display_mapping(unsigned short* mapping);


#endif