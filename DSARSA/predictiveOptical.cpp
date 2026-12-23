#include <iostream>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cfloat>
#include <ctime>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>
#include <sys/stat.h>
#include <sys/types.h>
#include "graph.h"
#include "predictive.h"
#include "optical.h"
#include "qlearning.h"
#include "deepsarsa.h"

using namespace std;

struct virtual_address address;

/* Normalisation for per-step rewards (max |power loss| in the matrix). */
static double g_pl_scale = 1.0;

/* Candidate set used when Deep SARSA chooses (env DS_CAND_K / DS_CAND_TOL);
   linear Q-learning and greedy always use QL_MAX_CANDIDATES / QL_CAND_TOL_DB. */
static int    g_ds_cand_k = QL_MAX_CANDIDATES;
static double g_ds_cand_tol = QL_CAND_TOL_DB;

void intialize_mapping_var(unsigned short* map) {
    for (int i = 0; i < Gr.rows * Gr.colums; i++) map[i] = (unsigned short)-1;
}

void intialize_virtual_add(void) {
    int N = Gr.rows * Gr.colums;
    address.row = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    address.colum = (unsigned short int *)malloc(sizeof(unsigned short int) * N);
    for (int r = 0; r < Gr.rows; r++) {
        for (int c = 0; c < Gr.colums; c++) {
            int id = r * Gr.colums + c;
            address.row[id] = r;
            address.colum[id] = c;
        }
    }
}

/* Reads App/Graph<data>.txt: first token = node count, then an n x n matrix. */
void read_graph(float** G, char* data) {
    char file_name[256];
    snprintf(file_name, sizeof(file_name), "App/Graph%s.txt", data);
    ifstream fp(file_name);
    if (!fp.is_open()) {
        fprintf(stderr, "Error: application graph file %s not found!\n", file_name);
        return;
    }
    int nodes_count = 0;
    if (!(fp >> nodes_count) || nodes_count <= 0) {
        fprintf(stderr, "Error: %s does not start with a valid node count.\n", file_name);
        return;
    }
    if (nodes_count != Gr.nodes)
        fprintf(stderr, "Note: %s has %d tasks on a %d-core mesh; the remaining cores are idle.\n",
                file_name, nodes_count, Gr.nodes);

    long total = (long)nodes_count * nodes_count, idx = 0;
    string tok;
    while (idx < total && fp >> tok) {
        int r = (int)(idx / nodes_count), c = (int)(idx % nodes_count);
        idx++;
        if (r >= Gr.nodes || c >= Gr.nodes) continue;   /* never write out of bounds */
        if (tok == "INF" || tok == "inf" || tok == "Inf") G[r][c] = 0.0f;
        else G[r][c] = (float)atof(tok.c_str());
    }
    if (idx < total)
        fprintf(stderr, "Warning: %s has only %ld of %ld matrix entries.\n", file_name, idx, total);
}

/*
 * Candidate generator. Score of a free tile = worst |loss| (both used
 * directions) to the already-mapped partners of `node`; lower is better.
 * Returns up to max_k tiles within tol dB of the best, sorted best first
 * (pos[0] is the pure greedy choice).
 */
