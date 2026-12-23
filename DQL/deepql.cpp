#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <algorithm>
#include "graph.h"
#include "optical.h"
#include "deepql.h"

static double g_dq_scale = 1.0;

void dq_set_pl_scale(double scale) { g_dq_scale = (scale > 1e-9) ? scale : 1.0; }

/* ------------------------------------------------------------------ */
/* Network layout (flat parameter vector)                              */
/* ------------------------------------------------------------------ */

static const int I = DQ_INPUT;
static const int H = DQ_HIDDEN;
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

static int env_int(const char *name, int def, int lo) {
    const char *e = getenv(name);
    int v = e ? atoi(e) : def;
    return v >= lo ? v : def;
}

struct Forward {
    double z1[DQ_HIDDEN], h1[DQ_HIDDEN];
    double z2[DQ_HIDDEN], h2[DQ_HIDDEN];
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

void dq_init(DeepQAgent *agent, double learning_rate, double epsilon) {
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
    agent->replay.clear();
    agent->replay_pos = 0;
    agent->episodes_trained = 0;
}

double dq_q(const DeepQAgent *agent, const double *x, bool use_target) {
    Forward f;
    forward(use_target ? agent->target.data() : agent->params.data(), x, f);
    return f.q;
}

/* Features of every candidate router (pos_count x DQ_INPUT). */
static void candidate_features(std::vector<double> &xs, unsigned short *mapping, unsigned short *core_mapping_flag,
                               unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node,
                               unsigned short *pos, unsigned short pos_count, float **G, double **powerloss,
                               unsigned short mapping_count) {
    xs.assign((size_t)pos_count * DQ_INPUT, 0.0);
    double f[QL_NUM_FEATURES];
    double min_local = 1e300;
    for (unsigned short i = 0; i < pos_count; i++) {
        ql_extract_features(f, mapping, core_mapping_flag, router_mapping_flag, inv_map,
                            node, pos[i], G, powerloss, mapping_count);
        memcpy(&xs[(size_t)i * DQ_INPUT], f, sizeof(f));
        min_local = std::min(min_local, f[3]);   /* feature 3: worst |loss| to mapped partners */
    }

    const int R = Gr.rows, C = Gr.colums, T = R * C;
    /* number of partners of `node` that are not mapped yet: they will need that
       many free routers, ideally close to the router `node` is placed on */
    int m = 0;
    for (int q = 0; q < Gr.nodes; q++)
        if (q != node && core_mapping_flag[q] == 0 && fabs(G[node][q]) > GRAPH_EPS) m++;
    std::vector<double> L;
    L.reserve(T);
    for (unsigned short i = 0; i < pos_count; i++) {
        double *x = &xs[(size_t)i * DQ_INPUT];
        const int p = pos[i];
        x[QL_NUM_FEATURES]     = pos_count > 1 ? (double)i / (double)(pos_count - 1) : 0.0;   /* rank */
        x[QL_NUM_FEATURES + 1] = x[3] - min_local;                                           /* loss gap */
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
        x[QL_NUM_FEATURES + 2] = worst / g_dq_scale;
        x[QL_NUM_FEATURES + 3] = mean / g_dq_scale;
        x[QL_NUM_FEATURES + 4] = (R > 1) ? (double)(p / C) / (R - 1) : 0.0;
        x[QL_NUM_FEATURES + 5] = (C > 1) ? (double)(p % C) / (C - 1) : 0.0;
    }
}

unsigned short dq_select_action(DeepQAgent *agent, unsigned short *mapping, unsigned short *core_mapping_flag,
                                unsigned short *router_mapping_flag, unsigned short *inv_map, unsigned short node,
                                unsigned short *pos, unsigned short pos_count, float **G, double **powerloss,
                                unsigned short mapping_count, int training) {
    if (pos_count <= 1) return 0;   /* not a decision: nothing to choose or learn */

    std::vector<double> xs;
    candidate_features(xs, mapping, core_mapping_flag, router_mapping_flag, inv_map, node,
                       pos, pos_count, G, powerloss, mapping_count);

    unsigned short chosen = 0;
    if (training && ((double)rand() / RAND_MAX) < agent->epsilon) {
        chosen = (unsigned short)(rand() % pos_count);
    } else {
        double best_q = -1e300;
        for (unsigned short i = 0; i < pos_count; i++) {
            double q = dq_q(agent, &xs[(size_t)i * DQ_INPUT], false);
            if (q > best_q) { best_q = q; chosen = i; }
        }
    }

    if (training) {
        DQDecision d;
        d.cands.swap(xs);
        d.n = pos_count;
        d.chosen = chosen;
        d.reward = 0.0;
        agent->episode.push_back(std::move(d));
    }
    return chosen;
}

void dq_add_reward(DeepQAgent *agent, double reward) {
    /* Rewards before the first decision do not depend on any choice. */
    if (!agent->episode.empty()) agent->episode.back().reward += reward;
}

void dq_reset_episode(DeepQAgent *agent) { agent->episode.clear(); }

/* Adds the Huber-loss gradient of (Q(x) - y) to g. */
static void accumulate_gradient(const double *p, const double *x, double y, double *g) {
    Forward f;
    forward(p, x, f);
    double dq = f.q - y;
    if (dq > 1.0) dq = 1.0;          /* Huber (delta = 1) */
    if (dq < -1.0) dq = -1.0;

    double dz2[DQ_HIDDEN], dh1[DQ_HIDDEN] = {0};
    g[OFF_B3] += dq;
    for (int k = 0; k < H; k++) {
        g[OFF_W3 + k] += dq * f.h2[k];
        dz2[k] = (f.z2[k] > 0.0) ? dq * p[OFF_W3 + k] : 0.0;
    }
    for (int k = 0; k < H; k++) {
        g[OFF_B2 + k] += dz2[k];
        double *gw = g + OFF_W2 + k * H;
        const double *w = p + OFF_W2 + k * H;
        for (int j = 0; j < H; j++) {
            gw[j] += dz2[k] * f.h1[j];
            dh1[j] += w[j] * dz2[k];
        }
    }
    for (int j = 0; j < H; j++) {
        double dz1 = (f.z1[j] > 0.0) ? dh1[j] : 0.0;
        g[OFF_B1 + j] += dz1;
        double *gw = g + OFF_W1 + j * I;
        for (int i = 0; i < I; i++) gw[i] += dz1 * x[i];
    }
}

static void adam_step(DeepQAgent *agent, const double *g, double scale) {
    const double b1 = 0.9, b2 = 0.999, eps = 1e-8;
    double *p = agent->params.data();
    agent->adam_t++;
    double c1 = 1.0 - pow(b1, (double)agent->adam_t);
    double c2 = 1.0 - pow(b2, (double)agent->adam_t);
    for (int i = 0; i < N_PARAMS; i++) {
        double gi = g[i] * scale;
        agent->adam_m[i] = b1 * agent->adam_m[i] + (1.0 - b1) * gi;
        agent->adam_v[i] = b2 * agent->adam_v[i] + (1.0 - b2) * gi * gi;
        double mh = agent->adam_m[i] / c1, vh = agent->adam_v[i] / c2;
        p[i] -= agent->learning_rate * mh / (sqrt(vh) + eps);
    }
}

/* Double DQN target of one stored transition. */
static double target_value(const DeepQAgent *agent, const DQTransition &t) {
    double y = t.ret;
    if (t.next_n > 0) {
        int best = 0;
        double best_q = -1e300;
        for (int a = 0; a < t.next_n; a++) {       /* online network picks the action ... */
            double q = dq_q(agent, &t.next[(size_t)a * DQ_INPUT], false);
            if (q > best_q) { best_q = q; best = a; }
        }
        y += t.disc * dq_q(agent, &t.next[(size_t)best * DQ_INPUT], true);   /* ... target network scores it */
    }
    return y;
}

void dq_update_episode(DeepQAgent *agent) {
    std::vector<DQDecision> &ep = agent->episode;
    const size_t n = ep.size();
    const size_t N = (size_t)env_int("DQL_NSTEP", DQ_NSTEP, 1);

    /* 1) n-step transitions of this episode into the replay buffer */
    for (size_t t = 0; t < n; t++) {
        DQTransition tr;
        memcpy(tr.x, &ep[t].cands[(size_t)ep[t].chosen * DQ_INPUT], sizeof(tr.x));
        tr.ret = 0.0;
        double disc = 1.0;
        size_t k = 0;
        for (; k < N && t + k < n; k++) {
            tr.ret += disc * ep[t + k].reward;
            disc *= agent->gamma;
        }
        tr.disc = disc;
        if (t + k < n) { tr.next = ep[t + k].cands; tr.next_n = ep[t + k].n; }
        else tr.next_n = 0;
        if (agent->replay.size() < DQ_REPLAY) agent->replay.push_back(std::move(tr));
        else { agent->replay[agent->replay_pos] = std::move(tr); agent->replay_pos = (agent->replay_pos + 1) % DQ_REPLAY; }
    }

    /* 2) mini-batch updates from the replay buffer */
    const size_t batch = (size_t)env_int("DQL_BATCH", DQ_BATCH, 1);
    const size_t per = (size_t)env_int("DQL_NEW_PER_UPDATE", DQ_NEW_PER_UPDATE, 1);
    if (agent->replay.size() >= batch && n > 0) {
        size_t updates = (n + per - 1) / per;
        static std::vector<double> g;
        g.assign(N_PARAMS, 0.0);
        for (size_t u = 0; u < updates; u++) {
            std::fill(g.begin(), g.end(), 0.0);
            for (size_t b = 0; b < batch; b++) {
                const DQTransition &t = agent->replay[(size_t)rand() % agent->replay.size()];
                accumulate_gradient(agent->params.data(), t.x, target_value(agent, t), g.data());
            }
            adam_step(agent, g.data(), 1.0 / (double)batch);
        }
    }

    agent->episodes_trained++;
    if (agent->episodes_trained % DQ_TARGET_SYNC == 0) agent->target = agent->params;
    agent->epsilon = std::max(agent->epsilon_min, agent->epsilon * agent->epsilon_decay);
}

int dq_save(const DeepQAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "w");
    if (!f) return -1;
    fprintf(f, "DEEPQL %d %d %d\n", I, H, agent->episodes_trained);
    fprintf(f, "%.15e\n", agent->epsilon);
    for (int i = 0; i < N_PARAMS; i++) fprintf(f, "%.15e\n", agent->params[i]);
    fclose(f);
    return 0;
}

int dq_load(DeepQAgent *agent, const char *filename) {
    FILE *f = fopen(filename, "r");
    if (!f) return -1;
    char tag[32];
    int in, hid, ep;
    double eps;
    if (fscanf(f, "%31s %d %d %d", tag, &in, &hid, &ep) != 4 || strcmp(tag, "DEEPQL") != 0 ||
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
    agent->adam_m.assign(N_PARAMS, 0.0);   /* optimiser state and replay buffer restart on resume */
    agent->adam_v.assign(N_PARAMS, 0.0);
    agent->adam_t = 0;
    agent->epsilon = eps;
    agent->episodes_trained = ep;
    agent->episode.clear();
    agent->replay.clear();
    agent->replay_pos = 0;
    return 0;
}
