// Composite heuristic mapping with DP (Zobrist memoization) and multithreading,
// following Samanta, Pratap and Manna, "A Composite Heuristic Framework for
// Accelerated SNR-Aware IP Mapping in Mesh-Based HOENoCs" (Algorithms 1-3),
// with worst-case POWER LOSS as the objective instead of worst-case SNR.
//
// Files
//   graph.c / graph.h        task graph loading (Gr, edges), mesh shape
//   optical.c / optical.h    power-loss data, evaluatePowerLoss, Zobrist memo cache
//   predictive.h             heuristic stages and state
//   predictiveOptical.cpp    the stages [S1]-[S4], threads and main (this file)
//
// Build:  g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c -lm -o dp.out
// Run:    PLOSS_FILE=<appGraphN_loss.txt> ./dp.out <N> [mode] [threads]
//         GRAPH_DIR   folder with Graph<N>.txt (default App)
//         RESULTS_DIR folder for result_Graph<N>_PLoss.txt (default ./results)
//
// Modes
//   1 = Compo     (sequential, no memo)
//   2 = PDPCompo  (multithreaded + memo)   <- default, used by run_dp.sh
//   3 = PCompo    (multithreaded, no memo)
//   4 = DPCompo   (sequential + memo)
// All four return the same mapping; only the run time differs.
//
// Algorithm 1 (MAPPER / GENERATEMAPPING)
//   SORTEDGESDECN    edges sorted by communication weight, descending
//   SELSTARTCORE     endpoint of the heaviest edge with the larger cumulative bandwidth
//   for every start router r: GENERATEMAPPING(r)
//     [S1] SELECTNEXTCORE  first edge (sorted order) with exactly one mapped
//                          endpoint; its unmapped endpoint is mapped next
//     [S2] FINDPOSITIONS   free routers tying for the best worst-case loss over
//                          the active edges after tentatively placing the core
//     [S3] PREDICTBEST     if several tie: greedily complete the mapping from each
//                          with [S1]-[S2] (no [S3]) and keep the best completion
//     [S4] LOCALIMPROVE    when |A| > 2: try pairwise IP-core swaps on the worst
//                          active edge, accepting any strict improvement, until none
//   return the best mapping over all start routers
// Algorithm 2 (DP): [S3] and [S4] evaluations go through the thread-local
//   Zobrist memo cache in optical.c, keyed by
//     h(M, A) = XOR_p Z[M[p]][p]  XOR  XOR_{e in A} (e * phi)
// Algorithm 3: N start routers split into T blocks, floor(N/T) each and one
//   extra for the first N mod T; T = min(hardware_concurrency (20 if 0), N).
// Active edges A: an edge becomes active once both of its IP cores are mapped.
// Every direction of an edge that carries traffic in Graph<N>.txt is checked,
// because turn-model routes from s to d and from d to s differ.

#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <algorithm>
#include <thread>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <stdlib.h>
#include "graph.h"
#include "optical.h"
#include "predictive.h"

using namespace std;

static const unsigned short UNMAPPED = (unsigned short)-1;
static const double EPS = 1e-9;

// --- Read-only problem data shared by all threads ---
static int NN = 0, NT = 0, NE = 0;
static double** g_powerloss = NULL;
static vector<int> g_edge_order;                    // heaviest edge first
static vector<vector<pair<int,int> > > g_adj;       // core -> (neighbour, edge)
static vector<float> g_cumbw;                       // cumulative bandwidth
static int g_start_core = 0;

// Loss of edge e: the worse of its directions that carry traffic.
static inline double edge_loss(int e, const unsigned short* inv) {
    return edgePowerLoss(g_powerloss, edges[e].dir, inv[edges[e].source], inv[edges[e].destination]);
}

// --- Setup: SORTEDGESDECN and SELSTARTCORE ---