static unsigned short find_min_powerloss_pos(unsigned short node, unsigned short *pos, unsigned short *core_flag,
                                             unsigned short *router_flag, unsigned short *inv_map,
                                             double **powerloss, float **G, int max_k, double tol) {
    const int T = Gr.rows * Gr.colums;
    struct Cand { double worst, tie; int tile; };
    vector<Cand> cand;
    cand.reserve(T);

    bool has_nb = false;
    for (int nb = 0; nb < Gr.nodes; nb++)
        if (nb != node && core_flag[nb] == 1 && fabs(G[node][nb]) > GRAPH_EPS) { has_nb = true; break; }

    for (int t = 0; t < T; t++) {
        if (router_flag[t] != 0) continue;
        Cand x;
        x.tile = t; x.worst = 0.0; x.tie = 0.0;
        if (has_nb) {
            for (int nb = 0; nb < Gr.nodes; nb++) {
                if (nb == node || core_flag[nb] != 1 || fabs(G[node][nb]) <= GRAPH_EPS) continue;
                double l = fabs(link_worst_loss(powerloss, node, (unsigned short)nb, (unsigned short)t, inv_map[nb]));
                if (l > x.worst) x.worst = l;
                x.tie += l;
            }
        } else {
            /* No partner placed yet: prefer tiles with cheap paths to the remaining free tiles. */
            int cnt = 0;
            for (int u = 0; u < T; u++) {
                if (u == t || router_flag[u] != 0) continue;
                x.tie += 0.5 * (fabs(powerloss[t][u]) + fabs(powerloss[u][t]));
                cnt++;
            }
            if (cnt) x.tie /= cnt;
        }
        cand.push_back(x);
    }
    if (cand.empty()) return 0;

    sort(cand.begin(), cand.end(), [](const Cand &a, const Cand &b) {
        if (a.worst != b.worst) return a.worst < b.worst;
        if (a.tie != b.tie) return a.tie < b.tie;
        return a.tile < b.tile;
    });

    double best = cand[0].worst;
    unsigned short count = 0;
    for (size_t i = 0; i < cand.size() && count < max_k; i++) {
        if (cand[i].worst > best + tol) break;
        pos[count++] = (unsigned short)cand[i].tile;
    }
    return count;
}

/* Next task = unmapped task with the most communication to mapped tasks. */
unsigned short find_next_node(unsigned short* core_flag, float** G) {
    unsigned short next = (unsigned short)-1;
    float max_c = -1.0f;
    for (int i = 0; i < Gr.nodes; i++) {
        if (core_flag[i] == 0) {
            float c = 0;
            for (int j = 0; j < Gr.nodes; j++) if (core_flag[j] == 1) c += G[i][j];
            if (c > max_c) { max_c = c; next = i; }
        }
    }
    return next;
}

/* Worst |loss| between `node` (on `tile`) and its already-mapped partners. */
static double placement_worst(unsigned short node, unsigned short tile, unsigned short *core_flag,
                              unsigned short *inv_map, double **powerloss, float **G) {
    double w = 0.0;
    for (int nb = 0; nb < Gr.nodes; nb++) {
        if (nb == node || core_flag[nb] != 1 || fabs(G[node][nb]) <= GRAPH_EPS) continue;
        double l = fabs(link_worst_loss(powerloss, node, (unsigned short)nb, tile, inv_map[nb]));
        if (l > w) w = l;
    }
    return w;
}

/*
 * Builds one mapping from `start_tile`.
 *   ql != NULL : linear Q-learning agent picks among the candidates
 *   ds != NULL : Deep SARSA agent picks among the candidates (and, while
 *                training, receives the per-step reward of every placement)
 *   both NULL  : pure greedy (always the best-scored candidate)
 */
