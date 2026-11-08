#include <iostream>
#include <stdlib.h>
#include <stdio.h>
#include <fstream>
#include <string.h>
#include <math.h>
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

// Definition of the global mapping initialization
void intialize_mapping_var(unsigned short* map) {
    for(int i = 0; i < Gr.rows * Gr.colums; i++) map[i] = (unsigned short)-1;
}

// Missing function: Initialize physical coordinates for the mesh tiles
void intialize_virtual_add(void) {
    int N = Gr.rows * Gr.colums;
    address.row = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    address.colum = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    for(int r = 0; r < Gr.rows; r++) {
        for(int c = 0; c < Gr.colums; c++) {
            int id = r * Gr.colums + c;
            address.row[id] = r; 
            address.colum[id] = c;
        }
    }
}

// Missing function: Read the application graph matrix from a file
void read_graph(float** G, char* data) {
    unsigned short nodes_count;
    char buff[500], file_name[250];
    fstream fp;
    sprintf(file_name, "App/Graph%s.txt", data);
    fp.open(file_name, ios::in);
    if(!fp.is_open()) {
        printf("Error: Application graph file %s not found!\n", file_name);
        return;
    }
    fp >> nodes_count;
    int row = 0, col = 0;
    while(row < Gr.nodes && fp >> buff) {
        if(strcmp(buff, "INF") == 0 || strcmp(buff, "inf") == 0) {
            G[row][col] = 0;
        } else {
            G[row][col] = (float)atof(buff);
        }
        col++;
        if(col >= nodes_count) {
            col = 0;
            row++;
        }
    }
    fp.close();
}

// Faster candidate selector for PowerLoss training
unsigned short find_min_powerloss_pos_fast(unsigned short node, unsigned short* pos, unsigned short* core_flag, unsigned short* router_flag, unsigned short* mapping, unsigned short* inv_map, double** powerloss, float** G) {
    int N = Gr.rows * Gr.colums;
    float best_pl = -9999.0f;
    vector<float> scores(N, -9999.0f);

    for (int t = 0; t < N; t++) {
        if (router_flag[t] == 0) {
            float worst_neighbor_pl = 0.0f;
            bool has_neighbor = false;
            for (int neighbor = 0; neighbor < Gr.nodes; neighbor++) {
                if (core_flag[neighbor] == 1 && (G[node][neighbor] > 0)) {
                    float pl = (float)powerloss[t][inv_map[neighbor]];
                    if (!has_neighbor || pl < worst_neighbor_pl) worst_neighbor_pl = pl;
                    has_neighbor = true;
                }
            }
            scores[t] = has_neighbor ? worst_neighbor_pl : -0.1f; 
            if (scores[t] > best_pl) best_pl = scores[t];
        }
    }

    unsigned short count = 0;
    for (int i = 0; i < N; i++) {
        if (router_flag[i] == 0 && scores[i] >= best_pl - 0.01f) {
            pos[count++] = i;
        }
    }
    return count;
}

unsigned short find_next_node(unsigned short* core_flag, float** G) {
    unsigned short next = (unsigned short)-1;
    float max_c = -1.0f;
    for (int i = 0; i < Gr.nodes; i++) {
        if (core_flag[i] == 0) {
            float c = 0;
            for (int j = 0; j < Gr.nodes; j++) if (core_flag[j] == 1) c += G[i][j];
            if (c > max_c) { max_c = c; next = i; }
        }
    }
    if (next == (unsigned short)-1) {
        for (int i = 0; i < Gr.nodes; i++) if (core_flag[i] == 0) return i;
    }
    return next;
}

