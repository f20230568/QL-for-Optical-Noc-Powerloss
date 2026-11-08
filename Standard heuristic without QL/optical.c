#include "graph.h"
#include "optical.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
extern struct graph_info Gr;
extern struct edge_info *edges;

/* Missing data files are fatal: continuing would run the heuristic on
   uninitialised memory and print meaningless results. */
static FILE* open_or_die(const char *file_name)
{
    FILE *ptr = fopen(file_name, "r");
    if (ptr == NULL)
    {
        printf("file can't be opened: %s\n", file_name);
        exit(1);
    }
    return ptr;
}

void read_powerloss(double **powerloss, int graph_number)
{
    int i, j;
    FILE *ptr;
    char arg[16];
    char file_name[300];

    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/Graphs-XY-Crux/powerloss/appGraph");
    strcat(file_name, arg);
    strcat(file_name, "_loss.txt");
    printf("%s\n", file_name);
    ptr = open_or_die(file_name);

    int missing = 0;
    for (i = 0; i < Gr.rows*Gr.colums; i++)
    {
        for (j = 0; j < Gr.rows*Gr.colums; j++)
        {
            if (fscanf(ptr, "%lf", &powerloss[i][j]) != 1)
            {
                powerloss[i][j] = 0.0;
                missing++;
            }
        }
    }
    fclose(ptr);
    if (missing)
    {
        printf("Error: %s is missing %d values\n", file_name, missing);
        exit(1);
    }
}

double evaluatePowerLoss(unsigned short *mapping, double **powerlossmatrix)
{
    double loss_wc = 0.0;
    bool have_loss = false;
    int tiles = Gr.rows*Gr.colums;
    unsigned short *inv_map = new unsigned short[Gr.nodes];

    for (int i = 0; i < Gr.nodes; i++)
        inv_map[i] = (unsigned short)(-1);

    for (int i = 0; i < tiles; i++)
    {
        if (mapping[i] != (unsigned short)(-1) && mapping[i] < Gr.nodes)
            inv_map[mapping[i]] = i;
    }

    for (int i = 0; i < Gr.edges; i++)
    {
        int task_a = edges[i].source;
        int task_b = edges[i].destination;

        int tile_a = inv_map[task_a];
        int tile_b = inv_map[task_b];

        if (tile_a >= tiles || tile_b >= tiles)
            continue;

        /* Check every direction that actually carries traffic: the
           power-loss matrix is directional (src tile -> dst tile). */
        int ab, ba;
        task_directions(task_a, task_b, &ab, &ba);
        for (int d = 0; d < 2; d++)
        {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            double loss = (d == 0) ? powerlossmatrix[tile_a][tile_b] : powerlossmatrix[tile_b][tile_a];

            /*
             * Mapping power-loss cost is the worst absolute link loss.
             * A value closer to zero is better, so the mapping with the
             * smallest absolute worst-case loss is preferred.
             */
            if (!have_loss || fabs(loss) > fabs(loss_wc))
            {
                loss_wc = loss;
                have_loss = true;
            }
        }
    }

    delete[] inv_map;
    return have_loss ? loss_wc : 0.0;
}

void read_validcomm(bool ****validcomm, int graph_number)
{
    int i, j, k, l;
    FILE *ptr;
    char arg[16];
    char file_name[300];

    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/Graphs-XY-Crux/crosstalk/appGraph");
    strcat(file_name, arg);
    strcat(file_name, "_valid.txt");
    printf("%s\n", file_name);
    ptr = open_or_die(file_name);

    long missing = 0;
    for (i = 0; i < Gr.rows*Gr.colums; i++)
    {
        for (j = 0; j < Gr.rows*Gr.colums; j++)
        {
            for (k = 0; k < Gr.rows*Gr.colums; k++)
            {
                for (l = 0; l < Gr.rows*Gr.colums; l++)
                {
                    /* Read into an int: "%d" into a bool* writes 4 bytes into a
                       1-byte slot and overflows the row buffer. */
                    int tmp;
                    if (fscanf(ptr, "%d", &tmp) == 1)
                        validcomm[i][j][k][l] = (tmp != 0);
                    else
                    {
                        validcomm[i][j][k][l] = false;
                        missing++;
                    }
                }
            }
        }
    }
    fclose(ptr);
    if (missing)
    {
        printf("Error: %s is missing %ld values\n", file_name, missing);
        exit(1);
    }
}

