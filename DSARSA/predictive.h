#ifndef predictive_h
#define predictive_h

#include "graph.h"

// Basic Helpers
void copy_arrays(unsigned short* source, unsigned short* destination);
void intialize_array(unsigned short* array);
void intialize_mapping_var(unsigned short* map);
void display_mapping(unsigned short* mapping);
float get_communicatio_of_node(unsigned short node, float** G);
void intialize_virtual_add(void);

// Graph IO (Defined in graph.c / predictiveOptical.cpp)
float** intialize_graph(char* arg, char* name);
void read_graph(float** G, char* data);

// Mapping Heuristics
unsigned short find_min_powerloss_pos(unsigned short *core_mapping_flag, unsigned short node, unsigned short *pos, float** G, unsigned short* router_mapping_flag, unsigned short *mapping, unsigned short* inv_map, double **powerloss);
unsigned short predict_best_pos_PwrLoss(unsigned short *mapping, unsigned short* pos, float** G, unsigned short pos_count, unsigned short node, unsigned short mapping_count, unsigned short* core_mapping_flag, unsigned short* router_mapping_flag, unsigned short* best_map, float* bestcost, unsigned short* inv_map, double **powerloss);
unsigned short* map_graph(int choice, float** G, unsigned short router_id, double **powerloss);

#endif // predictive_h