void prepare_problem(float** G, double** powerloss) {
    NN = Gr.nodes;
    NT = Gr.rows * Gr.colums;
    NE = Gr.edges;
    g_powerloss = powerloss;

    g_edge_order.resize(NE);
    for(int e = 0; e < NE; e++) g_edge_order[e] = e;
    stable_sort(g_edge_order.begin(), g_edge_order.end(),
                [](int a, int b) { return edges[a].edge_weight > edges[b].edge_weight; });

    g_adj.assign(NN, vector<pair<int,int> >());
    for(int e = 0; e < NE; e++) {
        g_adj[edges[e].source].push_back(make_pair((int)edges[e].destination, e));
        g_adj[edges[e].destination].push_back(make_pair((int)edges[e].source, e));
    }

    g_cumbw.resize(NN);
    for(int i = 0; i < NN; i++) g_cumbw[i] = get_cumulative_bandwidth((unsigned short)i, G);

    if(NE > 0) {
        int e = g_edge_order[0];
        int a = edges[e].source, b = edges[e].destination;
        g_start_core = (g_cumbw[b] > g_cumbw[a]) ? b : a;
    } else {
        g_start_core = 0;
        for(int i = 1; i < NN; i++) if(g_cumbw[i] > g_cumbw[g_start_core]) g_start_core = i;
    }
}

int start_core(void) { return g_start_core; }

// --- Worker and state ---

void worker_init(Worker& w, bool use_memo, unsigned int seed_mix) {
    w.use_memo = use_memo;
    w.evals = 0;
    plMemoInit(&w.memo, NN, NT, seed_mix);
    w.cand.assign(NT, 0);
    w.cand2.assign(NT, 0);
}

void worker_free(Worker& w) { plMemoFree(&w.memo); }

void reset_state(MapState& s) {
    s.map.assign(NT, UNMAPPED);
    s.inv.assign(NN, UNMAPPED);
    s.mapped.assign(NN, 0);
    s.used.assign(NT, 0);
    s.active.assign(NE, 0);
    s.count = 0; s.nactive = 0; s.worst = 0.0; s.hash = 0;
}

static void copy_state(MapState& d, const MapState& s) {
    d.map = s.map; d.inv = s.inv; d.mapped = s.mapped; d.used = s.used; d.active = s.active;
    d.count = s.count; d.nactive = s.nactive; d.worst = s.worst; d.hash = s.hash;
}

// Map core to tile and activate its edges to already-mapped cores.
void place(const Worker& w, MapState& s, int core, int tile) {
    s.map[tile] = core;
    s.inv[core] = tile;
    s.mapped[core] = 1;
    s.used[tile] = 1;
    s.count++;
    s.hash ^= plMemoZ(&w.memo, core, tile);
    for(size_t k = 0; k < g_adj[core].size(); k++) {
        int other = g_adj[core][k].first, e = g_adj[core][k].second;
        if(s.mapped[other] && !s.active[e]) {
            s.active[e] = 1;
            s.nactive++;
            s.hash ^= plMemoEdgeKey(e);
            double l = edge_loss(e, s.inv.data());
            if(l < s.worst) s.worst = l;
        }
    }
}

// Full evaluator: worst-case loss over the active edges.
static double evaluate_full(const MapState& s, int* wc_edge) {
    double worst = 0.0;
    int idx = -1;
    for(int e = 0; e < NE; e++) {
        if(!s.active[e]) continue;
        double l = edge_loss(e, s.inv.data());
        if(l < worst) { worst = l; idx = e; }
    }
    if(wc_edge) *wc_edge = idx;
    return worst;
}

// Memoized evaluator (Algorithm 2, lines 5-10).
double evaluate(Worker& w, const MapState& s, int* wc_edge) {
    w.evals++;
    if(!w.use_memo) return evaluate_full(s, wc_edge);
    double v;
    int idx;
    if(plMemoLookup(&w.memo, s.hash, &v, &idx)) {
        if(wc_edge) *wc_edge = idx;
        return v;
    }
    v = evaluate_full(s, &idx);
    plMemoStore(&w.memo, s.hash, v, idx);
    if(wc_edge) *wc_edge = idx;
    return v;
}