void read_crosstalk(double ****crosstalk, int graph_number)
{
    int i, j, k, l;
    FILE *ptr;
    char arg[16];
    char file_name[300];

    sprintf(arg, "%d", graph_number);
    strcpy(file_name, "OpticalData_Routing/Graphs-XY-Crux/crosstalk/appGraph");
    strcat(file_name, arg);
    strcat(file_name, "_crosstalk.txt");
    printf("%s\n", file_name);
    ptr = open_or_die(file_name);

    long missing = 0;
    for (i = 0; i < Gr.rows*Gr.colums; i++)
    {
        for (j = 0; j < Gr.rows*Gr.colums; j++)
        {
            for (k = 0; k < Gr.rows*Gr.colums; k++)
            {
                for (l = 0; l < Gr.rows*Gr.colums; l++)
                {
                    if (fscanf(ptr, "%lf", &crosstalk[i][j][k][l]) != 1)
                    {
                        crosstalk[i][j][k][l] = 0.0;
                        missing++;
                    }
                }
            }
        }
    }
    fclose(ptr);
    if (missing)
    {
        printf("Error: %s is missing %ld values\n", file_name, missing);
        exit(1);
    }
}


/*
 * Worst-case SNR over the mapped edges (mapped_edges[i] == 1), checking every
 * direction that carries traffic. Outputs describe the worst-case link.
 * If no mapped link sees any crosstalk, *SNR = 9999 and *srcTask = *dstTask = -1
 * (improvement() relies on that to know there is nothing to improve).
 */
void evaluateSNR(unsigned short *mapping, short *mapped_edges, double **powerlossmatrix, bool ****validcomm, double ****crosstalk, double *SNR, int *srcTask, int *dstTask, double *Ploss, double *Crosstalk/*, struct crosstalkEdge*/)
{
    double snrWC = 9999;
    int tiles = Gr.rows*Gr.colums;

    *SNR = 9999;
    *srcTask = -1;
    *dstTask = -1;
    *Ploss = 0;
    *Crosstalk = 0;

    unsigned short *inv_map = new unsigned short[Gr.nodes];
    // up to two directions per edge can act as noise sources
    crosstalkEdge *Tasklist = new struct crosstalkEdge[2*Gr.edges];
    double crosstalkVar, powerloss = 0;

    for (int i = 0; i < Gr.nodes; i++)
        inv_map[i] = (unsigned short)(-1);

    for (int i = 0; i < tiles; i++)
    {
        if (mapping[i] != (unsigned short)(-1) && mapping[i] < Gr.nodes)
            inv_map[mapping[i]] = i;
    }

    for (int i = 0; i < Gr.edges; i++)
    {
        if (mapped_edges[i] != 1)
            continue;

        int a = edges[i].source;
        int b = edges[i].destination;
        if (inv_map[a] == (unsigned short)(-1) || inv_map[b] == (unsigned short)(-1))
            continue;

        int ab, ba;
        task_directions(a, b, &ab, &ba);

        for (int d = 0; d < 2; d++)
        {
            if ((d == 0 && !ab) || (d == 1 && !ba)) continue;
            int ref_task_src = (d == 0) ? a : b;
            int ref_task_dst = (d == 0) ? b : a;
            int src_tile = inv_map[ref_task_src];
            int dst_tile = inv_map[ref_task_dst];

            //initialization of noise list
            for (int j = 0; j < 2*Gr.edges; j++)
            {
                Tasklist[j].src_noise_task = -1;
                Tasklist[j].dst_noise_task = -1;
                Tasklist[j].crosstalk = -1;
            }
            int task_noise_count = -1;

            powerloss = powerlossmatrix[src_tile][dst_tile];

            //search for edges that create noise
            for (int j = 0; j < Gr.edges; j++)
            {
                if (i == j || mapped_edges[j] != 1) //different edges
                    continue;
                int na = edges[j].source;
                int nb = edges[j].destination;
                if (inv_map[na] == (unsigned short)(-1) || inv_map[nb] == (unsigned short)(-1))
                    continue;

                int nab, nba;
                task_directions(na, nb, &nab, &nba);
                for (int dj = 0; dj < 2; dj++)
                {
                    if ((dj == 0 && !nab) || (dj == 1 && !nba)) continue;
                    int noise_task_src = (dj == 0) ? na : nb;
                    int noise_task_dst = (dj == 0) ? nb : na;
                    int noise_src_tile = inv_map[noise_task_src];
                    int noise_dst_tile = inv_map[noise_task_dst];

                    if (validcomm[src_tile][dst_tile][noise_src_tile][noise_dst_tile] == 1 && src_tile != noise_src_tile && dst_tile != noise_dst_tile)
                    {
                        crosstalkVar = crosstalk[src_tile][dst_tile][noise_src_tile][noise_dst_tile];
                        // 0 = no crosstalk, -1 = not applicable: neither is noise
                        if (crosstalkVar != 0 && crosstalkVar != -1)
                        {
                            task_noise_count++;
                            Tasklist[task_noise_count].src_noise_task = noise_task_src;
                            Tasklist[task_noise_count].dst_noise_task = noise_task_dst;
                            Tasklist[task_noise_count].crosstalk = crosstalkVar;
                        }
                    }
                }
            }

            //sum the crosstalk of noise sources that can be active together
            crosstalkVar = 0;
            if (task_noise_count > -1)
            {
                sort_Tasklist(Tasklist, task_noise_count+1);
                crosstalkVar = Tasklist[0].crosstalk;

                for (int task_i = 1; task_i < task_noise_count+1; task_i++)
                {
                    if (Tasklist[task_i].src_noise_task == -1 || Tasklist[task_i].dst_noise_task == -1)
                        continue;

                    int src_tile_i = inv_map[Tasklist[task_i].src_noise_task];
                    int dst_tile_i = inv_map[Tasklist[task_i].dst_noise_task];

                    // keep task_i only if it can run together with every kept stronger source
                    bool remove = false;
                    for (int task_j = 0; task_j < task_i && !remove; task_j++)
                    {
                        if (Tasklist[task_j].src_noise_task == -1 || Tasklist[task_j].dst_noise_task == -1)
                            continue;
                        int src_tile_j = inv_map[Tasklist[task_j].src_noise_task];
                        int dst_tile_j = inv_map[Tasklist[task_j].dst_noise_task];

                        if (validcomm[src_tile_i][dst_tile_i][src_tile_j][dst_tile_j] == 0)
                            remove = true;
                    }

                    if (remove)
                    {
                        Tasklist[task_i].src_noise_task = -1;
                        Tasklist[task_i].dst_noise_task = -1;
                        Tasklist[task_i].crosstalk = -1;
                    }
                    else
                    {
                        // added once, after checking it against all kept sources
                        crosstalkVar = sumDB(crosstalkVar, Tasklist[task_i].crosstalk);
                    }
                }
            }

            // no crosstalk on this link: SNR is the "no noise" value, move on
            // to the next link instead of returning from the function
            double snr = calcSNR(powerloss, crosstalkVar);
            if (snrWC > snr)
            {
                snrWC = snr;
                *SNR = snr;
                *srcTask = ref_task_src;
                *dstTask = ref_task_dst;
                *Ploss = powerloss;
                *Crosstalk = crosstalkVar;
            }
        }
    }
    delete[] inv_map;
    delete[] Tasklist;
}



