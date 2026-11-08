#include <iostream>
#include <stdlib.h>
#include <stdio.h>
#include <fstream>
#include <string.h>
#include <math.h>
#include <thread>
#include <mutex>
#include <vector>
#include <algorithm>
#include "graph.h"
#include "predictive.h"
#include "optical.h"
#include "qlearning.h"

using namespace std;
extern struct graph_info Gr;
extern struct edge_info *edges;
struct virtual_address address;

void copy_arrays(unsigned short* source, unsigned short* destination) {
    for(int i = 0; i < Gr.rows * Gr.colums; i++) destination[i] = source[i];
}
void intialize_array(unsigned short* array) {
    for(int i = 0; i < Gr.rows * Gr.colums; i++) array[i] = 0;
}
void intialize_mapping_var(unsigned short* map) {
    for(int i = 0; i < Gr.rows * Gr.colums; i++) map[i] = (unsigned short)-1;
}
void display_mapping(unsigned short* mapping) {
    for(int r = 0; r < Gr.rows; r++) {
        for(int c = 0; c < Gr.colums; c++) {
            unsigned short val = mapping[r * Gr.colums + c];
            if(val == (unsigned short)-1) cout << "X\t"; else cout << val << "\t";
        }
        cout << endl;
    }
}
float get_communicatio_of_node(unsigned short node, float** G) {
    float comm = 0;
    for(int i = 0; i < Gr.nodes; i++) comm += G[node][i] + G[i][node];
    return comm;
}
void intialize_virtual_add(void) {
    int N = Gr.rows * Gr.colums;
    address.row = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    address.colum = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    for(int r = 0; r < Gr.rows; r++)
        for(int c = 0; c < Gr.colums; c++) {
            int id = r * Gr.colums + c;
            address.row[id] = r; address.colum[id] = c;
        }
}
void read_graph(float** G, char* data) {
    unsigned short nodes_count; char buff[500], file_name[250]; fstream fp;
    sprintf(file_name, "App/Graph%s.txt", data);
    fp.open(file_name, ios::in);
    if(!fp.is_open()) return;
    fp >> nodes_count;
    int row = 0, col = 0;
    while(row < Gr.nodes && fp >> buff) {
        if(strcmp(buff, "INF") == 0 || strcmp(buff, "inf") == 0) G[row][col] = 0;
        else G[row][col] = (float)atof(buff);
        col++; if(col >= nodes_count) { col = 0; row++; }
    }
    fp.close();
}

unsigned short find_min_powerloss_pos(unsigned short *core_mapping_flag, unsigned short node, unsigned short *pos, float** G, unsigned short* router_mapping_flag, unsigned short *mapping, unsigned short* inv_map, double **powerloss) {
    int N = Gr.rows * Gr.colums;
    float powloss_pos[128], min_loss = -999999.0f;
    for(int i = 0; i < 128; i++) powloss_pos[i] = -999999.0f;

    for(int tile_cand = 0; tile_cand < N; tile_cand++) {
        if(router_mapping_flag[tile_cand] == 0) {
            float worst_loss = 0.0f; bool connected = false;
            for(int other = 0; other < Gr.nodes; other++) {
                if(core_mapping_flag[other] == 1 && (G[node][other] > 1e-6 || G[other][node] > 1e-6)) {
                    float l = (float)powerloss[inv_map[other]][tile_cand];
                    if(l < worst_loss) worst_loss = l; connected = true;
                }
            }
            if(!connected) worst_loss = 0.0f;
            powloss_pos[tile_cand] = worst_loss;
            if(worst_loss > min_loss) min_loss = worst_loss;
        }
    }
    unsigned short count = 0;
    for(int i = 0; i < N; i++) if(router_mapping_flag[i] == 0 && powloss_pos[i] >= min_loss - 0.0001f) pos[count++] = i;
    return count;
}

