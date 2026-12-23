#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <algorithm>
#include "graph.h"
#include "optical.h"
#include "qlearning.h"

static double g_pl_scale = 1.0;

void ql_set_pl_scale(double scale) {
    g_pl_scale = (scale > 1e-9) ? scale : 1.0;
}

void ql_init(QLearningAgent *agent, double learning_rate, double epsilon) {
    memset(agent, 0, sizeof(*agent));
    agent->learning_rate = learning_rate;
    agent->epsilon = epsilon;
    agent->discount = 1.0;
    for (int i = 0; i < QL_NUM_FEATURES; i++)
        agent->weights[i] = ((double)rand() / RAND_MAX - 0.5) * 0.01;   /* U(-0.005, 0.005) */
}

/*
 * phi(s,a) for placing task `node` on tile `tile_id`. Every entry is set.
 * |loss| is used everywhere, so "smaller = closer to 0 dB = better"
 * regardless of the sign convention of the power-loss files.
 *
 *  0  bias
 *  1  progress k/N
 *  2  progress^2
 *  3  worst |loss| from tile to already-mapped partners        (/scale)
 *  4  mean  |loss| from tile to already-mapped partners        (/scale)
 *  5  global worst |loss| of the partial mapping after placing (/scale)
 *  6  increase of the global worst caused by this placement    (/scale)
 *  7  fraction of this task's partners already mapped
 *  8  tile centrality
 *  9  free 4-neighbour tiles / 4
 * 10  mean hop distance to mapped partners / (R+C-2)
 * 11  fraction of partners still pending * free-neighbour ratio
 */
void ql_extract_features(double *f, unsigned short *mapping, unsigned short *core_mapping_flag,
                         unsigned short *router_mapping_flag, unsigned short *inv_map,
                         unsigned short node, unsigned short tile_id, float **G,
                         double **powerloss, unsigned short mapping_count) {
    (void)mapping;
    for (int i = 0; i < QL_NUM_FEATURES; i++) f[i] = 0.0;

    const int R = Gr.rows, C = Gr.colums;
    const double sc = g_pl_scale;
    const int tr = tile_id / C, tc = tile_id % C;

    double prog = (double)mapping_count / (double)Gr.nodes;
    f[0] = 1.0;
    f[1] = prog;
    f[2] = prog * prog;

    int deg = 0, mapped = 0;
    double worst_abs = 0.0, sum_abs = 0.0, hop_sum = 0.0;
    for (int i = 0; i < Gr.nodes; i++) {
        if (i == node) continue;
        if (fabs(G[node][i]) <= GRAPH_EPS) continue;
        deg++;
        if (core_mapping_flag[i] != 1) continue;
        mapped++;
        unsigned short ti = inv_map[i];
        double l = fabs(link_worst_loss(powerloss, node, (unsigned short)i, tile_id, ti));
        if (l > worst_abs) worst_abs = l;
        sum_abs += l;
        hop_sum += abs(tr - ti / C) + abs(tc - ti % C);
    }

    double cur_worst = 0.0;
    for (int e = 0; e < Gr.edges; e++) {
        unsigned short a = edges[e].source, b = edges[e].destination;
        if (core_mapping_flag[a] == 1 && core_mapping_flag[b] == 1) {
            double l = fabs(link_worst_loss(powerloss, a, b, inv_map[a], inv_map[b]));
            if (l > cur_worst) cur_worst = l;
        }
    }
    double new_worst = std::max(cur_worst, worst_abs);

    f[3] = worst_abs / sc;
    f[4] = mapped ? sum_abs / (mapped * sc) : 0.0;
    f[5] = new_worst / sc;
    f[6] = (new_worst - cur_worst) / sc;
    f[7] = deg ? (double)mapped / deg : 0.0;

    double mr = (R - 1) / 2.0, mc = (C - 1) / 2.0;
    f[8] = 1.0 - (fabs(tr - mr) + fabs(tc - mc)) / (mr + mc + 1.0);

    int free_adj = 0;
    const int dr[4] = {-1, 1, 0, 0}, dc[4] = {0, 0, -1, 1};
    for (int k = 0; k < 4; k++) {
        int r = tr + dr[k], c = tc + dc[k];
        if (r >= 0 && r < R && c >= 0 && c < C && router_mapping_flag[r * C + c] == 0) free_adj++;
    }
    f[9] = free_adj / 4.0;

    f[10] = mapped ? hop_sum / (mapped * (double)std::max(1, R + C - 2)) : 0.0;
    f[11] = deg ? ((double)(deg - mapped) / deg) * f[9] : 0.0;
}

