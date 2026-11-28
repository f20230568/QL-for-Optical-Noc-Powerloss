#run this: sh run.sh

#compilation
g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c -lm

#execution
 time ./a.out 6 2 
