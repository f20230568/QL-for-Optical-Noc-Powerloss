#ifndef QLEARNING_H
#define QLEARNING_H

#define QL_NUM_FEATURES 6
#define QL_MAX_EPISODE_STEPS 128

struct QLStep {
    double features[QL_NUM_FEATURES];
};

struct QLearningAgent {
    double weights[QL_NUM_FEATURES];
    double learning_rate;
    double epsilon;
    QLStep episode[QL_MAX_EPISODE_STEPS];
    int episode_len;
    int episodes_trained;
};

void ql_init(QLearningAgent *agent, double learning_rate, double epsilon);
void ql_extract_features(double *features, unsigned short *mapping, unsigned short *core_mapping_flag, unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node, unsigned short tile_id, float **G, double **powerloss, unsigned short mapping_count);
double ql_compute_q(QLearningAgent *agent, double *features);
unsigned short ql_select_action(QLearningAgent *agent, unsigned short *mapping, unsigned short *core_mapping_flag, unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node, unsigned short *pos, unsigned short pos_count, float **G, double **powerloss, unsigned short mapping_count, int training);
void ql_reset_episode(QLearningAgent *agent);
void ql_update_episode(QLearningAgent *agent, double final_reward);
int ql_save_weights(QLearningAgent *agent, const char *filename);
int ql_load_weights(QLearningAgent *agent, const char *filename);

#endif