double ql_compute_q(QLearningAgent *agent, double *features) {
    double q = 0.0;
    for (int i = 0; i < QL_NUM_FEATURES; i++) q += agent->weights[i] * features[i];
    return q;
}

void ql_record_step(QLearningAgent *agent, double *features) {
    if (agent->episode_len < QL_MAX_EPISODE_STEPS) {
        memcpy(agent->episode[agent->episode_len].features, features, sizeof(double) * QL_NUM_FEATURES);
        agent->episode_len++;
    }
}

unsigned short ql_select_action(QLearningAgent *agent, unsigned short *mapping, unsigned short *core_mapping_flag,
                                unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node,
                                unsigned short *pos, unsigned short pos_count, float **G, double **powerloss,
                                unsigned short mapping_count, int training) {
    if (pos_count <= 1) return 0;   /* nothing to choose, nothing to learn */

    double features[QL_NUM_FEATURES], chosen_features[QL_NUM_FEATURES];
    unsigned short chosen = 0;

    if (training && ((double)rand() / RAND_MAX) < agent->epsilon) {
        chosen = (unsigned short)(rand() % pos_count);
        ql_extract_features(chosen_features, mapping, core_mapping_flag, router_mapping_flag, inv_map,
                            node, pos[chosen], G, powerloss, mapping_count);
    } else {
        double best_q = -1e300;
        for (unsigned short i = 0; i < pos_count; i++) {
            ql_extract_features(features, mapping, core_mapping_flag, router_mapping_flag, inv_map,
                                node, pos[i], G, powerloss, mapping_count);
            double q = ql_compute_q(agent, features);
            if (q > best_q) {
                best_q = q;
                chosen = i;
                memcpy(chosen_features, features, sizeof(double) * QL_NUM_FEATURES);
            }
        }
    }

    if (training) ql_record_step(agent, chosen_features);
    return chosen;
}

void ql_reset_episode(QLearningAgent *agent) { agent->episode_len = 0; }

void ql_update_episode(QLearningAgent *agent, double final_reward) {
    for (int t = 0; t < agent->episode_len; t++) {
        double error = final_reward - ql_compute_q(agent, agent->episode[t].features);
        for (int i = 0; i < QL_NUM_FEATURES; i++)
            agent->weights[i] += agent->learning_rate * error * agent->episode[t].features[i];
    }
    agent->episodes_trained++;
    agent->epsilon = std::max(0.05, agent->epsilon * 0.995);
}

int ql_save_weights(QLearningAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "w");
    if (!f) return -1;
    fprintf(f, "%d %d\n", QL_NUM_FEATURES, agent->episodes_trained);
    for (int i = 0; i < QL_NUM_FEATURES; i++) fprintf(f, "%.15e\n", agent->weights[i]);
    fprintf(f, "%.15e\n", agent->epsilon);
    fclose(f);
    return 0;
}

int ql_load_weights(QLearningAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return -1;
    int nf, ep;
    if (fscanf(f, "%d %d", &nf, &ep) != 2 || nf != QL_NUM_FEATURES) { fclose(f); return -1; }
    double w[QL_NUM_FEATURES];
    for (int i = 0; i < QL_NUM_FEATURES; i++) {
        if (fscanf(f, "%le", &w[i]) != 1) { fclose(f); return -1; }
    }
    double eps;
    if (fscanf(f, "%le", &eps) == 1) agent->epsilon = eps;
    fclose(f);
    memcpy(agent->weights, w, sizeof(w));
    agent->episodes_trained = ep;
    return 0;
}