unsigned short* map_graph_ql(QLearningAgent *ql, DeepSarsaAgent *ds, int training, float** G,
                             unsigned short start_tile, double** powerloss) {
    const int T = Gr.rows * Gr.colums;
    unsigned short *mapping = new unsigned short[T];
    unsigned short *core_flag = new unsigned short[Gr.nodes];
    unsigned short *router_flag = new unsigned short[T];
    unsigned short *inv_map = new unsigned short[Gr.nodes];
    vector<unsigned short> pos(T);

    intialize_mapping_var(mapping);
    for (int i = 0; i < Gr.nodes; i++) { core_flag[i] = 0; inv_map[i] = (unsigned short)-1; }
    for (int i = 0; i < T; i++) router_flag[i] = 0;

    unsigned short node = 0;
    float max_comm = -1.0f;
    for (int i = 0; i < Gr.nodes; i++) {
        float sum = 0;
        for (int j = 0; j < Gr.nodes; j++) if (j != i) sum += G[i][j];
        if (sum > max_comm) { max_comm = sum; node = i; }
    }
    start_tile = (unsigned short)(start_tile % T);
    mapping[start_tile] = node; core_flag[node] = 1; router_flag[start_tile] = 1; inv_map[node] = start_tile;

    double cur_worst = 0.0;   /* worst |loss| of the partial mapping so far */

    for (int step = 1; step < Gr.nodes; step++) {
        unsigned short next_node = find_next_node(core_flag, G);
        if (next_node == (unsigned short)-1) break;
        unsigned short p_count = ds
            ? find_min_powerloss_pos(next_node, pos.data(), core_flag, router_flag, inv_map, powerloss, G,
                                     g_ds_cand_k, g_ds_cand_tol)
            : find_min_powerloss_pos(next_node, pos.data(), core_flag, router_flag, inv_map, powerloss, G,
                                     QL_MAX_CANDIDATES, QL_CAND_TOL_DB);
        if (p_count == 0) {
            fprintf(stderr, "Error: no free tile left for task %d\n", next_node);
            break;
        }
        unsigned short b_idx = 0;
        if (ds)
            b_idx = ds_select_action(ds, mapping, core_flag, router_flag, inv_map, next_node,
                                     pos.data(), p_count, G, powerloss, (unsigned short)step, training);
        else if (ql)
            b_idx = ql_select_action(ql, mapping, core_flag, router_flag, inv_map, next_node,
                                     pos.data(), p_count, G, powerloss, (unsigned short)step, training);
        unsigned short chosen_tile = pos[b_idx];

        if (ds && training) {
            double w = placement_worst(next_node, chosen_tile, core_flag, inv_map, powerloss, G);
            double new_worst = max(cur_worst, w);
            ds_add_reward(ds, -(new_worst - cur_worst) / g_pl_scale);
            cur_worst = new_worst;
        }

        mapping[chosen_tile] = next_node;
        core_flag[next_node] = 1;
        router_flag[chosen_tile] = 1;
        inv_map[next_node] = chosen_tile;
    }
    delete[] core_flag; delete[] router_flag; delete[] inv_map;
    return mapping;
}

/* Lexicographic key: worst |loss|, then how many links sit at that worst
   level, then total |loss|. The middle term lets the search walk across
   plateaus where several links share the worst value. */
static bool key_better(double w, int c, double s, double bw, int bc, double bs) {
    if (w < bw - 1e-9) return true;
    if (w > bw + 1e-9) return false;
    if (c != bc) return c < bc;
    return s < bs - 1e-9;
}

/* Local search: swap a tile on a worst-level link with any other tile; the
   first swap that improves the key is applied, then the scan restarts.
   Stops when no swap improves or after max_iter applied swaps. */
static void refine_mapping(unsigned short *mapping, double **pl, int max_iter) {
    const int T = Gr.rows * Gr.colums;
    vector<unsigned char> worst_tiles(T);
    int cur_cnt;
    double cur_sum;
    double cur = evaluatePowerLossKey(mapping, pl, &cur_cnt, &cur_sum, worst_tiles.data());

    for (int it = 0; it < max_iter && cur_cnt > 0; it++) {
        bool moved = false;
        for (int x = 0; x < T && !moved; x++) {
            if (!worst_tiles[x]) continue;
            for (int y = 0; y < T; y++) {
                if (y == x) continue;
                swap(mapping[x], mapping[y]);
                int c;
                double s;
                double w = evaluatePowerLossKey(mapping, pl, &c, &s, NULL);
                if (key_better(w, c, s, cur, cur_cnt, cur_sum)) { moved = true; break; }
                swap(mapping[x], mapping[y]);
            }
        }
        if (!moved) break;
        cur = evaluatePowerLossKey(mapping, pl, &cur_cnt, &cur_sum, worst_tiles.data());
    }
}

