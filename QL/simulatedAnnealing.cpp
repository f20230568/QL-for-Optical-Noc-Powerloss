#include <iostream>
#include <vector>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <numeric>
#include <algorithm>
#include <iomanip>

#include "graph.h"
#include "optical.h"

using namespace std;

extern struct graph_info Gr;
extern struct edge_info *edges;
extern struct virtual_address address;

// Cost function: lower is better.
double calculate_cost(unsigned short* mapping, double** powerloss, bool**** validcomm, double**** crosstalk) {
    double loss = evaluatePowerLoss(mapping, powerloss);
    double snr;
    evaluateSNR(mapping, powerloss, validcomm, crosstalk, &snr);

    double penalty = 0.0;
    if (snr < 0) {
        penalty = 1000.0 - (snr * 10.0); 
    }
    return -loss + penalty;
}

unsigned short* map_graph_simulated_annealing(double** powerloss, bool**** validcomm, double**** crosstalk, float** G) {
    int N_tiles = Gr.rows * Gr.colums;
    unsigned short* current_mapping = new unsigned short[N_tiles];
    unsigned short* best_mapping = new unsigned short[N_tiles];

    vector<unsigned short> tasks(Gr.nodes);
    iota(tasks.begin(), tasks.end(), 0);
    random_shuffle(tasks.begin(), tasks.end());

    intialize_mapping_var(current_mapping);
    for(int i=0; i<Gr.nodes; ++i) {
        current_mapping[i] = tasks[i];
    }
    copy(current_mapping, current_mapping + N_tiles, best_mapping);
    
    double current_cost = calculate_cost(current_mapping, powerloss, validcomm, crosstalk);
    double best_cost = current_cost;

    double T = 1000.0;
    double T_min = 0.001;
    double alpha = 0.998;

    cout << "Starting Simulated Annealing... (Initial Cost: " << fixed << setprecision(2) << current_cost << ")" << endl;
    
    while (T > T_min) {
        for(int i=0; i < 200; i++) {
            unsigned short* new_mapping = new unsigned short[N_tiles];
            copy(current_mapping, current_mapping + N_tiles, new_mapping);

            int rand_tile1 = rand() % N_tiles;
            int rand_tile2 = rand() % N_tiles;
            swap(new_mapping[rand_tile1], new_mapping[rand_tile2]);

            double new_cost = calculate_cost(new_mapping, powerloss, validcomm, crosstalk);
            
            if (new_cost < current_cost || exp((current_cost - new_cost) / T) > ((double)rand() / RAND_MAX)) {
                copy(new_mapping, new_mapping + N_tiles, current_mapping);
                current_cost = new_cost;
            }
            
            if (current_cost < best_cost) {
                best_cost = current_cost;
                copy(current_mapping, current_mapping + N_tiles, best_mapping);
            }
            delete[] new_mapping;
        }
        T *= alpha;
    }
    
    cout << "Simulated Annealing finished. Best cost found: " << fixed << setprecision(2) << best_cost << endl;
    delete[] current_mapping;
    return best_mapping;
}

int main(int argc, char* argv[]) {
    if (argc < 2) {
        cout << "Usage: ./sa_mapper <graph_number>" << endl;
        return 1;
    }

    srand(time(0));
    float** G = intialize_graph(argv[1], argv[1]);
    if (!G) { cerr << "Graph initialization failed." << endl; return 1; }
    intialize_virtual_add();
    int N = Gr.rows * Gr.colums;

    double** powerloss = (double**)malloc(N * sizeof(double*));
    for(int i=0; i<N; i++) powerloss[i] = (double*)malloc(N * sizeof(double));
    read_powerloss(powerloss, atoi(argv[1]));

    bool ****validcomm = (bool****)malloc(N*sizeof(bool***));
    double ****crosstalk = (double****)malloc(N*sizeof(double***));
    for(int i=0; i<N; i++) {
        validcomm[i] = (bool***)malloc(N*sizeof(bool**)); crosstalk[i] = (double***)malloc(N*sizeof(double**));
        for(int j=0; j<N; j++) {
            validcomm[i][j] = (bool**)malloc(N*sizeof(bool*)); crosstalk[i][j] = (double**)malloc(N*sizeof(double*));
            for(int k=0; k<N; k++) {
                validcomm[i][j][k] = (bool*)malloc(N*sizeof(bool)); crosstalk[i][j][k] = (double*)malloc(N*sizeof(double));
            }
        }
    }
    read_validcomm(validcomm, atoi(argv[1])); read_crosstalk(crosstalk, atoi(argv[1]));

    unsigned short* final_map = map_graph_simulated_annealing(powerloss, validcomm, crosstalk, G);

    double final_loss = evaluatePowerLoss(final_map, powerloss);
    double final_snr;
    evaluateSNR(final_map, powerloss, validcomm, crosstalk, &final_snr);
    
    cout << "\n--- Final Result ---" << endl;
    cout << "Best WC Power Loss: " << final_loss << " dB" << endl;
    cout << "Corresponding SNR:  " << final_snr << " dB" << endl;
    display_mapping(final_map);
    
    delete[] final_map;
    return 0;
}