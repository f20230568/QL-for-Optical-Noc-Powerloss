// dp_powerloss.cpp — self-contained composite heuristic with DP (Zobrist
// memoization) and multithreading for power-loss-aware IP-core mapping.
//
// Follows Samanta, Pratap and Manna, "A Composite Heuristic Framework for
// Accelerated SNR-Aware IP Mapping in Mesh-Based HOENoCs" (Algorithms 1-3),
// with worst-case POWER LOSS as the objective instead of worst-case SNR.
//
// This file does not use graph.c, optical.c or the project headers, so it can
// sit in the same folder as the Q-learning code without clashing with it.
//
// Build:  g++ -O2 -pthread dp_powerloss.cpp -o dp.out
// Run:    PLOSS_FILE=<path/to/appGraphN_loss.txt> ./dp.out <N> [mode] [threads]
//
// Inputs
//   App/Graph<N>.txt        task graph: task count, then an n x n matrix (INF = no edge).
//                           Folder can be changed with GRAPH_DIR.
//   power-loss matrix       PLOSS_FILE (full path), or PLOSS_DIR/appGraph<N>_loss.txt.
//                           Its size sets the number of routers (tiles), so any
//                           graph works as long as its optical data exists.
//   RESULTS_DIR             folder for result_Graph<N>_PLoss.txt (default ./results)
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
// Algorithm 2 (DP): [S3] and [S4] evaluations go through a thread-local,
//   direct-mapped table of 2^16 slots keyed by the Zobrist hash
//     h(M, A) = XOR_p Z[M[p]][p]  XOR  XOR_{e in A} (e * phi),  phi = 0x9E3779B97F4A7C15
//   with full 64-bit verification. Z comes from the 32-bit LCG (1103515245, 12345),
//   time-seeded, two draws per 64-bit word.
// Algorithm 3: N start routers split into T blocks, floor(N/T) each and one extra
//   for the first N mod T; T = min(hardware_concurrency (20 if 0), N).
//   Each thread has its own cache.
// Active edges A: an edge becomes active once both of its IP cores are mapped.

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <algorithm>
#include <thread>
#include <mutex>
#include <chrono>
#include <iomanip>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>

using namespace std;

static const unsigned short UNMAPPED = (unsigned short)-1;
static const uint64_t PHI = 0x9E3779B97F4A7C15ULL;
static const int MEMO_SLOTS = 1 << 16;
static const double EPS = 1e-9;

// --- Problem data (read-only once loaded, shared by all threads) ---

struct Edge { int src, dst; double w; };   // src < dst

static int NN = 0;                          // IP cores
static int NT = 0;                          // routers (tiles)
static int NE = 0;                          // edges
static int ROWS = 0, COLS = 0;              // grid shape, for display only
static vector<Edge> g_edges;
static vector<double> g_loss;               // NT x NT, row-major
static vector<int> g_edge_order;            // heaviest first
static vector<vector<pair<int,int> > > g_adj; // core -> (neighbour, edge)
static vector<double> g_cumbw;
static int g_start_core = 0;

static inline double ploss(int from_tile, int to_tile) {
    return g_loss[(size_t)from_tile * NT + to_tile];
}

// --- Loading ---

static void die(const string& msg) {
    cerr << "Error: " << msg << endl;
    exit(1);
}