/* Iterated local search on one mapping. Each kick swaps a tile on a worst
   link with a random tile plus one more random swap, then re-runs the local
   search. Equal-or-better results are accepted (walks plateaus); the best
   ever seen is returned. Stops at the time budget or at the lower bound. */
static bool iterated_refine(unsigned short *mapping, double **pl, int kicks, int refine_iters,
                            double time_budget_s, double lower_bound) {
    const int T = Gr.rows * Gr.colums;
    const clock_t t0 = clock();
    vector<unsigned short> cur(mapping, mapping + T), best(cur), trial(T);
    vector<unsigned char> worst_tiles(T);
    int cc, bc;
    double cs, bs;
    double cw = evaluatePowerLossKey(cur.data(), pl, &cc, &cs, worst_tiles.data());
    double bw = cw;
    bc = cc; bs = cs;
    bool improved = false;

    for (int k = 0; k < kicks; k++) {
        if (bw <= lower_bound + 1e-9) break;      /* cannot do better */
        if (time_budget_s > 0 && (double)(clock() - t0) / CLOCKS_PER_SEC > time_budget_s) {
            printf("Perturbation search stopped by time budget after %d kicks.\n", k);
            break;
        }
        trial = cur;
        vector<int> wt;
        for (int t = 0; t < T; t++) if (worst_tiles[t]) wt.push_back(t);
        int x = wt.empty() ? rand() % T : wt[rand() % wt.size()];
        int y = rand() % T;
        if (y != x) swap(trial[x], trial[y]);
        int a = rand() % T, b = rand() % T;
        if (a != b) swap(trial[a], trial[b]);
        refine_mapping(trial.data(), pl, refine_iters);

        int tc;
        double ts;
        double tw = evaluatePowerLossKey(trial.data(), pl, &tc, &ts, NULL);
        if (!key_better(cw, cc, cs, tw, tc, ts)) {          /* trial >= current */
            cur = trial;
            cw = evaluatePowerLossKey(cur.data(), pl, &cc, &cs, worst_tiles.data());
            if (key_better(cw, cc, cs, bw, bc, bs)) {
                best = cur; bw = cw; bc = cc; bs = cs; improved = true;
            }
        }
    }
    copy(best.begin(), best.end(), mapping);
    return improved;
}

/* Better = worst-case loss closer to 0 dB; ties -> higher SNR, then lower total loss. */
static bool is_better(double pl, double sum, double snr, bool have, double bpl, double bsum, double bsnr) {
    if (!have) return true;
    double a = fabs(pl), b = fabs(bpl);
    if (a < b - 1e-9) return true;
    if (a > b + 1e-9) return false;
    if (snr > bsnr + 1e-9) return true;
    if (snr < bsnr - 1e-9) return false;
    return sum < bsum - 1e-9;
}

void display_mapping(unsigned short* mapping) {
    cout << "\nMapping: " << endl;
    for (int r = 0; r < Gr.rows; r++) {
        for (int c = 0; c < Gr.colums; c++) {
            unsigned short task = mapping[r * Gr.colums + c];
            if (task == (unsigned short)-1) printf("[ -- ] ");
            else printf("[%4d] ", task);
        }
        cout << endl;
    }
}

static void save_result(const char *file, const char *mode, unsigned short *mapping, double pl, double snr, const char *source) {
    FILE *f = fopen(file, "w");
    if (!f) { fprintf(stderr, "Warning: cannot write %s\n", file); return; }
    fprintf(f, "DataDir %s\nMode %s\nSelectedFrom %s\nWorstPowerLoss_dB %.6f\nSNR_dB %.6f\n",
            optical_data_dir(), mode, source, pl, snr);
    fprintf(f, "Mapping (row-major, task per tile, -1 = empty)\n");
    for (int r = 0; r < Gr.rows; r++) {
        for (int c = 0; c < Gr.colums; c++) {
            unsigned short t = mapping[r * Gr.colums + c];
            fprintf(f, "%d%s", t == (unsigned short)-1 ? -1 : (int)t, c + 1 < Gr.colums ? "\t" : "\n");
        }
    }
    fclose(f);
    printf("Result saved to %s\n", file);
}