unsigned short* map_graph_ql(QLearningAgent *agent, int training, float** G, unsigned short start_tile, double** powerloss) {
    int N = Gr.rows * Gr.colums;
    unsigned short *mapping = new unsigned short[N], *core_flag = new unsigned short[Gr.nodes], *router_flag = new unsigned short[N], *inv_map = new unsigned short[Gr.nodes];
    intialize_mapping_var(mapping); 
    for(int i=0; i<Gr.nodes; i++) { core_flag[i] = 0; inv_map[i] = -1; }
    for(int i=0; i<N; i++) router_flag[i] = 0;

    unsigned short node = 0; float max_comm = -1.0f;
    for(int i=0; i<Gr.nodes; i++) {
        float sum = 0; for(int j=0; j<Gr.nodes; j++) sum += G[i][j];
        if(sum > max_comm) { max_comm = sum; node = i; }
    }
    mapping[start_tile] = node; core_flag[node] = 1; router_flag[start_tile] = 1; inv_map[node] = start_tile;

    for (int step = 1; step < Gr.nodes; step++) {
        unsigned short next_node = find_next_node(core_flag, G);
        unsigned short pos[128];
        unsigned short p_count = find_min_powerloss_pos_fast(next_node, pos, core_flag, router_flag, mapping, inv_map, powerloss, G);
        unsigned short b_idx = ql_select_action(agent, mapping, core_flag, router_flag, inv_map, next_node, pos, p_count, G, powerloss, step, training);
        unsigned short chosen_tile = pos[b_idx];
        mapping[chosen_tile] = next_node;
        core_flag[next_node] = 1;
        router_flag[chosen_tile] = 1;
        inv_map[next_node] = chosen_tile;
    }
    delete[] core_flag; delete[] router_flag; delete[] inv_map;
    return mapping;
}

void display_mapping(unsigned short* mapping) {
    cout << "\nMapping: " << endl;
    for (int r = 0; r < Gr.rows; r++) {
        for (int c = 0; c < Gr.colums; c++) {
            unsigned short task = mapping[r * Gr.colums + c];
            if (task == (unsigned short)-1)
                printf("[ -- ] ");
            else
                printf("[%4d] ", task);
        }
        cout << endl;
    }
}

int main(int argc, char* argv[]) {
    if (argc < 2) return 1;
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
        crosstalk[i] = (double***)malloc(N*sizeof(bool**));
        for(int j=0; j<N; j++) {
            validcomm[i][j] = (bool**)malloc(N*sizeof(bool*));
            crosstalk[i][j] = (double**)malloc(N*sizeof(bool*));
            for(int k=0; k<N; k++) {
                validcomm[i][j][k] = (bool*)malloc(N*sizeof(bool));
                crosstalk[i][j][k] = (double*)malloc(N*sizeof(double));
            }
        }
    }
    read_validcomm(validcomm, atoi(argv[1])); 
    read_crosstalk(crosstalk, atoi(argv[1]));

    int choice = (argc > 2) ? atoi(argv[2]) : 4;
    QLearningAgent agent;
    unsigned short* best_map = new unsigned short[N];
    double global_best_ploss = -999.0;

    if (choice == 3) {
        ql_init(&agent, 0.001, 0.3);
        int episodes = (argc > 3) ? atoi(argv[3]) : N * 10;
        cout << "Training for " << episodes << " episodes..." << endl;
        for (int i = 0; i < episodes; i++) {
            ql_reset_episode(&agent);
            unsigned short* m = map_graph_ql(&agent, 1, G, i % N, powerloss);
            double pl = evaluatePowerLoss(m, powerloss);
            ql_update_episode(&agent, pl);
            if (pl > global_best_ploss) {
                global_best_ploss = pl;
                for(int j=0; j<N; j++) best_map[j] = m[j];
            }
            delete[] m;
            if (i % 500 == 0) cout << "Episode " << i << " Best PL: " << global_best_ploss << endl;
        }
        char wf[100]; sprintf(wf, "./results/qweights_ploss_Graph%s.txt", argv[1]);
        ql_save_weights(&agent, wf);
    } else {
        char wf[100]; sprintf(wf, "./results/qweights_ploss_Graph%s.txt", argv[1]);
        if (ql_load_weights(&agent, wf) != 0) { cout << "Weights not found!" << endl; return 1; }
        agent.epsilon = 0;
        for (int i = 0; i < N; i++) {
            unsigned short* m = map_graph_ql(&agent, 0, G, i, powerloss);
            double pl = evaluatePowerLoss(m, powerloss);
            double snr; evaluateSNR(m, powerloss, validcomm, crosstalk, &snr);
            cout << "Start Tile " << i << " | PLoss: " << pl << " | SNR: " << snr << endl;
            if (pl > global_best_ploss) {
                global_best_ploss = pl;
                for(int j=0; j<N; j++) best_map[j] = m[j];
            }
            delete[] m;
        }
    }
    double final_snr; evaluateSNR(best_map, powerloss, validcomm, crosstalk, &final_snr);
    cout << "\nOptimization Complete." << endl;
    cout << "Best Worst-Case Power Loss: " << global_best_ploss << " dB" << endl;
    cout << "SNR at this Power Loss: " << final_snr << " dB" << endl;
    display_mapping(best_map);
    return 0;
}