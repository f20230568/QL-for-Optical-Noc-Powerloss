#ifndef optical_h
#define optical_h

#include "graph.h"

/*
 * Root folder of the optical data set. Each routing heuristic has its own
 * folder containing  powerloss/appGraph<N>_loss.txt,
 *                    crosstalk/appGraph<N>_valid.txt,
 *                    crosstalk/appGraph<N>_crosstalk.txt.
 * Change the default here, or override at run time without recompiling:
 *     OPTICAL_DATA_DIR=OpticalData_Routing/Graphs-XY ./a.out 40 3
 */
#define OPTICAL_DATA_DIR_DEFAULT "OpticalData_Routing/Graphs-OddEven"

const char* optical_data_dir(void);
/* Filename-safe tag derived from the data directory (used to keep Q-weights
   and result files of different heuristics apart). */
void optical_data_tag(char *buf, int buflen);

/* All readers return 0 on success, -1 on a missing file or missing values. */
int read_powerloss(double **powerloss, int graph_number);
int read_validcomm(bool ****validcomm, int graph_number);
int read_crosstalk(double ****crosstalk, int graph_number);

/* Largest |power loss| between distinct tiles (normalisation constant). */
double powerloss_scale(double **powerloss);

/* Signed power loss of the worst direction actually used between task_a
   (on tile_a) and task_b (on tile_b). "Worst" = farthest from 0 dB, so the
   result is correct whether the files store losses as negative or positive dB. */
double link_worst_loss(double **powerloss, unsigned short task_a, unsigned short task_b,
                       unsigned short tile_a, unsigned short tile_b);

/* Worst-case (farthest from 0) signed power loss over all mapped directed
   communications. Optional outputs: sum of |loss| (tie-breaker) and the tiles
   of the worst link (-1 if none). Returns 0.0 if no communication is mapped. */
double evaluatePowerLossEx(unsigned short *mapping, double **powerlossmatrix,
                           double *sum_abs, int *wc_src_tile, int *wc_dst_tile);
double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix);

/* Search key for local refinement. Returns worst |loss| (>= 0); also gives the
   number of directed links at that worst level, the sum of |loss|, and (if
   worst_tiles != NULL, size rows*colums) marks every tile on a worst link. */
double evaluatePowerLossKey(unsigned short *mapping, double **powerlossmatrix,
                            int *count_at_worst, double *sum_abs, unsigned char *worst_tiles);

void evaluateSNR(unsigned short *mapping, double **powerlossmatrix, bool ****validcomm,
                 double ****crosstalk, double *SNR);

double dbToVal(double db);
double valToDb(double val);

#endif
