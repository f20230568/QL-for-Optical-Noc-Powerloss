#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include "graph.h"
#include "qlearning.h"

extern struct graph_info Gr;

void ql_init(QLearningAgent *agent, double learning_rate, double epsilon) {
    memset(agent, 0, sizeof(*agent));
    agent->learning_rate = learning_rate;
    agent->epsilon = epsilon;
    for (int i = 0; i < QL_NUM_FEATURES; i++) agent->weights[i] = ((double)rand() / RAND_MAX - 0.5) * 0.01;
}

void ql_extract_features(double *features, unsigned short *mapping, unsigned short *core_mapping_flag, unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node, unsigned short tile_id, float **G, double **powerloss, unsigned short mapping_count) {
    features[0] = 1.0; 
    features[1] = (double)mapping_count / Gr.nodes;

    double wc_ploss = -200.0, sum_ploss = 0.0;
    int mapped_neighbors = 0;

    for (int i = 0; i < Gr.nodes; i++) {
        if ((G[node][i] > 1e-6 || G[i][node] > 1e-6) && core_mapping_flag[i] == 1) {
            mapped_neighbors++;
            double pl = powerloss[tile_id][inv_map[i]];
            if (pl > wc_ploss) wc_ploss = pl;
            sum_ploss += pl;
        }
    }
    features[2] = (mapped_neighbors > 0) ? (wc_ploss / 100.0) : -1.0;
    features[3] = (mapped_neighbors > 0) ? (sum_ploss / (mapped_neighbors * 100.0)) : -1.0;

    int r = tile_id / Gr.colums, c = tile_id % Gr.colums;
    double cr = (Gr.rows-1)/2.0, cc = (Gr.colums-1)/2.0;
    features[4] = 1.0 - (fabs(r - cr) + fabs(c - cc)) / (cr + cc + 0.5);
    features[5] = (double)mapped_neighbors / Gr.nodes;
}

double ql_compute_q(QLearningAgent *agent, double *features) {
    double q = 0.0;
    for (int i = 0; i < QL_NUM_FEATURES; i++) q += agent->weights[i] * features[i];
    return q;
}

unsigned short ql_select_action(QLearningAgent *agent, unsigned short *mapping, unsigned short *core_mapping_flag, unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node, unsigned short *pos, unsigned short pos_count, float **G, double **powerloss, unsigned short mapping_count, int training) {
    double best_q = -1e30, features[QL_NUM_FEATURES], best_features[QL_NUM_FEATURES];
    unsigned short best_idx = 0;

    if (training && ((double)rand() / RAND_MAX) < agent->epsilon) {
        best_idx = rand() % pos_count;
        ql_extract_features(features, mapping, core_mapping_flag, router_mapping_flag, inv_map, node, pos[best_idx], G, powerloss, mapping_count);
        if (agent->episode_len < QL_MAX_EPISODE_STEPS) {
            memcpy(agent->episode[agent->episode_len].features, features, sizeof(double)*QL_NUM_FEATURES);
            agent->episode_len++;
        }
        return best_idx;
    }

    for (unsigned short i = 0; i < pos_count; i++) {
        ql_extract_features(features, mapping, core_mapping_flag, router_mapping_flag, inv_map, node, pos[i], G, powerloss, mapping_count);
        double q = ql_compute_q(agent, features);
        if (q > best_q) { best_q = q; best_idx = i; memcpy(best_features, features, sizeof(double)*QL_NUM_FEATURES); }
    }
    if (training && agent->episode_len < QL_MAX_EPISODE_STEPS) {
        memcpy(agent->episode[agent->episode_len].features, best_features, sizeof(double)*QL_NUM_FEATURES);
        agent->episode_len++;
    }
    return best_idx;
}

void ql_reset_episode(QLearningAgent *agent) { agent->episode_len = 0; }

void ql_update_episode(QLearningAgent *agent, double final_reward) {
    double reward = final_reward / 100.0;
    for (int t = 0; t < agent->episode_len; t++) {
        double q = ql_compute_q(agent, agent->episode[t].features);
        double delta = reward - q;
        if (delta > 1.0) delta = 1.0; else if (delta < -1.0) delta = -1.0;
        for (int i = 0; i < QL_NUM_FEATURES; i++) {
            double upd = agent->learning_rate * delta * agent->episode[t].features[i];
            if (std::isfinite(upd)) agent->weights[i] += upd;
        }
    }
    agent->episodes_trained++;
    if (agent->epsilon > 0.05) agent->epsilon *= 0.995;
}

int ql_save_weights(QLearningAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "w"); if (!f) return -1;
    fprintf(f, "%d %d\n", QL_NUM_FEATURES, agent->episodes_trained);
    for (int i = 0; i < QL_NUM_FEATURES; i++) fprintf(f, "%.15e\n", agent->weights[i]);
    fprintf(f, "%.15e\n", agent->epsilon);
    fclose(f); return 0;
}

int ql_load_weights(QLearningAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "r"); if (!f) return -1;
    int nf, ep; 
    if (fscanf(f, "%d %d", &nf, &ep) != 2 || nf != QL_NUM_FEATURES) { fclose(f); return -1; }
    agent->episodes_trained = ep;
    for (int i = 0; i < QL_NUM_FEATURES; i++) {
        if (fscanf(f, "%le", &agent->weights[i]) != 1) { /* handle error */ }
    }
    if (fscanf(f, "%le", &agent->epsilon) != 1) { /* handle error */ }
    fclose(f); return 0;
}