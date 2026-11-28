#ifndef predictive_h
#define predictive_h

/* Composite heuristic (Algorithm 1) with DP (Algorithm 2) and multithreading
   (Algorithm 3), with worst-case power loss as the objective.
   Implemented in predictiveOptical.cpp. */

#include <vector>
#include <stdint.h>
#include "graph.h"
#include "optical.h"

/* One partial or complete mapping. */
struct MapState {
    std::vector<unsigned short> map;   /* tile -> IP core (or UNMAPPED) */
    std::vector<unsigned short> inv;   /* IP core -> tile (or UNMAPPED) */
    std::vector<char> mapped;          /* IP core mapped? */
    std::vector<char> used;            /* tile used? */
    std::vector<char> active;          /* edge in A (both IP cores mapped)? */
    int count;                         /* IP cores mapped */
    int nactive;                       /* |A| */
    double worst;                      /* worst-case loss over A (0 if A is empty) */
    uint64_t hash;                     /* Zobrist hash h(M, A) */
};

/* Per-thread data: memo cache, Zobrist keys and scratch buffers. */
struct Worker {
    bool use_memo;
    struct PLMemoCache memo;           /* keys are always allocated: the hash is
                                          maintained even when the cache is off */
    long long evals;
    MapState roll;                     /* [S3] rollout scratch */
    std::vector<unsigned short> cand;  /* [S2] candidates, outer level */
    std::vector<unsigned short> cand2; /* [S2] candidates inside rollouts */
};

/* SORTEDGESDECN + SELSTARTCORE and the adjacency lists. Call once. */
void prepare_problem(float** G, double** powerloss);
int  start_core(void);

void worker_init(Worker& w, bool use_memo, unsigned int seed_mix);
void worker_free(Worker& w);

void reset_state(MapState& s);
void place(const Worker& w, MapState& s, int core, int tile);

double evaluate(Worker& w, const MapState& s, int* wc_edge);       /* memoized EVALUATE */

int  select_next_core(const MapState& s);                            /* [S1] */
int  find_positions(const MapState& s, int core,
                    std::vector<unsigned short>& P);                 /* [S2] */
void greedy_complete(Worker& w, MapState& s);                        /* [S1]-[S2] rollout */
int  predict_best(Worker& w, const MapState& s, int core,
                  const std::vector<unsigned short>& P, int n);      /* [S3] */
void local_improve(Worker& w, MapState& s);                          /* [S4] */

/* GENERATEMAPPING for one start router; out is tile-indexed. */
void generate_mapping(Worker& w, int start_tile, std::vector<unsigned short>& out);

void display_mapping(const unsigned short* mapping);

#endif