template <typename T>
static T**** alloc4(int N) {
    size_t n = (size_t)N;
    T *data = (T*)calloc(n * n * n * n, sizeof(T));
    T **l3 = (T**)malloc(n * n * n * sizeof(T*));
    T ***l2 = (T***)malloc(n * n * sizeof(T**));
    T ****l1 = (T****)malloc(n * sizeof(T***));
    if (!data || !l3 || !l2 || !l1) { free(data); free(l3); free(l2); free(l1); return NULL; }
    for (size_t i = 0; i < n * n * n; i++) l3[i] = data + i * n;
    for (size_t i = 0; i < n * n; i++) l2[i] = l3 + i * n;
    for (size_t i = 0; i < n; i++) l1[i] = l2 + i * n;
    return l1;
}

template <typename T>
static void free4(T ****a) {
    if (!a) return;
    free(a[0][0][0]); free(a[0][0]); free(a[0]); free(a);
}

static void usage(const char *prog) {
    fprintf(stderr,
            "Usage:\n"
            "  %s <graph> 3 [episodes]                 train linear Q-learning\n"
            "  %s <graph> 4 [refine_iters] [kicks]     inference with linear Q-learning\n"
            "  %s <graph> 5 [episodes]                 train Deep SARSA\n"
            "  %s <graph> 6 [refine_iters] [kicks]     inference with Deep SARSA\n"
            "  inference: refine_iters / kicks 0 = off (defaults 4*tiles, 64*tiles)\n"
            "Data folder: env OPTICAL_DATA_DIR (default %s)\n"
            "Seed: env QL_SEED (default 12345)\n"
            "Perturbation-search time budget: env QL_SEARCH_SECONDS (default 10, 0 = no limit)\n"
            "Best-snapshot selection while training: env QL_EVAL_EVERY / DS_EVAL_EVERY (default 250, 0 = keep last weights)\n"
            "Deep SARSA: env DS_NSTEP (default 3),\n"
            "            DS_CAND_K / DS_CAND_TOL (candidate set, default %d / %.1f dB)\n",
            prog, prog, prog, prog, OPTICAL_DATA_DIR_DEFAULT, QL_MAX_CANDIDATES, QL_CAND_TOL_DB);
}

