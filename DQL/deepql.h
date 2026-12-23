#ifndef DEEPQL_H
#define DEEPQL_H

/*
 * Deep Q-learning (Double DQN) agent for power-loss-aware task-to-tile mapping.
 *
 * Q(s,a) is a multilayer perceptron over the 12 state-action features phi(s,a)
 * of ql_extract_features plus 6 features computed here:
 *
 *     input (18) -> DQ_HIDDEN ReLU -> DQ_HIDDEN ReLU -> 1 (linear)
 *
 *   12  rank of candidate p among this decision's candidates (0 = the greedy choice)
 *   13  loss gap between p and the best candidate (normalised)
 *   14  look-ahead, worst: task c has m partners not mapped yet, and they will need
 *       m free routers; the m-th smallest |loss| between p and the free routers
 *   15  look-ahead, mean |loss| of those m closest free routers
 *   16  row of p in the mesh, 17  column of p in the mesh
 *
 * Reward: placing a task can only raise the worst-case |power loss| of the
 * partial mapping, so the reward of a placement is
 *
 *     r_t = -(worst_after - worst_before) / powerloss_scale        (<= 0)
 *
 * which sums over an episode to -|PL_wc| / scale. Placements with a single
 * candidate are not decisions; their reward is added to the previous decision.
 *
 * Learning is off-policy Q-learning:
 *   - target (n-step, Double DQN):
 *         y_t = R_t + ... + R_{t+n-1} + gamma^n * Q_target(s_{t+n}, argmax_a Q_online(s_{t+n}, a))
 *     the best next action under the current network, not the one actually taken;
 *     the sum stops at the end of the episode (no bootstrap after the last decision)
 *   - experience replay: transitions of past episodes are kept in a buffer of
 *     DQ_REPLAY entries and the network is trained on random mini-batches of
 *     DQ_BATCH (env DQL_BATCH); after each episode it makes one update per
 *     DQ_NEW_PER_UPDATE new transitions (env DQL_NEW_PER_UPDATE)
 *   - Huber loss, Adam, target network synced every DQ_TARGET_SYNC episodes,
 *     epsilon-greedy exploration (0.3 decaying by 0.995 per episode to 0.05)
 * The training loop (predictiveOptical.cpp) also evaluates the greedy policy
 * from every start router every 250 episodes (env DQL_EVAL_EVERY) and keeps the
 * best weights seen.
 */

#include <vector>
#include "qlearning.h"   /* QL_NUM_FEATURES, ql_extract_features */

#define DQ_EXTRA          6
#define DQ_INPUT          (QL_NUM_FEATURES + DQ_EXTRA)
#ifndef DQ_HIDDEN
#define DQ_HIDDEN         32
#endif
#define DQ_TARGET_SYNC    20
#ifndef DQ_NSTEP
#define DQ_NSTEP          3       /* env DQL_NSTEP overrides */
#endif
#define DQ_REPLAY         20000
#define DQ_BATCH          16
#define DQ_NEW_PER_UPDATE 8

struct DQDecision {
    std::vector<double> cands;   /* features of every candidate, n x DQ_INPUT */
    int n;
    int chosen;
    double reward;               /* rewards collected until the next decision */
};

struct DQTransition {
    double x[DQ_INPUT];          /* features of the action taken */
    double ret;                  /* n-step reward sum */
    double disc;                 /* gamma^k for the bootstrap term */
    std::vector<double> next;    /* candidates of the state k decisions later (empty = terminal) */
    int next_n;
};

struct DeepQAgent {
    std::vector<double> params;     /* online network (flat: W1 b1 W2 b2 W3 b3) */
    std::vector<double> target;     /* target network, same layout */
    std::vector<double> adam_m, adam_v;
    long   adam_t;

    double learning_rate;
    double epsilon, epsilon_min, epsilon_decay;
    double gamma;

    std::vector<DQDecision> episode;
    std::vector<DQTransition> replay;
    size_t replay_pos;              /* next slot to overwrite once the buffer is full */
    int episodes_trained;
};

void   dq_init(DeepQAgent *agent, double learning_rate, double epsilon);
double dq_q(const DeepQAgent *agent, const double *x, bool use_target);

/* Normalisation for the look-ahead features (max |power loss| in the matrix). */
void   dq_set_pl_scale(double scale);

/* Returns an index into pos[]. While training, records the decision whenever
   pos_count > 1 (with the features of every candidate, for the max target). */
unsigned short dq_select_action(DeepQAgent *agent,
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

/* Reward of one placement; added to the latest recorded decision. */
void dq_add_reward(DeepQAgent *agent, double reward);

void dq_reset_episode(DeepQAgent *agent);

/* Stores the finished episode in the replay buffer, trains on mini-batches,
   syncs the target network and decays epsilon. */
void dq_update_episode(DeepQAgent *agent);

int dq_save(const DeepQAgent *agent, const char *filename);
int dq_load(DeepQAgent *agent, const char *filename);

#endif /* DEEPQL_H */
