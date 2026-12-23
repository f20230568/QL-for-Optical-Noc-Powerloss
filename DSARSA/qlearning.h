#ifndef QLEARNING_H
#define QLEARNING_H

#include <stdint.h>

/*
 * Q-Learning module for power-loss-aware task-to-tile mapping.
 *
 * Objective: worst-case power loss as close to 0 dB as possible.
 * Q(s,a) = w^T * phi(s,a), trained by Monte Carlo on the terminal reward
 *          reward = -|worst-case power loss| / powerloss_scale   (in [-1, 0])
 * so a larger Q means a placement expected to end closer to 0 dB.
 */

#define QL_NUM_FEATURES 12      /* bias + 11 features, all filled */
#define QL_MAX_EPISODE_STEPS 256

/* Candidate set handed to the agent at each step: every free tile whose
   local worst-link |loss| is within QL_CAND_TOL_DB of the best one,
   capped at QL_MAX_CANDIDATES. */
#define QL_MAX_CANDIDATES 6
#define QL_CAND_TOL_DB 0.5

struct QLExperience {
    double features[QL_NUM_FEATURES];
};

struct QLearningAgent {
    double weights[QL_NUM_FEATURES];
    double learning_rate;
    double epsilon;          /* epsilon-greedy exploration rate */
    double discount;         /* gamma (1.0 for undiscounted episodic) */

    QLExperience episode[QL_MAX_EPISODE_STEPS];
    int episode_len;

    int episodes_trained;
};

#ifdef __cplusplus
extern "C" {
#endif

void ql_init(QLearningAgent *agent, double learning_rate, double epsilon);

/* Normalisation for the power-loss features (max |loss| in the matrix). */
void ql_set_pl_scale(double scale);

void ql_extract_features(double *features,
                         unsigned short *mapping,
                         unsigned short *core_mapping_flag,
                         unsigned short *router_mapping_flag,
                         unsigned short *inv_map,
                         unsigned short node,
                         unsigned short tile_id,
                         float **G,
                         double **powerloss,
                         unsigned short mapping_count);

double ql_compute_q(QLearningAgent *agent, double *features);

/* Returns an index into pos[]. Steps with a single candidate are not
   recorded (nothing to learn). */
unsigned short ql_select_action(QLearningAgent *agent,
                                unsigned short *mapping,
                                unsigned short *core_mapping_flag,
                                unsigned short *router_mapping_flag,
                                unsigned short *inv_map,
                                unsigned short node,
                                unsigned short *pos,
                                unsigned short pos_count,
                                float **G,
                                double **powerloss,
                                unsigned short mapping_count,
                                int training);

void ql_record_step(QLearningAgent *agent, double *features);

/* final_reward: higher is better (caller passes -|worst PL| / scale). */
void ql_update_episode(QLearningAgent *agent, double final_reward);

void ql_reset_episode(QLearningAgent *agent);

int  ql_save_weights(QLearningAgent *agent, const char *filename);
int  ql_load_weights(QLearningAgent *agent, const char *filename);

#ifdef __cplusplus
}
#endif

#endif /* QLEARNING_H */