unsigned short predict_best_pos_PwrLoss(unsigned short *mapping, unsigned short* pos, float** G, unsigned short pos_count, unsigned short node, unsigned short mapping_count, unsigned short* core_mapping_flag, unsigned short* router_mapping_flag, unsigned short* best_map, float* bestcost, unsigned short* inv_map, double **powerloss) {
    unsigned short best_idx = 0; float max_f = -999999.0f;
    int N = Gr.rows * Gr.colums;
    for (unsigned short i = 0; i < pos_count; i++) {
        unsigned short* t_map = new unsigned short[N]; copy_arrays(mapping, t_map);
        t_map[pos[i]] = node;
        double cur = evaluatePowerLoss(t_map, powerloss);
        if (cur > max_f) { max_f = (float)cur; best_idx = i; }
        delete[] t_map;
    }
    return best_idx;
}

unsigned short * map_graph_ql_powerloss(QLearningAgent *agent, int training, float** G, unsigned short start_tile, double **powerloss) {
    int N = Gr.rows * Gr.colums;
    unsigned short *mapping = new unsigned short[N], *core_flag = new unsigned short[Gr.nodes], *router_flag = new unsigned short[N], *inv_map = new unsigned short[Gr.nodes];
    intialize_mapping_var(mapping); intialize_array(core_flag); intialize_array(router_flag);
    for(int i=0; i<Gr.nodes; i++) inv_map[i] = -1;

    unsigned short first_node = 0; float max_c = -1.0f;
    for(int i=0; i<Gr.nodes; i++) { float c = get_communicatio_of_node(i, G); if(c > max_c) { max_c = c; first_node = i; } }

    mapping[start_tile] = first_node; core_flag[first_node] = 1; router_flag[start_tile] = 1; inv_map[first_node] = start_tile;
    unsigned short count = 1;
    while(count < Gr.nodes) {
        unsigned short next_node = -1;
        for(int i=0; i<Gr.nodes; i++) if(core_flag[i] == 0) { next_node = i; break; }
        unsigned short pos[128], p_count = find_min_powerloss_pos(core_flag, next_node, pos, G, router_flag, mapping, inv_map, powerloss);
        unsigned short b_idx = 0;
        if(p_count > 1) b_idx = ql_select_action(agent, mapping, core_flag, router_flag, inv_map, next_node, pos, p_count, G, powerloss, count, training);
        unsigned short chosen = pos[b_idx];
        mapping[chosen] = next_node; core_flag[next_node] = 1; router_flag[chosen] = 1; inv_map[next_node] = chosen;
        count++;
    }
    delete[] core_flag; delete[] router_flag; delete[] inv_map; return mapping;
}

unsigned short * map_graph(int choice, float** G, unsigned short router_id, double **powerloss) {
    int N = Gr.rows * Gr.colums;
    unsigned short *router_flag = new unsigned short[N], *core_flag = new unsigned short[Gr.nodes], *pos = new unsigned short[N], *mapping = new unsigned short[N], *inv_map = new unsigned short[Gr.nodes], *dm = new unsigned short[N];
    float bc = -999999.0f;
    intialize_array(router_flag); intialize_array(core_flag); intialize_mapping_var(mapping);
    for(int i=0; i<Gr.nodes; i++) inv_map[i] = -1;

    unsigned short first_node = 0; float max_c = -1.0f;
    for(int i=0; i<Gr.nodes; i++) { float c = get_communicatio_of_node(i, G); if(c > max_c) { max_c = c; first_node = i; } }
    mapping[router_id] = first_node; core_flag[first_node] = 1; router_flag[router_id] = 1; inv_map[first_node] = router_id;
    
    unsigned short count = 1;
    while (count < Gr.nodes) {
        unsigned short next_node = -1;
        for(int i=0; i<Gr.nodes; i++) if(core_flag[i] == 0) { next_node = i; break; }
        intialize_array(pos);
        unsigned short p_count = find_min_powerloss_pos(core_flag, next_node, pos, G, router_flag, mapping, inv_map, powerloss);
        unsigned short b_idx = 0;
        if (p_count > 1) b_idx = predict_best_pos_PwrLoss(mapping, pos, G, p_count, next_node, count, core_flag, router_flag, dm, &bc, inv_map, powerloss);
        unsigned short chosen = pos[b_idx];
        mapping[chosen] = next_node; core_flag[next_node] = 1; router_flag[chosen] = 1; inv_map[next_node] = chosen;
        count++;
    }
    delete[] router_flag; delete[] core_flag; delete[] pos; delete[] inv_map; delete[] dm; return mapping;
}

