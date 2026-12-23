#ifndef optical_h
#define optical_h

#include <stdint.h>

/* ---------------- Power-loss data ---------------- */

/* Loads the power-loss matrix for a graph and returns it (routers x routers).
   File: PLOSS_FILE if set, otherwise PLOSS_DIR/appGraph<N>_loss.txt.
   The matrix size decides the number of routers; if it differs from the mesh
   chosen in graph.c, the mesh is re-shaped to match (with a warning).
   Exits with a message if the file is missing, not square, or too small. */
double** load_powerloss(const char* graph_number);
void free_powerloss(double** powerloss);

/* Power loss of one edge placed on tiles ts (source) and td (destination):
   the worse of the directions that carry traffic, since turn-model routes
   from ts to td and from td to ts differ. */
static inline double edgePowerLoss(double** powerlossmatrix, unsigned char dir, int ts, int td)
{
    double l = 0.0;
    if (dir & 1) l = powerlossmatrix[ts][td];
    if (dir & 2) { double b = powerlossmatrix[td][ts]; if (b < l) l = b; }
    return l;
}

/* Worst-case (most negative) power loss over every directed communication
   whose two IP cores are mapped. mapping is tile-indexed:
   mapping[tile] = IP core, or (unsigned short)-1. */
double evaluatePowerLoss(unsigned short* mapping, double** powerlossmatrix);

/* ---------------- Zobrist memo cache (Algorithm 2) ----------------
   Direct-mapped table of 2^16 slots indexed by h & (2^16 - 1), with full
   64-bit hash verification. Each (IP core, router) pair has a 64-bit key
   Z[core][router] from the 32-bit LCG (1103515245, 12345), time-seeded,
   two draws per 64-bit word. Active edge e contributes e * phi. */

#define PL_MEMO_SLOTS (1 << 16)
#define PL_MEMO_MASK  (PL_MEMO_SLOTS - 1)
#define PL_PHI        0x9E3779B97F4A7C15ULL

struct PLMemoEntry {
    uint64_t hash;
    double loss;      /* cached worst-case power loss */
    int wc_edge;      /* index of the worst-case edge, -1 if none */
    int valid;
};

struct PLMemoCache {
    struct PLMemoEntry* table;
    uint64_t* Z;      /* Z[core * tiles + tile] */
    int nodes;
    int tiles;
    long long hits;
    long long misses;
};

/* seed_mix makes each thread's keys different ("fresh Z" per worker). */
void plMemoInit(struct PLMemoCache* mc, int nodes, int tiles, unsigned int seed_mix);
void plMemoFree(struct PLMemoCache* mc);
int  plMemoLookup(struct PLMemoCache* mc, uint64_t hash, double* loss, int* wc_edge);
void plMemoStore(struct PLMemoCache* mc, uint64_t hash, double loss, int wc_edge);

static inline uint64_t plMemoZ(const struct PLMemoCache* mc, int core, int tile)
{
    return mc->Z[(size_t)core * mc->tiles + tile];
}

static inline uint64_t plMemoEdgeKey(int edge_index)
{
    return (uint64_t)edge_index * PL_PHI;
}

#endif