// [S1] SELECTNEXTCORE
int select_next_core(const MapState& s) {
    for(int k = 0; k < NE; k++) {
        int e = g_edge_order[k];
        int a = edges[e].source, b = edges[e].destination;
        if(s.mapped[a] && !s.mapped[b]) return b;
        if(s.mapped[b] && !s.mapped[a]) return a;
    }
    // Nothing leaves the mapped set: start the next connected component the
    // same way as the first (heaviest edge, endpoint with more bandwidth).
    for(int k = 0; k < NE; k++) {
        int e = g_edge_order[k];
        int a = edges[e].source, b = edges[e].destination;
        if(!s.mapped[a] && !s.mapped[b]) return (g_cumbw[b] > g_cumbw[a]) ? b : a;
    }
    for(int i = 0; i < NN; i++) if(!s.mapped[i]) return i;   // cores with no edges
    return -1;
}

// [S2] FINDPOSITIONS. Placing a core only adds its edges to mapped cores, so
// the new worst case is min(current worst, those edges) - exactly what the
// full evaluator would return.
int find_positions(const MapState& s, int core, vector<unsigned short>& P) {
    double best = -1e300;
    int count = 0;
    for(int t = 0; t < NT; t++) {
        if(s.used[t]) continue;
        double v = s.worst;
        for(size_t k = 0; k < g_adj[core].size(); k++) {
            int other = g_adj[core][k].first;
            if(!s.mapped[other]) continue;
            int e = g_adj[core][k].second;
            double l = (core < other) ? edgePowerLoss(g_powerloss, edges[e].dir, t, s.inv[other])
                                      : edgePowerLoss(g_powerloss, edges[e].dir, s.inv[other], t);
            if(l < v) v = l;
        }
        if(v > best + EPS) { best = v; count = 0; P[count++] = t; }
        else if(v >= best - EPS) { P[count++] = t; }
    }
    return count;
}

// Greedy completion with [S1]-[S2] only (first tied router, no [S3]/[S4]).
void greedy_complete(Worker& w, MapState& s) {
    while(s.count < NN) {
        int c = select_next_core(s);
        if(c < 0) break;
        int n = find_positions(s, c, w.cand2);
        if(n == 0) break;
        place(w, s, c, w.cand2[0]);
    }
}

// [S3] PREDICTBEST (Algorithm 2)
int predict_best(Worker& w, const MapState& s, int core, const vector<unsigned short>& P, int n) {
    double best = -1e300;
    int best_idx = 0;
    for(int i = 0; i < n; i++) {
        copy_state(w.roll, s);
        place(w, w.roll, core, P[i]);
        greedy_complete(w, w.roll);
        double v = evaluate(w, w.roll, NULL);
        if(v > best + EPS) { best = v; best_idx = i; }
    }
    return best_idx;
}

static void swap_cores(const Worker& w, MapState& s, int x, int y) {
    int tx = s.inv[x], ty = s.inv[y];
    s.hash ^= plMemoZ(&w.memo, x, tx) ^ plMemoZ(&w.memo, y, ty)
            ^ plMemoZ(&w.memo, x, ty) ^ plMemoZ(&w.memo, y, tx);
    s.map[tx] = y; s.map[ty] = x;
    s.inv[x] = ty; s.inv[y] = tx;
}