static void read_task_graph(const string& path) {
    ifstream f(path.c_str());
    if(!f) die("could not open " + path);
    if(!(f >> NN) || NN <= 0) die("could not read the task count from " + path);

    vector<double> G((size_t)NN * NN, 0.0);
    string tok;
    size_t k = 0;
    while(k < G.size() && f >> tok) {
        if(tok == "INF" || tok == "inf" || tok == "Inf") G[k] = 0.0;
        else G[k] = atof(tok.c_str());
        k++;
    }
    if(k < G.size()) {
        ostringstream os;
        os << path << " ended early: read " << k << " of " << G.size()
           << " values for a " << NN << "x" << NN << " matrix (a row is probably short)";
        die(os.str());
    }
    if(f >> tok) {
        ostringstream os;
        os << path << " has more values than a " << NN << "x" << NN << " matrix (a row is probably long)";
        die(os.str());
    }

    // Undirected, as in graph.c: weight = (G[i][j] + G[j][i]) / 2, edges i < j.
    g_edges.clear();
    for(int i = 0; i < NN; i++)
        for(int j = i + 1; j < NN; j++) {
            double w = (G[(size_t)i * NN + j] + G[(size_t)j * NN + i]) / 2.0;
            if(w != 0) { Edge e = { i, j, w }; g_edges.push_back(e); }
        }
    NE = (int)g_edges.size();

    g_cumbw.assign(NN, 0.0);
    for(int i = 0; i < NN; i++)
        for(int j = 0; j < NN; j++)
            g_cumbw[i] += G[(size_t)i * NN + j] + G[(size_t)j * NN + i];
}

// Grid shapes the optical data is generated for; anything else gets the most
// square factorisation. The shape is only used to print the mapping.
static void set_grid(int tiles) {
    static const int known[][3] = {
        { 8, 2, 4 }, { 12, 4, 3 }, { 16, 4, 4 }, { 24, 4, 6 }, { 30, 5, 6 },
        { 32, 4, 8 }, { 64, 8, 8 }, { 72, 8, 9 }, { 81, 9, 9 }, { 128, 8, 16 } };
    for(size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++)
        if(known[i][0] == tiles) { ROWS = known[i][1]; COLS = known[i][2]; return; }
    ROWS = 1;
    for(int r = 1; r * r <= tiles; r++) if(tiles % r == 0) ROWS = r;
    COLS = tiles / ROWS;
}

static void read_powerloss(const string& path) {
    ifstream f(path.c_str());
    if(!f) die("could not open power-loss file " + path);
    vector<double> vals;
    string tok;
    while(f >> tok) {
        char* end = NULL;
        double v = strtod(tok.c_str(), &end);
        if(end == tok.c_str()) die("bad value '" + tok + "' in " + path);
        vals.push_back(v);
    }
    size_t n = vals.size();
    int t = (int)llround(sqrt((double)n));
    if(n == 0 || (size_t)t * t != n) {
        ostringstream os;
        os << path << " has " << n << " values, which is not a square matrix";
        die(os.str());
    }
    if(t < NN) {
        ostringstream os;
        os << path << " is for " << t << " routers but the graph has " << NN << " tasks";
        die(os.str());
    }
    NT = t;
    g_loss.swap(vals);
    set_grid(NT);
}

static void prepare_problem() {
    g_edge_order.resize(NE);
    for(int e = 0; e < NE; e++) g_edge_order[e] = e;
    stable_sort(g_edge_order.begin(), g_edge_order.end(),
                [](int a, int b) { return g_edges[a].w > g_edges[b].w; });

    g_adj.assign(NN, vector<pair<int,int> >());
    for(int e = 0; e < NE; e++) {
        g_adj[g_edges[e].src].push_back(make_pair(g_edges[e].dst, e));
        g_adj[g_edges[e].dst].push_back(make_pair(g_edges[e].src, e));
    }

    if(NE > 0) {
        const Edge& e = g_edges[g_edge_order[0]];
        g_start_core = (g_cumbw[e.dst] > g_cumbw[e.src]) ? e.dst : e.src;
    } else {
        g_start_core = 0;
        for(int i = 1; i < NN; i++) if(g_cumbw[i] > g_cumbw[g_start_core]) g_start_core = i;
    }
}

// Loss of edge e is read as loss[tile(src)][tile(dst)] with src < dst,
// the same convention as evaluatePowerLoss in optical.c.
static inline double edge_loss(int e, const unsigned short* inv) {
    return ploss(inv[g_edges[e].src], inv[g_edges[e].dst]);
}

