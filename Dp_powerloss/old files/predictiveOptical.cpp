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
#include <iomanip> // For cleaner output
#include "graph.h"
#include "predictive.h"
#include "optical.h"

using namespace std;

// --- Global Variable Definitions ---
extern struct graph_info Gr;
extern struct edge_info *edges;
struct virtual_address address;

// --- Helper Functions ---

void copy_arrays(unsigned short* source, unsigned short* destination) {
    int total_tiles = Gr.rows * Gr.colums;
    for(int i = 0; i < total_tiles; i++) {
        destination[i] = source[i];
    }
}

void intialize_array(unsigned short* array) {
    int total_tiles = Gr.rows * Gr.colums;
    for(int i = 0; i < total_tiles; i++) {
        array[i] = 0;
    }
}

void intialize_mapping_var(unsigned short* map) {
    int total_tiles = Gr.rows * Gr.colums;
    for(int i = 0; i < total_tiles; i++) {
        map[i] = (unsigned short)-1;
    }
}

void display_mapping(unsigned short* mapping) {
    for(int r = 0; r < Gr.rows; r++) {
        for(int c = 0; c < Gr.colums; c++) {
            if(mapping[r * Gr.colums + c] == (unsigned short)-1)
                cout << "X\t";
            else
                cout << mapping[r * Gr.colums + c] << "\t";
        }
        cout << endl;
    }
}

float get_communicatio_of_node(unsigned short node, float** G) {
    float comm = 0;
    for(int i = 0; i < Gr.nodes; i++) {
        comm += G[node][i] + G[i][node];
    }
    return comm;
}

unsigned short get_maximum_outgoing_edge_maped_node(unsigned short* core_mapping_flag, struct edge_info edge) {
    if(core_mapping_flag[edge.source] && core_mapping_flag[edge.destination]) return 0;
    if(core_mapping_flag[edge.source]) return 1;
    if(core_mapping_flag[edge.destination]) return 2;
    return 3;
}

// --- Initialization Functions ---

void intialize_virtual_add(void) {
    int total_tiles = Gr.rows * Gr.colums;
    address.row = (unsigned short int *)malloc(sizeof(unsigned short int) * total_tiles);
    address.colum = (unsigned short int *)malloc(sizeof(unsigned short int) * total_tiles);
    for(int r = 0; r < Gr.rows; r++) {
        for(int c = 0; c < Gr.colums; c++) {
            int id = r * Gr.colums + c;
            address.row[id] = r;
            address.colum[id] = c;
        }
    }
}

void read_graph(float** G, char* data) {
    unsigned short nodes_count;
    char buff[500];
    char file_name[250];
    fstream fp;

    sprintf(file_name, "App/Graph%s.txt", data);
    fp.open(file_name, ios::in);
    if(!fp.is_open()) {
        cerr << "Error: Could not open " << file_name << endl;
        return;
    }

    fp >> nodes_count;
    int row = 0, col = 0;
    while(row < Gr.nodes && fp >> buff) {
        if(strcmp(buff, "INF") == 0 || strcmp(buff, "inf") == 0) 
            G[row][col] = 0;
        else 
            G[row][col] = (float)atof(buff);
        
        col++;
        if(col >= nodes_count) { col = 0; row++; }
    }
    fp.close();
}

// --- Powerloss Heuristic Implementation ---

unsigned short find_min_powerloss_pos(unsigned short *core_mapping_flag, unsigned short node, unsigned short *pos, float** G, unsigned short* router_mapping_flag, unsigned short *mapping, unsigned short* inv_map, double **powerloss) {
    int total_tiles = Gr.rows * Gr.colums;
    float powloss_pos[128]; 
    float min_loss = -999999.0f;
    
    for(int i = 0; i < 128; i++) powloss_pos[i] = -999999.0f;

    for(int tile_cand = 0; tile_cand < total_tiles; tile_cand++) {
        if(router_mapping_flag[tile_cand] == 0) {
            float worst_loss_for_this_tile = 0.0f;
            bool connected = false;

            for(int other_node = 0; other_node < Gr.nodes; other_node++) {
                if(core_mapping_flag[other_node] == 1) {
                    if(G[node][other_node] > 0 || G[other_node][node] > 0) {
                        float loss = (float)powerloss[inv_map[other_node]][tile_cand];
                        if(loss < worst_loss_for_this_tile) worst_loss_for_this_tile = loss;
                        connected = true;
                    }
                }
            }
            if(!connected) worst_loss_for_this_tile = 0.0f;

            powloss_pos[tile_cand] = worst_loss_for_this_tile;
            if(worst_loss_for_this_tile > min_loss) min_loss = worst_loss_for_this_tile;
        }
    }

    unsigned short count = 0;
    for(int i = 0; i < total_tiles; i++) {
        if(router_mapping_flag[i] == 0 && (powloss_pos[i] >= min_loss - 0.0001f)) {
            pos[count++] = i;
        }
    }
    return count;
}