void sort_Tasklist(crosstalkEdge *Tasklist, int n)
{
    int i, j;
    crosstalkEdge temp;
    for (i = 0; i < n-1; i++)
    {
        for (j = 0; j < n-i-1; j++)
        {
            if (Tasklist[j].crosstalk < Tasklist[j+1].crosstalk)
            {
                temp = Tasklist[j];
                Tasklist[j] = Tasklist[j+1];
                Tasklist[j+1] = temp;
            }
        }
    }
}

double calcSNR(double signal_attenuation, double noise_attenuation)
{
    if (noise_attenuation == 0)
    {
        return 9999;
    }
    return (signal_attenuation-noise_attenuation);
}

double sumDB(double a, double b)
{
    return valToDb(dbToVal(a) + dbToVal(b));
}

double dbToVal(double db)
{
    return pow(10, (db*0.1));
}

double valToDb(double val)
{
    return 10*log10(val);
}

/*double evaluateSNRforEdge(unsigned short *mapping, unsigned short mapedCore, unsigned short unMapedCore, double **powerlossmatrix, bool ****validcomm, double ****crosstalk, double *SNR, int *srcTask, int *dstTask, double *Ploss, double *Crosstalk, struct crosstalkEdge *CTtask)
{  
     
    double snrWC = 9999;
    unsigned short *inv_map = new unsigned short[Gr.nodes];
    
    crosstalkEdge *Tasklist = new struct crosstalkEdge [Gr.nodes];
    
    for(int i = 0;i<Gr.rows*Gr.colums;i++)
    {
        if (mapping[i] == -1)
          inv_map[mapping[i]] = -1;
        else
          inv_map[mapping[i]] = i;
    } 
        
        //initialization of noise list
        for(int j=0; j<Gr.nodes; j++){
        	Tasklist[j].src_noise_task = -1;
        	Tasklist[j].dst_noise_task = -1;
        	Tasklist[j].crosstalk = -1;
        }
        int task_noise_count = -1;
        
        int src_tile = mapedCore;
        int dst_tile = unMapedCore;
        double powerloss = powerlossmatrix[src_tile][dst_tile];       
        //seach for edges creates noise
       
        for(int j = 0; j<Gr.rows*Gr.cols; j++)
        {
          if(mapping[j] != -1 && j != mapedCore)
          {
		int noise_src_core = j;
    		int noise_src_task = inv_map[j];
    		//get neighbours tasks of noise_src_task
    		short int *neighTasks = new short int[Gr.nodes]; 
    		for(int i=0; i < Gr.nodes; i++){
    			neighTasks[i] = 0;
    		}
                for(int i = noise_src_task; i < Gr.nodes; i++){
                	neighTasks[i] = G[i][noise_src_task];
                }
                for(int i=0; i<Gr.nodes; i++)
                {
                	if (neighTasks[i] != 0 && inv_map[ neighTasks[i] ] != -1){
                		int noise_dst_core = inv_map[ neighTasks[i] ];
                		 if (validcomm[src_tile][dst_tile][noise_src_core][noise_dst_core] == 1)
		                 {
		                      double crosstalkVar = crosstalk[src_tile][dst_tile][noise_src_tile][noise_dst_tile];

		                      if(crosstalkVar == -1)
		                      {
		                                    printf("error in NoC Architecture");
		                      }
		                      if(crosstalkVar != 0)
		                      { 
		                                  task_noise_count++;
		                                  Tasklist[task_noise_count].src_noise_task = noise_task_src;
						  Tasklist[task_noise_count].dst_noise_task = noise_task_dst;
						  Tasklist[task_noise_count].crosstalk = crosstalkVar;
		                      }
		                  }
                	}
                
                }
        //search the crosstalk among the already identified edges
        double crosstalkVar = 0;
        if(task_noise_count > -1)
        {
             sort_Tasklist(Tasklist, task_noise_count+1 );
             crosstalkVar = Tasklist[0].crosstalk;
                     
             for (int task_i=1; task_i < task_noise_count+1; task_i++)
             {
                   if (Tasklist[task_i].src_noise_task != -1 && Tasklist[task_i].dst_noise_task != -1)
                   {                            
		        int src_tile_i = inv_map[Tasklist[task_i].src_noise_task];
		        int dst_tile_i = inv_map[Tasklist[task_i].dst_noise_task];

		        bool remove = false;
		                    
		        for(int task_j = 0; task_j<task_i; task_j++ )
		        {
		             if (Tasklist[task_j].src_noise_task != -1 && Tasklist[task_j].dst_noise_task != -1)
		             {
			        int src_tile_j = inv_map[Tasklist[task_j].src_noise_task];
			        int dst_tile_j = inv_map[Tasklist[task_j].dst_noise_task];
				                
			        if (validcomm[src_tile_i][dst_tile_i][src_tile_j][dst_tile_j] == 0)
			        {
			           remove = true;
			        }
			        if (remove)
			        {
			           //Remove task_i
			           Tasklist[task_i].src_noise_task = -1;
        		           Tasklist[task_i].dst_noise_task = -1;
        			   Tasklist[task_i].crosstalk = -1;
				   //task_i --;//?? we are not deleting the task but we are assigning the '-1'
			        }
			        else
			        {
			           crosstalkVar = sumDB(crosstalkVar, Tasklist[task_i].crosstalk);
			        }
		              }
		        }
		     }
               }
          }
          double snr = calcSNR(powerloss, crosstalkVar);
    	  if (snrWC > snr)
	  {
	       snrWC = snr;
	       *SNR = snr; 
	       *srcTask = ref_task_src; 
	       *dstTask = ref_task_dst; 
	       *Ploss =  powerloss;
	       *Crosstalk = crosstalkVar;
	       int k=0;
	       for (int i=0; i<task_noise_count+1; i++){
	       	if (Tasklist[i].src_noise_task != -1 && Tasklist[i].dst_noise_task != -1 && Tasklist[i].crosstalk != -1){
	       	  CTtask[k].src_noise_task = Tasklist[i].src_noise_task;
	       	  CTtask[k].dst_noise_task = Tasklist[i].dst_noise_task;
	       	  CTtask[k].crosstalk = Tasklist[i].crosstalk;
	       	  k++;
	       	}
	       }
	       
	  }       
        
  return snr;
}
*/


