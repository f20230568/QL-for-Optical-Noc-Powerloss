#ifndef predictive_h
#define predictive_h

#include "graph.h"

void short_edges(void);
void display_edges(void);
void copy_arrays(unsigned short* source, unsigned short* destination);
void intialize_array(unsigned short* array);
float get_communicatio_of_node(unsigned short node, float** G);
unsigned short get_maximum_outgoing_edge_maped_node(unsigned short* core_mapping_flag, struct edge_info edge);
unsigned short int hop_count(unsigned short node1, unsigned short node2);
unsigned short find_min_comm_pos(unsigned short* core_mapping_flag, unsigned short node, unsigned short* pos, float** G, unsigned short int* router_mapping_flag, unsigned short* mapping, unsigned short* inv_map);
unsigned short find_min_powerloss_pos(unsigned short* core_mapping_flag, unsigned short node, unsigned short* pos, float** G, unsigned short int* router_mapping_flag, unsigned short* mapping, unsigned short* inv_map, double** powerloss);
unsigned short predict_best_pos_PwrLoss(unsigned short* mapping, unsigned short* pos, float** G, unsigned short pos_count, unsigned short node, unsigned short mapping_count, unsigned short* core_mapping_flag, unsigned short* router_mapping_flag, unsigned short* best_map, float* bestcost, unsigned short* inv_map, double** powerloss);
void display_mapping(unsigned short* mapping);
unsigned short* map_graph(int choice, float** G, unsigned short router_id, double** powerloss);
void read_graph(float** G, char* data);
void intialize_virtual_add(void);

#endif