unsigned short predict_best_pos_PwrLoss(unsigned short *mapping, unsigned short* pos, float** G, unsigned short pos_count, unsigned short node, unsigned short mapping_count, unsigned short* core_mapping_flag, unsigned short* router_mapping_flag, unsigned short* best_map, float* bestcost, unsigned short* inv_map, double **powerloss) {
    unsigned short best_idx = 0;
    float max_final_val = -999999.0f;
    int total_tiles = Gr.rows * Gr.colums;

    for (unsigned short i = 0; i < pos_count; i++) {
        unsigned short* t_map = new unsigned short[total_tiles];
        copy_arrays(mapping, t_map);

        t_map[pos[i]] = node;
        
        double current_val = evaluatePowerLoss(t_map, powerloss);
        if (current_val > max_final_val) {
            max_final_val = (float)current_val;
            best_idx = i;
        }
        delete[] t_map;
    }
    return best_idx;
}

unsigned short * map_graph(int choice, float** G, unsigned short router_id, double **powerloss) {
    int total_tiles = Gr.rows * Gr.colums;
    unsigned short *router_flag = new unsigned short[total_tiles];
    unsigned short *core_flag = new unsigned short[Gr.nodes];
    unsigned short *pos = new unsigned short[total_tiles];
    unsigned short *mapping = new unsigned short[total_tiles];
    unsigned short *inv_map = new unsigned short[Gr.nodes];
    unsigned short *dummy_best_map = new unsigned short[total_tiles];
    float bc = -999999.0f;

    intialize_array(router_flag);
    intialize_array(core_flag);
    intialize_mapping_var(mapping);
    for(int i=0; i<Gr.nodes; i++) inv_map[i] = (unsigned short)-1;

    unsigned short first_node = 0;
    float max_c = -1.0f;
    for(int i=0; i<Gr.nodes; i++) {
        float c = get_communicatio_of_node(i, G);
        if(c > max_c) { max_c = c; first_node = i; }
    }

    mapping[router_id] = first_node;
    core_flag[first_node] = 1;
    router_flag[router_id] = 1;
    inv_map[first_node] = router_id;
    
    unsigned short count = 1;
    while (count < Gr.nodes) {
        unsigned short next_node = (unsigned short)-1;
        for(int i=0; i<Gr.nodes; i++) {
            if(core_flag[i] == 0) { next_node = i; break; }
        }
        if(next_node == (unsigned short)-1) break;

        intialize_array(pos);
        unsigned short p_count = find_min_powerloss_pos(core_flag, next_node, pos, G, router_flag, mapping, inv_map, powerloss);
        
        unsigned short b_idx = 0;
        if (p_count > 1) {
            b_idx = predict_best_pos_PwrLoss(mapping, pos, G, p_count, next_node, count, core_flag, router_flag, dummy_best_map, &bc, inv_map, powerloss);
        }
        
        unsigned short chosen_tile = pos[b_idx];
        mapping[chosen_tile] = next_node;
        core_flag[next_node] = 1;
        router_flag[chosen_tile] = 1;
        inv_map[next_node] = chosen_tile;
        count++;
    }

    delete[] router_flag; delete[] core_flag; delete[] pos; delete[] inv_map; delete[] dummy_best_map;
    return mapping;
}

// --- Parallel Execution Logic ---

struct PLossThreadResult {
    double bestLoss;
    unsigned short* bestMapping;
};