int main(int argc, char* argv[]) {
    if (argc < 3) return 1;
    float** G = intialize_graph(argv[1], argv[1]);
    intialize_virtual_add();
    int N = Gr.rows * Gr.colums;

    double** powerloss = (double**)malloc(N * sizeof(double*));
    for(int i=0; i<N; i++) powerloss[i] = (double*)malloc(N * sizeof(double));
    read_powerloss(powerloss, atoi(argv[1]));

    bool ****validcomm = (bool****)malloc(N*sizeof(bool***));
    double ****crosstalk = (double****)malloc(N*sizeof(double***));
    for(int i=0; i<N; i++) {
        validcomm[i] = (bool***)malloc(N*sizeof(bool**));
        crosstalk[i] = (double***)malloc(N*sizeof(double**));
        for(int j=0; j<N; j++) {
            validcomm[i][j] = (bool**)malloc(N*sizeof(bool*));
            crosstalk[i][j] = (double**)malloc(N*sizeof(double*));
            for(int k=0; k<N; k++) {
                validcomm[i][j][k] = (bool*)malloc(N*sizeof(bool));
                crosstalk[i][j][k] = (double*)malloc(N*sizeof(double));
            }
        }
    }
    read_validcomm(validcomm, atoi(argv[1])); read_crosstalk(crosstalk, atoi(argv[1]));

    unsigned short* best_map = new unsigned short[N];
    double global_best_ploss = -9999.0;
    int choice = atoi(argv[2]);

    if (choice == 3) {
        QLearningAgent agent; ql_init(&agent, 0.001, 0.3);
        int eps = (argc > 3 ? atoi(argv[3]) : N*5);
        for(int ep=0; ep < eps; ep++) {
            ql_reset_episode(&agent);
            unsigned short* m = map_graph_ql_powerloss(&agent, 1, G, ep % N, powerloss);
            double loss = evaluatePowerLoss(m, powerloss);
            ql_update_episode(&agent, loss);
            if(loss > global_best_ploss) { global_best_ploss = loss; for(int i=0; i<N; i++) best_map[i]=m[i]; }
            delete[] m;
        }
        char wf[100]; sprintf(wf, "./results/qweights_ploss_Graph%s.txt", argv[1]); ql_save_weights(&agent, wf);
    } else {
        QLearningAgent agent; 
        if(choice == 4) { char wf[100]; sprintf(wf, "./results/qweights_ploss_Graph%s.txt", argv[1]); ql_load_weights(&agent, wf); agent.epsilon = 0; }
        for(int i=0; i<N; i++) {
            unsigned short* m = (choice == 4) ? map_graph_ql_powerloss(&agent, 0, G, i, powerloss) : map_graph(choice, G, i, powerloss);
            double loss = evaluatePowerLoss(m, powerloss);
            double snr; evaluateSNR(m, powerloss, validcomm, crosstalk, &snr);
            cout << "Iteration Tile " << i << " | PLoss: " << loss << " dB | SNR: " << snr << " dB" << endl;
            if(loss > global_best_ploss) { global_best_ploss = loss; for(int j=0; j<N; j++) best_map[j]=m[j]; }
            delete[] m;
        }
    }

    double final_snr; evaluateSNR(best_map, powerloss, validcomm, crosstalk, &final_snr);
    cout << "\n--- Final Result ---" << endl;
    cout << "Best WC Power Loss: " << global_best_ploss << " dB" << endl;
    cout << "Corresponding SNR:  " << final_snr << " dB" << endl;
    display_mapping(best_map);
    return 0;
}