int main(int argc, char* argv[]) {
    if (argc < 2) { usage(argv[0]); return 1; }
    int choice = (argc > 2) ? atoi(argv[2]) : 4;
    if (choice < 3 || choice > 6) { usage(argv[0]); return 1; }
    const bool use_ds = (choice == 5 || choice == 6);
    const bool train = (choice == 3 || choice == 5);
    const char *agent_name = use_ds ? "Deep SARSA" : "Q-learning";

    const char *seed_env = getenv("QL_SEED");
    srand(seed_env ? (unsigned)atoi(seed_env) : 12345u);

    float** G = intialize_graph(argv[1], argv[1]);
    if (!G) return 1;
    intialize_virtual_add();
    const int T = Gr.rows * Gr.colums;
    const int graph_no = atoi(argv[1]);

    printf("Graph %s: %d task slots, %dx%d mesh, %d edges | agent: %s\n",
           argv[1], Gr.nodes, Gr.rows, Gr.colums, Gr.edges, agent_name);
    printf("Optical data dir: %s\n", optical_data_dir());

    double** powerloss = (double**)malloc(T * sizeof(double*));
    for (int i = 0; i < T; i++) powerloss[i] = (double*)calloc(T, sizeof(double));
    if (read_powerloss(powerloss, graph_no) != 0) return 1;
    double pl_scale = powerloss_scale(powerloss);
    ql_set_pl_scale(pl_scale);
    ds_set_pl_scale(pl_scale);
    g_pl_scale = pl_scale;
    if (getenv("DS_CAND_K"))   g_ds_cand_k = max(1, atoi(getenv("DS_CAND_K")));
    if (getenv("DS_CAND_TOL")) g_ds_cand_tol = max(0.0, atof(getenv("DS_CAND_TOL")));

    bool ****validcomm = alloc4<bool>(T);
    double ****crosstalk = alloc4<double>(T);
    if (!validcomm || !crosstalk) {
        fprintf(stderr, "Error: cannot allocate %d^4 crosstalk/validcomm tables.\n", T);
        return 1;
    }
    bool snr_ok = true;
    if (read_validcomm(validcomm, graph_no) != 0) snr_ok = false;
    if (read_crosstalk(crosstalk, graph_no) != 0) snr_ok = false;
    if (!snr_ok) fprintf(stderr, "Warning: crosstalk data incomplete - reported SNR values are not reliable.\n");

    mkdir("results", 0755);
    char tag[128];
    optical_data_tag(tag, sizeof(tag));
    char wf[512];
    snprintf(wf, sizeof(wf), use_ds ? "results/dsarsa_ploss_%s_Graph%s.txt" : "results/qweights_ploss_%s_Graph%s.txt",
             tag, argv[1]);

    QLearningAgent ql;
    DeepSarsaAgent ds;
    QLearningAgent *qlp = use_ds ? NULL : &ql;
    DeepSarsaAgent *dsp = use_ds ? &ds : NULL;

    vector<unsigned short> best_map(T, (unsigned short)-1);
    bool have_best = false;
    double best_pl = 0.0, best_sum = DBL_MAX, best_snr = -DBL_MAX;
    const char *best_src = "none";
    string src_buf;

    if (train) {
        int episodes = (argc > 3) ? atoi(argv[3]) : T * 10;
        if (episodes <= 0) episodes = T * 10;
        bool resumed;
        if (use_ds) {
            resumed = (ds_load(&ds, wf) == 0);
            if (!resumed) ds_init(&ds, 0.001, 0.3);
        } else {
            resumed = (ql_load_weights(&ql, wf) == 0);
            if (!resumed) ql_init(&ql, 0.001, 0.3);
        }
        if (resumed)
            printf("Resuming from %s (%d episodes so far, epsilon %.3f)\n", wf,
                   use_ds ? ds.episodes_trained : ql.episodes_trained, use_ds ? ds.epsilon : ql.epsilon);

        /* Best-snapshot selection (both agents): every eval_every episodes, map from
           every start router with the greedy policy (exactly what inference does)
           and keep the best weights seen, not just the last ones.
           env DS_EVAL_EVERY (Deep SARSA) / QL_EVAL_EVERY (Q-learning), 0 = off. */
        int eval_every;
        {
            const char *e = getenv(use_ds ? "DS_EVAL_EVERY" : "QL_EVAL_EVERY");
            eval_every = e ? atoi(e) : 250;
        }
        auto get_weights = [&]() {
            return use_ds ? ds.params : vector<double>(ql.weights, ql.weights + QL_NUM_FEATURES);
        };
        auto set_weights = [&](const vector<double> &w) {
            if (use_ds) { ds.params = w; ds.target = w; }
            else copy(w.begin(), w.end(), ql.weights);
        };
        vector<double> ckpt;
        double ckpt_best = DBL_MAX, ckpt_mean = DBL_MAX;
        int ckpt_ep = -1;
        auto evaluate_policy = [&](double &best_abs, double &mean_abs) {
            best_abs = DBL_MAX; mean_abs = 0.0;
            for (int s = 0; s < T; s++) {
                unsigned short* m = map_graph_ql(qlp, dsp, 0, G, (unsigned short)s, powerloss);
                double v = fabs(evaluatePowerLoss(m, powerloss));
                best_abs = min(best_abs, v);
                mean_abs += v;
                delete[] m;
            }
            mean_abs /= T;
        };

        cout << "Training " << agent_name << " for " << episodes << " episodes..." << endl;
        for (int ep = 0; ep < episodes; ep++) {
            if (use_ds) ds_reset_episode(&ds); else ql_reset_episode(&ql);
            unsigned short start = (unsigned short)((ep < T) ? ep : rand() % T);
            unsigned short* m = map_graph_ql(qlp, dsp, 1, G, start, powerloss);
            double sum;
            double pl = evaluatePowerLossEx(m, powerloss, &sum, NULL, NULL);
            if (use_ds) ds_update_episode(&ds);
            else ql_update_episode(&ql, -fabs(pl) / pl_scale);
            if (is_better(pl, sum, 0.0, have_best, best_pl, best_sum, 0.0)) {
                have_best = true; best_pl = pl; best_sum = sum; best_src = "training";
                copy(m, m + T, best_map.begin());
            }
            delete[] m;
            if (ep % 100 == 0 || ep == episodes - 1)
                printf("Episode %5d | PL %.4f dB | best %.4f dB | eps %.3f\n", ep, pl, best_pl,
                       use_ds ? ds.epsilon : ql.epsilon);
            if (eval_every > 0 && ((ep + 1) % eval_every == 0 || ep == episodes - 1)) {
                double eb, em;
                evaluate_policy(eb, em);
                bool better = eb < ckpt_best - 1e-9 || (fabs(eb - ckpt_best) <= 1e-9 && em < ckpt_mean - 1e-9);
                printf("Eval after %5d episodes | greedy policy best %.4f dB, mean %.4f dB%s\n",
                       ep + 1, -eb, -em, better ? "  <- kept" : "");
                if (better) { ckpt = get_weights(); ckpt_best = eb; ckpt_mean = em; ckpt_ep = ep + 1; }
            }
        }
        if (!ckpt.empty()) {
            set_weights(ckpt);
            printf("Keeping the weights from episode %d (greedy policy best %.4f dB, mean %.4f dB)\n",
                   ckpt_ep, -ckpt_best, -ckpt_mean);
        }
        int rc = use_ds ? ds_save(&ds, wf) : ql_save_weights(&ql, wf);
        if (rc != 0) fprintf(stderr, "Error: cannot save weights to %s\n", wf);
        else printf("Weights saved to %s\n", wf);
    } else {
        int rc;
        if (use_ds) { ds_init(&ds, 0.001, 0.0); rc = ds_load(&ds, wf); ds.epsilon = 0.0; }
        else        { rc = ql_load_weights(&ql, wf); ql.epsilon = 0.0; }
        if (rc != 0) {
            fprintf(stderr, "Error: weights %s not found or incompatible - train first (choice %d) with the same OPTICAL_DATA_DIR.\n",
                    wf, use_ds ? 5 : 3);
            return 1;
        }
        int refine_iters = (argc > 3) ? atoi(argv[3]) : 4 * T;

        /* 1) Construct one mapping per start tile with the learned policy and with greedy. */
        struct Cand { vector<unsigned short> m; double pl, sum; int cnt; int variant; };
        vector<Cand> cands;
        double policy_best = DBL_MAX;   /* agent's own construction, before any refinement */
        for (int s = 0; s < T; s++) {
            double res_pl[2];
            for (int v = 0; v < 2; v++) {   /* v = 0: learned policy, v = 1: greedy baseline */
                unsigned short* m = map_graph_ql(v == 0 ? qlp : NULL, v == 0 ? dsp : NULL, 0, G, (unsigned short)s, powerloss);
                Cand c;
                c.m.assign(m, m + T);
                c.variant = v;
                c.pl = evaluatePowerLossEx(m, powerloss, &c.sum, NULL, NULL);
                evaluatePowerLossKey(m, powerloss, &c.cnt, NULL, NULL);
                res_pl[v] = c.pl;
                if (v == 0) policy_best = min(policy_best, fabs(c.pl));
                cands.push_back(c);
                delete[] m;
            }
            printf("Start %3d | %s PL %9.4f | Greedy PL %9.4f\n", s, use_ds ? "DSARSA" : "QL", res_pl[0], res_pl[1]);
        }
        printf("Best %s construction (before any refinement): %.4f dB\n", agent_name, -policy_best);

        /* 2) Local refinement of the most promising constructions only. */
        sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) {
            return key_better(fabs(a.pl), a.cnt, a.sum, fabs(b.pl), b.cnt, b.sum);
        });
        const int TOP_K = 8;
        for (size_t i = 0; i < cands.size() && (int)i < TOP_K; i++) {
            Cand &c = cands[i];
            if (refine_iters > 0) {
                refine_mapping(c.m.data(), powerloss, refine_iters);
                c.pl = evaluatePowerLossEx(c.m.data(), powerloss, &c.sum, NULL, NULL);
            }
            double snr;
            evaluateSNR(c.m.data(), powerloss, validcomm, crosstalk, &snr);
            if (is_better(c.pl, c.sum, snr, have_best, best_pl, best_sum, best_snr)) {
                have_best = true;
                best_pl = c.pl; best_sum = c.sum; best_snr = snr;
                best_src = (c.variant == 0) ? agent_name : "greedy";
                best_map = c.m;
            }
        }

        /* 3) Perturbation search from the best mapping, time-bounded. */
        int kicks = (argc > 4) ? atoi(argv[4]) : 64 * T;
        const char *budget_env = getenv("QL_SEARCH_SECONDS");
        double budget = budget_env ? atof(budget_env) : 10.0;
        if (kicks > 0 && refine_iters > 0) {
            /* Lower bound: every link costs at least the cheapest worst-direction
               loss between two distinct tiles. Reaching it means optimal. */
            double lb = DBL_MAX;
            for (int i = 0; i < T; i++)
                for (int j = 0; j < T; j++)
                    if (i != j) lb = min(lb, max(fabs(powerloss[i][j]), fabs(powerloss[j][i])));
            printf("Best before perturbation search: %.4f dB (from %s)\n", best_pl, best_src);
            vector<unsigned short> trial(best_map);
            iterated_refine(trial.data(), powerloss, kicks, refine_iters, budget, lb);
            double tsum;
            double tpl = evaluatePowerLossEx(trial.data(), powerloss, &tsum, NULL, NULL);
            /* Adopt only if the worst-case loss itself got closer to 0 dB; a mapping
               that only ties on power loss keeps the start-tile result (higher SNR). */
            if (fabs(tpl) < fabs(best_pl) - 1e-9) {
                best_map = trial; best_pl = tpl; best_sum = tsum;
                src_buf = string(best_src) + " + perturbation search";
                best_src = src_buf.c_str();
            }
        }
    }

    double final_snr;
    evaluateSNR(best_map.data(), powerloss, validcomm, crosstalk, &final_snr);

    char rf[512];
    snprintf(rf, sizeof(rf), "results/result_ploss_%s_%s_Graph%s_%s.txt", use_ds ? "dsarsa" : "ql", tag, argv[1],
             train ? "train" : "infer");
    save_result(rf, train ? "train" : "infer", best_map.data(), best_pl, final_snr, best_src);

    /* Keep these lines and their order: convert.sh parses them. */
    cout << "\nOptimization Complete (" << agent_name << ", " << (train ? "training" : "inference")
         << ", best from " << best_src << ")." << endl;
    printf("Best Worst-Case Power Loss: %.4f dB\n", best_pl);
    printf("SNR at this Power Loss: %.4f dB\n", final_snr);
    display_mapping(best_map.data());

    for (int i = 0; i < T; i++) free(powerloss[i]);
    free(powerloss);
    free4(validcomm);
    free4(crosstalk);
    free(address.row);
    free(address.colum);
    free_graph_memory(G, Gr.nodes);
    return 0;
}
