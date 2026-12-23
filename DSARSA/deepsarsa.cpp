#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "graph.h"
#include "optical.h"
#include "deepsarsa.h"

static double g_ds_scale = 1.0;

void ds_set_pl_scale(double scale) { g_ds_scale = (scale > 1e-9) ? scale : 1.0; }

/* ------------------------------------------------------------------ */
/* Network layout (flat parameter vector)                              */
/* ------------------------------------------------------------------ */

static const int I = DS_INPUT;
static const int H = DS_HIDDEN;
static const int OFF_W1 = 0;                  /* H x I */
static const int OFF_B1 = OFF_W1 + H * I;     /* H     */
static const int OFF_W2 = OFF_B1 + H;         /* H x H */
static const int OFF_B2 = OFF_W2 + H * H;     /* H     */
static const int OFF_W3 = OFF_B2 + H;         /* H     */
static const int OFF_B3 = OFF_W3 + H;         /* 1     */
static const int N_PARAMS = OFF_B3 + 1;

static double urand(double lo, double hi) {
    return lo + (hi - lo) * ((double)rand() / RAND_MAX);
}

struct Forward {
    double z1[DS_HIDDEN], h1[DS_HIDDEN];
    double z2[DS_HIDDEN], h2[DS_HIDDEN];
    double q;
};