// Worst-case loss over all edges of a complete mapping (evaluatePowerLoss).
static double evaluate_mapping(const vector<unsigned short>& map) {
    vector<unsigned short> inv(NN, UNMAPPED);
    for(int t = 0; t < NT; t++) if(map[t] != UNMAPPED) inv[map[t]] = t;
    double worst = 0.0;
    for(int e = 0; e < NE; e++) {
        if(inv[g_edges[e].src] == UNMAPPED || inv[g_edges[e].dst] == UNMAPPED) continue;
        double l = edge_loss(e, inv.data());
        if(l < worst) worst = l;
    }
    return worst;
}

// --- Mapping state ---

struct State {
    vector<unsigned short> map;   // tile -> core
    vector<unsigned short> inv;   // core -> tile
    vector<char> mapped, used, active;
    int count, nactive;
    double worst;                 // worst-case loss over A (0 if A is empty)
    uint64_t hash;                // Zobrist hash h(M, A)
};

struct MemoEntry { uint64_t hash; double loss; int wc_edge; int valid; };

struct Worker {
    bool use_memo;
    vector<uint64_t> Z;           // Z[core * NT + tile]
    vector<MemoEntry> table;
    long long hits, misses, evals;
    State roll;
    vector<unsigned short> cand, cand2;

    Worker(bool memo, unsigned int seed_mix) : use_memo(memo), hits(0), misses(0), evals(0) {
        Z.resize((size_t)NN * NT);
        uint32_t seed = (uint32_t)time(NULL) ^ (seed_mix * 0x9E3779B9u);
        for(size_t k = 0; k < Z.size(); k++) {
            seed = seed * 1103515245u + 12345u;
            uint64_t hi = seed;
            seed = seed * 1103515245u + 12345u;
            uint64_t lo = seed;
            Z[k] = (hi << 32) | lo;
        }
        if(use_memo) {
            table.resize(MEMO_SLOTS);
            for(int i = 0; i < MEMO_SLOTS; i++) table[i].valid = 0;
        }
        cand.resize(NT);
        cand2.resize(NT);
    }
    inline uint64_t z(int core, int tile) const { return Z[(size_t)core * NT + tile]; }
};

static void reset_state(State& s) {
    s.map.assign(NT, UNMAPPED);
    s.inv.assign(NN, UNMAPPED);
    s.mapped.assign(NN, 0);
    s.used.assign(NT, 0);
    s.active.assign(NE, 0);
    s.count = 0; s.nactive = 0; s.worst = 0.0; s.hash = 0;
}

static void copy_state(State& d, const State& s) {
    d.map = s.map; d.inv = s.inv; d.mapped = s.mapped; d.used = s.used; d.active = s.active;
    d.count = s.count; d.nactive = s.nactive; d.worst = s.worst; d.hash = s.hash;
}

static void place(const Worker& w, State& s, int core, int tile) {
    s.map[tile] = core;
    s.inv[core] = tile;
    s.mapped[core] = 1;
    s.used[tile] = 1;
    s.count++;
    s.hash ^= w.z(core, tile);
    for(size_t k = 0; k < g_adj[core].size(); k++) {
        int other = g_adj[core][k].first, e = g_adj[core][k].second;
        if(s.mapped[other] && !s.active[e]) {
            s.active[e] = 1;
            s.nactive++;
            s.hash ^= (uint64_t)e * PHI;
            double l = edge_loss(e, s.inv.data());
            if(l < s.worst) s.worst = l;
        }
    }
}

