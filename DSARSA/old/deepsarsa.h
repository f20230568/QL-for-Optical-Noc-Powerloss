#ifndef DEEPSARSA_H
#define DEEPSARSA_H

/*
 * Deep SARSA agent for power-loss-aware task-to-tile mapping.
 *
 * Q(s,a) is a small multilayer perceptron over the same 12 state-action
 * features phi(s,a) used by the linear Q-learning agent (ql_extract_features):
 *
 *     phi (12) -> 32 ReLU -> 32 ReLU -> 1 (linear)
 *
 * Learning is on-policy SARSA with per-step rewards. Placing a task can only
 * raise the worst-case |power loss| of the partial mapping, so the reward of a
 * placement is
 *
 *     r_t = -(worst_after - worst_before) / powerloss_scale        (<= 0)
 *
 * Summed over an episode these rewards telescope to -|PL_wc| / scale, i.e. the
 * same objective as the linear agent's terminal reward. Placements with a
 * single candidate are not decisions: their reward is added to the previous
 * decision, so R_t is everything collected from decision t until the next one.
 *
 * The target is n-step SARSA (n = 3 decisions by default; env DS_NSTEP
 * overrides, and a large n such as 1000 turns it into a Monte-Carlo return):
 *
 *     y_t = R_t + ... + R_{t+n-1} + gamma^n * Q_target(s_{t+n}, a_{t+n})
 *
 * where a_{t+n} is the action actually taken there (on-policy), and the sum
 * simply stops at the end of the episode.
 *
 * The network also sees two features that compare a candidate with the other
 * candidates of the same decision: its rank (0 = the greedy choice) and its
 * normalised loss gap to the best candidate.
 *
 * Updates use a Huber loss, Adam, and a target network synced every
 * DS_TARGET_SYNC episodes.
 */

#include <vector>
#include "qlearning.h"   /* QL_NUM_FEATURES, ql_extract_features */

/* Network input: the 12 shared features plus 2 that compare a candidate with
   the other candidates of the same decision (rank, loss gap to the best). */
#ifndef DS_EXTRA
#define DS_EXTRA        2
#endif
#define DS_INPUT        (QL_NUM_FEATURES + DS_EXTRA)
#define DS_HIDDEN       32
#define DS_TARGET_SYNC  20
/* n-step SARSA: sum n decisions of reward before bootstrapping (env DS_NSTEP overrides). */
#ifndef DS_NSTEP
#define DS_NSTEP        3
#endif

struct DSTransition {
    double x[DS_INPUT];   /* features of the action taken at this decision */
    double reward;        /* rewards collected until the next decision */
};

struct DeepSarsaAgent {
    std::vector<double> params;     /* online network (flat: W1 b1 W2 b2 W3 b3) */
    std::vector<double> target;     /* target network, same layout */
    std::vector<double> adam_m, adam_v;
    long   adam_t;

    double learning_rate;
    double epsilon, epsilon_min, epsilon_decay;
    double gamma;

    std::vector<DSTransition> episode;
    int episodes_trained;
};

void   ds_init(DeepSarsaAgent *agent, double learning_rate, double epsilon);
double ds_q(const DeepSarsaAgent *agent, const double *x, bool use_target);

/* Same arguments and return value as ql_select_action (index into pos[]).
   While training, records the chosen action whenever pos_count > 1. */
unsigned short ds_select_action(DeepSarsaAgent *agent,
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
void ds_add_reward(DeepSarsaAgent *agent, double reward);

void ds_reset_episode(DeepSarsaAgent *agent);

/* SARSA updates for the finished episode, target sync and epsilon decay. */
void ds_update_episode(DeepSarsaAgent *agent);

int ds_save(const DeepSarsaAgent *agent, const char *filename);
int ds_load(DeepSarsaAgent *agent, const char *filename);

#endif /* DEEPSARSA_H */