// [S4] LOCALIMPROVE
void local_improve(Worker& w, MapState& s) {
    for(int iter = 0; iter < 10000; iter++) {
        int wc;
        double cur = evaluate(w, s, &wc);
        if(wc < 0) return;                 // no lossy edge to improve
        int ends[2] = { edges[wc].source, edges[wc].destination };
        bool improved = false;
        for(int k = 0; k < 2 && !improved; k++) {
            int x = ends[k];
            for(int y = 0; y < NN && !improved; y++) {
                if(y == x || !s.mapped[y]) continue;
                swap_cores(w, s, x, y);
                double v = evaluate(w, s, NULL);
                if(v > cur + EPS) { s.worst = v; improved = true; }
                else swap_cores(w, s, x, y);   // undo
            }
        }
        if(!improved) return;
    }
}

// GENERATEMAPPING for one start router.
void generate_mapping(Worker& w, int start_tile, vector<unsigned short>& out) {
    MapState s;
    reset_state(s);
    place(w, s, g_start_core, start_tile);
    while(s.count < NN) {
        int c = select_next_core(s);                                // [S1]
        if(c < 0) break;
        int n = find_positions(s, c, w.cand);                       // [S2]
        if(n == 0) break;                                           // more cores than routers
        int b = (n > 1) ? predict_best(w, s, c, w.cand, n) : 0;     // [S3]
        place(w, s, c, w.cand[b]);
        if(s.nactive > 2) local_improve(w, s);                      // [S4]
    }
    out = s.map;
}

void display_mapping(const unsigned short* mapping) {
    for(int r = 0; r < Gr.rows; r++) {
        for(int c = 0; c < Gr.colums; c++) {
            unsigned short v = mapping[r * Gr.colums + c];
            if(v == UNMAPPED) cout << "X"; else cout << v;
            cout << (c == Gr.colums - 1 ? "\n" : "\t");
        }
    }
}

// --- Multithreaded driver (Algorithm 3) ---

struct BlockResult {
    bool found;
    double best;
    vector<unsigned short> map;
    long long hits, misses, evals;
};

static mutex g_print_mtx;

static void run_block(int first, int last, bool use_memo, unsigned int tid, BlockResult& res) {
    Worker w;
    worker_init(w, use_memo, tid + 1);
    res.found = false;
    res.best = -1e300;
    vector<unsigned short> m;
    for(int r = first; r < last; r++) {
        generate_mapping(w, r, m);
        double l = evaluatePowerLoss(m.data(), g_powerloss);
        {
            lock_guard<mutex> lock(g_print_mtx);
            cout << "Iteration Start Tile [" << setw(2) << r << "]: Worst-Case Power Loss = "
                 << fixed << setprecision(4) << l << " dB" << endl;
        }
        if(!res.found || l > res.best + EPS) { res.found = true; res.best = l; res.map = m; }
    }
    res.hits = w.memo.hits; res.misses = w.memo.misses; res.evals = w.evals;
    worker_free(w);
}

