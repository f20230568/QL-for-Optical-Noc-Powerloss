#ifndef optical_h
#define optical_h

#include <stdbool.h>

// Function Prototypes
void read_powerloss(double **powerloss, int graph_number);
double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix);
void read_validcomm(bool ****validcomm, int graph_no);
void read_crosstalk(double ****crosstalk, int graph_no);
void evaluateSNR(unsigned short *mapping, double **powerlossmatrix, bool ****validcomm, double ****crosstalk, double *SNR);
double dbToVal(double db);
double valToDb(double val);

#endif