static double evaluate_full(const State& s, int* wc_edge) {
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
static double evaluate(Worker& w, const State& s, int* wc_edge) {
    w.evals++;
    if(!w.use_memo) return evaluate_full(s, wc_edge);
    MemoEntry& slot = w.table[s.hash & (MEMO_SLOTS - 1)];
    if(slot.valid && slot.hash == s.hash) {
        w.hits++;
        if(wc_edge) *wc_edge = slot.wc_edge;
        return slot.loss;
    }
    w.misses++;
    int idx;
    double v = evaluate_full(s, &idx);
    slot.hash = s.hash; slot.loss = v; slot.wc_edge = idx; slot.valid = 1;
    if(wc_edge) *wc_edge = idx;
    return v;
}

// [S1] SELECTNEXTCORE
static int select_next_core(const State& s) {
    for(int k = 0; k < NE; k++) {
        const Edge& e = g_edges[g_edge_order[k]];
        if(s.mapped[e.src] && !s.mapped[e.dst]) return e.dst;
        if(s.mapped[e.dst] && !s.mapped[e.src]) return e.src;
    }
    // Nothing leaves the mapped set: start the next connected component the
    // same way as the first (heaviest edge, endpoint with more bandwidth).
    for(int k = 0; k < NE; k++) {
        const Edge& e = g_edges[g_edge_order[k]];
        if(!s.mapped[e.src] && !s.mapped[e.dst]) return (g_cumbw[e.dst] > g_cumbw[e.src]) ? e.dst : e.src;
    }
    for(int i = 0; i < NN; i++) if(!s.mapped[i]) return i;   // cores with no edges
    return -1;
}

// [S2] FINDPOSITIONS. Placing a core only adds its edges to mapped cores, so
// the new worst case is min(current worst, those edges) — exactly what the
// full evaluator would return.
static int find_positions(const State& s, int core, vector<unsigned short>& P) {
    double best = -1e300;
    int count = 0;
    for(int t = 0; t < NT; t++) {
        if(s.used[t]) continue;
        double v = s.worst;
        for(size_t k = 0; k < g_adj[core].size(); k++) {
            int other = g_adj[core][k].first;
            if(!s.mapped[other]) continue;
            double l = (core < other) ? ploss(t, s.inv[other]) : ploss(s.inv[other], t);
            if(l < v) v = l;
        }
        if(v > best + EPS) { best = v; count = 0; P[count++] = t; }
        else if(v >= best - EPS) { P[count++] = t; }
    }
    return count;
}

static void greedy_complete(Worker& w, State& s) {
    while(s.count < NN) {
        int c = select_next_core(s);
        if(c < 0) break;
        int n = find_positions(s, c, w.cand2);
        if(n == 0) break;
        place(w, s, c, w.cand2[0]);
    }
}

// [S3] PREDICTBEST (Algorithm 2)
static int predict_best(Worker& w, const State& s, int core, const vector<unsigned short>& P, int n) {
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

static void swap_cores(const Worker& w, State& s, int x, int y) {
    int tx = s.inv[x], ty = s.inv[y];
    s.hash ^= w.z(x, tx) ^ w.z(y, ty) ^ w.z(x, ty) ^ w.z(y, tx);
    s.map[tx] = y; s.map[ty] = x;
    s.inv[x] = ty; s.inv[y] = tx;
}

// [S4] LOCALIMPROVE
static void local_improve(Worker& w, State& s) {
    for(int iter = 0; iter < 10000; iter++) {
        int wc;
        double cur = evaluate(w, s, &wc);
        if(wc < 0) return;
        int ends[2] = { g_edges[wc].src, g_edges[wc].dst };
        bool improved = false;
        for(int k = 0; k < 2 && !improved; k++) {
            int x = ends[k];
            for(int y = 0; y < NN && !improved; y++) {
                if(y == x || !s.mapped[y]) continue;
                swap_cores(w, s, x, y);
                double v = evaluate(w, s, NULL);
                if(v > cur + EPS) { s.worst = v; improved = true; }
                else swap_cores(w, s, x, y);
            }
        }
        if(!improved) return;
    }
}

// GENERATEMAPPING for one start router.
static void generate_mapping(Worker& w, int start_tile, vector<unsigned short>& out) {
    State s;
    reset_state(s);
    place(w, s, g_start_core, start_tile);
    while(s.count < NN) {
        int c = select_next_core(s);                                // [S1]
        if(c < 0) break;
        int n = find_positions(s, c, w.cand);                       // [S2]
        if(n == 0) break;
        int b = (n > 1) ? predict_best(w, s, c, w.cand, n) : 0;     // [S3]
        place(w, s, c, w.cand[b]);
        if(s.nactive > 2) local_improve(w, s);                      // [S4]
    }
    out = s.map;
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
    Worker w(use_memo, tid + 1);
    res.found = false;
    res.best = -1e300;
    vector<unsigned short> m;
    for(int r = first; r < last; r++) {
        generate_mapping(w, r, m);
        double l = evaluate_mapping(m);
        {
            lock_guard<mutex> lock(g_print_mtx);
            cout << "Iteration Start Tile [" << setw(2) << r << "]: Worst-Case Power Loss = "
                 << fixed << setprecision(4) << l << " dB" << endl;
        }
        if(!res.found || l > res.best + EPS) { res.found = true; res.best = l; res.map = m; }
    }
    res.hits = w.hits; res.misses = w.misses; res.evals = w.evals;
}

static void print_mapping(ostream& os, const vector<unsigned short>& map) {
    for(int r = 0; r < ROWS; r++) {
        for(int c = 0; c < COLS; c++) {
            unsigned short v = map[r * COLS + c];
            if(v == UNMAPPED) os << "X"; else os << v;
            os << (c == COLS - 1 ? "\n" : "\t");
        }
    }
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
    string graph = argv[1];
    int mode = (argc > 2) ? atoi(argv[2]) : 2;
    if(mode < 1 || mode > 4) { cout << "Unknown mode " << mode << ", using 2 (PDPCompo)" << endl; mode = 2; }
    bool parallel = (mode == 2 || mode == 3);
    bool use_memo = (mode == 2 || mode == 4);
    const char* mode_name = (mode == 1) ? "Compo" : (mode == 2) ? "PDPCompo"
                          : (mode == 3) ? "PCompo" : "DPCompo";

    const char* gdir = getenv("GRAPH_DIR");
    string graph_file = string((gdir && *gdir) ? gdir : "App") + "/Graph" + graph + ".txt";

    string ploss_file;
    const char* pf = getenv("PLOSS_FILE");
    const char* pd = getenv("PLOSS_DIR");
    if(pf && *pf) ploss_file = pf;
    else if(pd && *pd) ploss_file = string(pd) + "/appGraph" + graph + "_loss.txt";
    else die("set PLOSS_FILE (or PLOSS_DIR) to the power-loss data for graph " + graph);

    read_task_graph(graph_file);
    read_powerloss(ploss_file);
    prepare_problem();

    unsigned int T = 1;
    if(parallel) {
        T = thread::hardware_concurrency();
        if(T == 0) T = 20;
        if(argc > 3 && atoi(argv[3]) > 0) T = atoi(argv[3]);
        if(T > (unsigned int)NT) T = NT;
    }

    cout << "Graph file: " << graph_file << endl;
    cout << "Power-loss file: " << ploss_file << endl;
    cout << "Tasks: " << NN << ", edges: " << NE << ", routers: " << NT
         << " (" << ROWS << "x" << COLS << "), start core: " << g_start_core << endl;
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
    print_mapping(cout, best_map);
    cout << "********************************************" << endl;

    const char* rd = getenv("RESULTS_DIR");
    string res_name = string((rd && *rd) ? rd : "./results") + "/result_Graph" + graph + "_PLoss.txt";
    ofstream rf(res_name.c_str());
    if(!rf) cerr << "Warning: could not write " << res_name << " (does the folder exist?)" << endl;
    else {
        rf << "Mode: " << mode_name << endl;
        rf << "Worst-Case Power Loss: " << fixed << setprecision(4) << best << " dB" << endl;
        rf << "Optimization time: " << setprecision(4) << secs << " s" << endl;
        print_mapping(rf, best_map);
    }
    return 0;
}