int main(int argc, char* argv[]) {
    if(argc < 2) {
        cout << "Usage: PLOSS_FILE=<file> ./dp.out <Graph_Number> [Mode] [Threads]\n"
                "  Mode 1 = Compo, 2 = PDPCompo (default), 3 = PCompo, 4 = DPCompo\n"
                "  PLOSS_FILE  power-loss matrix (or PLOSS_DIR holding appGraph<N>_loss.txt)\n"
                "  GRAPH_DIR   folder with Graph<N>.txt (default App)\n"
                "  RESULTS_DIR folder for result_Graph<N>_PLoss.txt (default ./results)" << endl;
        return 1;
    }
    const char* graph = argv[1];
    int mode = (argc > 2) ? atoi(argv[2]) : 2;
    if(mode < 1 || mode > 4) { cout << "Unknown mode " << mode << ", using 2 (PDPCompo)" << endl; mode = 2; }
    bool parallel = (mode == 2 || mode == 3);
    bool use_memo = (mode == 2 || mode == 4);
    const char* mode_name = (mode == 1) ? "Compo" : (mode == 2) ? "PDPCompo"
                          : (mode == 3) ? "PCompo" : "DPCompo";

    float** G = intialize_graph(graph);           // graph.c
    double** powerloss = load_powerloss(graph);   // optical.c (may re-shape the mesh)
    prepare_problem(G, powerloss);

    unsigned int T = 1;
    if(parallel) {
        T = thread::hardware_concurrency();
        if(T == 0) T = 20;
        if(argc > 3 && atoi(argv[3]) > 0) T = atoi(argv[3]);
        if(T > (unsigned int)NT) T = NT;
    }

    const char* gdir = getenv("GRAPH_DIR");
    cout << "Graph file: " << ((gdir && *gdir) ? gdir : "App") << "/Graph" << graph << ".txt" << endl;
    cout << "Tasks: " << NN << ", edges: " << NE << ", routers: " << NT
         << " (" << Gr.rows << "x" << Gr.colums << "), start core: " << g_start_core << endl;
    cout << "Mode: " << mode_name << " (" << T << " thread" << (T > 1 ? "s" : "")
         << (use_memo ? ", Zobrist memo cache" : ", no memo cache") << ")" << endl;
    cout << "\nStarting Optimization (all iterations will be shown below)...\n" << endl;

    vector<int> first(T), last(T);
    int base = NT / T, extra = NT % T, at = 0;
    for(unsigned int t = 0; t < T; t++) {
        first[t] = at;
        at += base + ((int)t < extra ? 1 : 0);
        last[t] = at;
    }

    vector<BlockResult> results(T);
    auto t0 = chrono::steady_clock::now();
    if(T == 1) run_block(first[0], last[0], use_memo, 0, results[0]);
    else {
        vector<thread> threads;
        for(unsigned int t = 0; t < T; t++)
            threads.emplace_back(run_block, first[t], last[t], use_memo, t, ref(results[t]));
        for(auto& th : threads) th.join();
    }
    double secs = chrono::duration<double>(chrono::steady_clock::now() - t0).count();

    // Reduce in block order with a strict '>', so ties go to the lowest start router.
    double best = -1e300;
    bool have = false;
    vector<unsigned short> best_map(NT, UNMAPPED);
    long long hits = 0, misses = 0, evals = 0;
    for(unsigned int t = 0; t < T; t++) {
        hits += results[t].hits; misses += results[t].misses; evals += results[t].evals;
        if(results[t].found && (!have || results[t].best > best + EPS)) {
            best = results[t].best; have = true; best_map = results[t].map;
        }
    }

    cout << "\n********************************************" << endl;
    cout << "FINAL RESULTS FOR GRAPH " << graph << " (" << mode_name << ")" << endl;
    cout << "Best Worst-Case Power Loss Found: " << fixed << setprecision(4) << best << " dB" << endl;
    cout << "Optimization time: " << setprecision(4) << secs << " s" << endl;
    cout << "Evaluations: " << evals;
    if(use_memo) cout << " (cache hits " << hits << ", misses " << misses << ")";
    cout << endl;
    cout << "Final Mapping (Grid):" << endl;
    display_mapping(best_map.data());
    cout << "********************************************" << endl;

    const char* rd = getenv("RESULTS_DIR");
    string res_name = string((rd && *rd) ? rd : "./results") + "/result_Graph" + graph + "_PLoss.txt";
    ofstream rf(res_name.c_str());
    if(!rf) cerr << "Warning: could not write " << res_name << " (does the folder exist?)" << endl;
    else {
        rf << "Mode: " << mode_name << endl;
        rf << "Worst-Case Power Loss: " << fixed << setprecision(4) << best << " dB" << endl;
        rf << "Optimization time: " << setprecision(4) << secs << " s" << endl;
        for(int i = 0; i < NT; i++) {
            if(best_map[i] == UNMAPPED) rf << "X"; else rf << best_map[i];
            rf << (i % Gr.colums == Gr.colums - 1 ? "\n" : "\t");
        }
    }

    free_powerloss(powerloss);
    free_graph(G);
    return 0;
}