static void forward(const double *p, const double *x, Forward &f) {
    for (int j = 0; j < H; j++) {
        double s = p[OFF_B1 + j];
        const double *w = p + OFF_W1 + j * I;
        for (int i = 0; i < I; i++) s += w[i] * x[i];
        f.z1[j] = s;
        f.h1[j] = s > 0.0 ? s : 0.0;
    }
    for (int k = 0; k < H; k++) {
        double s = p[OFF_B2 + k];
        const double *w = p + OFF_W2 + k * H;
        for (int j = 0; j < H; j++) s += w[j] * f.h1[j];
        f.z2[k] = s;
        f.h2[k] = s > 0.0 ? s : 0.0;
    }
    double q = p[OFF_B3];
    for (int k = 0; k < H; k++) q += p[OFF_W3 + k] * f.h2[k];
    f.q = q;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void ds_init(DeepSarsaAgent *agent, double learning_rate, double epsilon) {
    agent->params.assign(N_PARAMS, 0.0);
    /* He-uniform initialisation for the ReLU layers, small output layer */
    double a1 = sqrt(6.0 / I), a2 = sqrt(6.0 / H);
    for (int i = 0; i < H * I; i++) agent->params[OFF_W1 + i] = urand(-a1, a1);
    for (int i = 0; i < H * H; i++) agent->params[OFF_W2 + i] = urand(-a2, a2);
    for (int i = 0; i < H; i++)     agent->params[OFF_W3 + i] = urand(-0.01, 0.01);
    agent->target = agent->params;
    agent->adam_m.assign(N_PARAMS, 0.0);
    agent->adam_v.assign(N_PARAMS, 0.0);
    agent->adam_t = 0;

    agent->learning_rate = learning_rate;
    agent->epsilon = epsilon;
    agent->epsilon_min = 0.05;
    agent->epsilon_decay = 0.995;
    agent->gamma = 1.0;              /* episodic, undiscounted */

    agent->episode.clear();
    agent->episodes_trained = 0;
}

double ds_q(const DeepSarsaAgent *agent, const double *x, bool use_target) {
    Forward f;
    forward(use_target ? agent->target.data() : agent->params.data(), x, f);
    return f.q;
}

unsigned short ds_select_action(DeepSarsaAgent *agent, unsigned short *mapping, unsigned short *core_mapping_flag,
                                unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node,
                                unsigned short *pos, unsigned short pos_count, float **G, double **powerloss,
                                unsigned short mapping_count, int training) {
    if (pos_count <= 1) return 0;   /* not a decision: nothing to choose or learn */

    /* Features of every candidate first, so each can be compared with the others. */
    std::vector<double> xs((size_t)pos_count * DS_INPUT, 0.0);
    double f[QL_NUM_FEATURES];
    double min_local = 1e300;
    for (unsigned short i = 0; i < pos_count; i++) {
        ql_extract_features(f, mapping, core_mapping_flag, router_mapping_flag, inv_map,
                            node, pos[i], G, powerloss, mapping_count);
        memcpy(&xs[(size_t)i * DS_INPUT], f, sizeof(f));
        min_local = std::min(min_local, f[3]);   /* feature 3: worst |loss| to mapped partners */
    }
#if DS_EXTRA >= 2
    for (unsigned short i = 0; i < pos_count; i++) {
        double *x = &xs[(size_t)i * DS_INPUT];
        x[QL_NUM_FEATURES]     = (double)i / (double)(pos_count - 1);   /* rank: 0 = greedy choice */
        x[QL_NUM_FEATURES + 1] = x[3] - min_local;                      /* normalised loss gap to the best */
    }
#endif
#if DS_EXTRA >= 6
    {
        const int R = Gr.rows, C = Gr.colums, T = R * C;
        /* number of partners of `node` that are not mapped yet: they will need that
           many free routers, ideally close to the router `node` is placed on */
        int m = 0;
        for (int q = 0; q < Gr.nodes; q++)
            if (q != node && core_mapping_flag[q] == 0 && fabs(G[node][q]) > GRAPH_EPS) m++;
        std::vector<double> L;
        L.reserve(T);
        for (unsigned short i = 0; i < pos_count; i++) {
            double *x = &xs[(size_t)i * DS_INPUT];
            const int p = pos[i];
            double worst = 0.0, mean = 0.0;
            if (m > 0) {
                /* |loss| between p and every other free router (worse direction) */
                L.clear();
                for (int t = 0; t < T; t++) {
                    if (t == p || router_mapping_flag[t] != 0) continue;
                    L.push_back(std::max(fabs(powerloss[p][t]), fabs(powerloss[t][p])));
                }
                int k = std::min<int>(m, (int)L.size());
                if (k > 0) {
                    /* the k closest free routers: their worst is a lower bound on the worst
                       loss the pending partners will see if `node` goes on p */
                    std::partial_sort(L.begin(), L.begin() + k, L.end());
                    worst = L[k - 1];
                    for (int j = 0; j < k; j++) mean += L[j];
                    mean /= k;
                }
            }
            x[QL_NUM_FEATURES + 2] = worst / g_ds_scale;
            x[QL_NUM_FEATURES + 3] = mean / g_ds_scale;
            x[QL_NUM_FEATURES + 4] = (R > 1) ? (double)(p / C) / (R - 1) : 0.0;
            x[QL_NUM_FEATURES + 5] = (C > 1) ? (double)(p % C) / (C - 1) : 0.0;
        }
    }
#endif

    unsigned short chosen = 0;
    if (training && ((double)rand() / RAND_MAX) < agent->epsilon) {
        chosen = (unsigned short)(rand() % pos_count);
    } else {
        double best_q = -1e300;
        for (unsigned short i = 0; i < pos_count; i++) {
            double q = ds_q(agent, &xs[(size_t)i * DS_INPUT], false);
            if (q > best_q) { best_q = q; chosen = i; }
        }
    }
    const double *chosen_x = &xs[(size_t)chosen * DS_INPUT];

    if (training) {
        DSTransition t;
        memcpy(t.x, chosen_x, sizeof(t.x));
        t.reward = 0.0;
        agent->episode.push_back(t);
    }
    return chosen;
}

void ds_add_reward(DeepSarsaAgent *agent, double reward) {
    /* Rewards before the first decision do not depend on any choice. */
    if (!agent->episode.empty()) agent->episode.back().reward += reward;
}

void ds_reset_episode(DeepSarsaAgent *agent) { agent->episode.clear(); }

/* One Adam step on the Huber loss between Q(x) and target y. */
static void sgd_step(DeepSarsaAgent *agent, const double *x, double y) {
    double *p = agent->params.data();
    Forward f;
    forward(p, x, f);
    double dq = f.q - y;
    if (dq > 1.0) dq = 1.0;          /* Huber (delta = 1) */
    if (dq < -1.0) dq = -1.0;

    static double g[N_PARAMS];
    memset(g, 0, sizeof(g));
    double dz2[DS_HIDDEN], dh1[DS_HIDDEN] = {0};

    g[OFF_B3] = dq;
    for (int k = 0; k < H; k++) {
        g[OFF_W3 + k] = dq * f.h2[k];
        dz2[k] = (f.z2[k] > 0.0) ? dq * p[OFF_W3 + k] : 0.0;
    }
    for (int k = 0; k < H; k++) {
        g[OFF_B2 + k] = dz2[k];
        double *gw = g + OFF_W2 + k * H;
        const double *w = p + OFF_W2 + k * H;
        for (int j = 0; j < H; j++) {
            gw[j] = dz2[k] * f.h1[j];
            dh1[j] += w[j] * dz2[k];
        }
    }
    for (int j = 0; j < H; j++) {
        double dz1 = (f.z1[j] > 0.0) ? dh1[j] : 0.0;
        g[OFF_B1 + j] = dz1;
        double *gw = g + OFF_W1 + j * I;
        for (int i = 0; i < I; i++) gw[i] = dz1 * x[i];
    }

    const double b1 = 0.9, b2 = 0.999, eps = 1e-8;
    agent->adam_t++;
    double c1 = 1.0 - pow(b1, (double)agent->adam_t);
    double c2 = 1.0 - pow(b2, (double)agent->adam_t);
    for (int i = 0; i < N_PARAMS; i++) {
        agent->adam_m[i] = b1 * agent->adam_m[i] + (1.0 - b1) * g[i];
        agent->adam_v[i] = b2 * agent->adam_v[i] + (1.0 - b2) * g[i] * g[i];
        double mh = agent->adam_m[i] / c1, vh = agent->adam_v[i] / c2;
        p[i] -= agent->learning_rate * mh / (sqrt(vh) + eps);
    }
}

/* n of n-step SARSA: env DS_NSTEP overrides the compile-time default. */
static int nstep(void) {
    const char *e = getenv("DS_NSTEP");
    int v = e ? atoi(e) : DS_NSTEP;
    return v >= 1 ? v : DS_NSTEP;
}

void ds_update_episode(DeepSarsaAgent *agent) {
    std::vector<DSTransition> &ep = agent->episode;
    const size_t n = ep.size();
    const size_t N = (size_t)nstep();
    for (size_t t = 0; t < n; t++) {
        /* n-step SARSA target: rewards of the next N decisions, then the target
           network's value of the action actually taken there. */
        double y = 0.0, disc = 1.0;
        size_t k = 0;
        for (; k < N && t + k < n; k++) {
            y += disc * ep[t + k].reward;
            disc *= agent->gamma;
        }
        if (t + k < n) y += disc * ds_q(agent, ep[t + k].x, true);
        sgd_step(agent, ep[t].x, y);
    }
    agent->episodes_trained++;
    if (agent->episodes_trained % DS_TARGET_SYNC == 0) agent->target = agent->params;
    agent->epsilon = std::max(agent->epsilon_min, agent->epsilon * agent->epsilon_decay);
}

int ds_save(const DeepSarsaAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "w");
    if (!f) return -1;
    fprintf(f, "DEEPSARSA %d %d %d\n", I, H, agent->episodes_trained);
    fprintf(f, "%.15e\n", agent->epsilon);
    for (int i = 0; i < N_PARAMS; i++) fprintf(f, "%.15e\n", agent->params[i]);
    fclose(f);
    return 0;
}

int ds_load(DeepSarsaAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return -1;
    char tag[32];
    int in, hid, ep;
    double eps;
    if (fscanf(f, "%31s %d %d %d", tag, &in, &hid, &ep) != 4 || strcmp(tag, "DEEPSARSA") != 0 ||
        in != I || hid != H || fscanf(f, "%le", &eps) != 1) {
        fclose(f);
        return -1;
    }
    std::vector<double> p(N_PARAMS);
    for (int i = 0; i < N_PARAMS; i++) {
        if (fscanf(f, "%le", &p[i]) != 1) { fclose(f); return -1; }
    }
    fclose(f);
    agent->params = p;
    agent->target = p;
    agent->adam_m.assign(N_PARAMS, 0.0);   /* optimiser state restarts on resume */
    agent->adam_v.assign(N_PARAMS, 0.0);
    agent->adam_t = 0;
    agent->epsilon = eps;
    agent->episodes_trained = ep;
    agent->episode.clear();
    return 0;
}