void powerloss_worker(int start, int end, float** G, double** powerloss, PLossThreadResult& result, mutex& mtx, int total_tiles) {
    result.bestLoss = -9999.0;
    result.bestMapping = new unsigned short[Gr.nodes];

    for (int i = start; i < end; i++) {
        unsigned short* m = map_graph(1, G, (unsigned short)i, powerloss);
        double l = evaluatePowerLoss(m, powerloss);

        // Print iteration result (requires mutex lock to avoid garbled text)
        {
            lock_guard<mutex> lock(mtx);
            cout << "Iteration Start Tile [" << setw(2) << i << "]: Worst-Case Power Loss = " 
                 << fixed << setprecision(4) << l << " dB" << endl;
        }

        if (l > result.bestLoss) {
            result.bestLoss = l;
            for(int n=0; n<Gr.nodes; n++) result.bestMapping[n] = m[n];
        }
        delete[] m;
    }
}

int main(int argc, char* argv[]) {
    if (argc < 3) {
        cout << "Usage: ./a.out <Graph_Number> <Choice_Number> [Threads]" << endl;
        return 1;
    }

    float** G = intialize_graph(argv[1], argv[1]);
    if (!G) return 1;
    intialize_virtual_add();
    
    int total_tiles = Gr.rows * Gr.colums;
    double** powerloss = (double**)malloc(total_tiles * sizeof(double*));
    for (int i = 0; i < total_tiles; i++) {
        powerloss[i] = (double*)malloc(total_tiles * sizeof(double));
    }
    read_powerloss(powerloss, atoi(argv[1]));

    unsigned short* best_map = new unsigned short[Gr.nodes];
    double global_best = -9999.0;
    int choice = atoi(argv[2]);

    cout << "\nStarting Optimization (all iterations will be shown below)...\n" << endl;

    if (choice == 2) {
        unsigned int num_threads = thread::hardware_concurrency();
        if (argc > 3) num_threads = atoi(argv[3]);
        if (num_threads > (unsigned int)total_tiles) num_threads = total_tiles;

        cout << "Launching " << num_threads << " threads...\n" << endl;

        vector<thread> threads;
        vector<PLossThreadResult> results(num_threads);
        mutex mtx;

        int chunk = total_tiles / num_threads;
        for (unsigned int t = 0; t < num_threads; t++) {
            int s = t * chunk;
            int e = (t == num_threads - 1) ? total_tiles : (t + 1) * chunk;
            threads.emplace_back(powerloss_worker, s, e, G, powerloss, ref(results[t]), ref(mtx), total_tiles);
        }

        for (auto& th : threads) th.join();

        for (unsigned int t = 0; t < num_threads; t++) {
            if (results[t].bestLoss > global_best) {
                global_best = results[t].bestLoss;
                for(int n=0; n<Gr.nodes; n++) best_map[n] = results[t].bestMapping[n];
            }
            delete[] results[t].bestMapping;
        }
    } else {
        for (int i = 0; i < total_tiles; i++) {
            unsigned short* m = map_graph(choice, G, (unsigned short)i, powerloss);
            double l = evaluatePowerLoss(m, powerloss);
            
            cout << "Iteration Start Tile [" << setw(2) << i << "]: Worst-Case Power Loss = " 
                 << fixed << setprecision(4) << l << " dB" << endl;

            if (l > global_best || i == 0) {
                global_best = l;
                for(int n=0; n<Gr.nodes; n++) best_map[n] = m[n];
            }
            delete[] m;
        }
    }

    cout << "\n********************************************" << endl;
    cout << "FINAL RESULTS FOR GRAPH " << argv[1] << endl;
    cout << "Best Worst-Case Power Loss Found: " << global_best << " dB" << endl;
    cout << "Final Mapping (Grid):" << endl;
    display_mapping(best_map);
    cout << "********************************************" << endl;

    char res_name[256];
    sprintf(res_name, "./results/result_Graph%s_PLoss.txt", argv[1]);
    ofstream res_file(res_name);
    res_file << "Worst-Case Power Loss: " << global_best << " dB" << endl;
    for(int i=0; i<total_tiles; i++) {
        res_file << best_map[i] << (i % Gr.colums == Gr.colums - 1 ? "\n" : "\t");
    }
    res_file.close();

    return 0;
}