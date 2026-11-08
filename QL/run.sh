#run this: sh run.sh

#compilation (now includes qlearning.cpp)
g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c qlearning.cpp -lm

#execution - original SNR-aware (choice 2)
time ./a.out 40 2

#execution - Q-learning TRAINING (choice 3)
# Trains Q-weights and saves to results/qweights_Graph40.txt
# Optional 3rd arg = number of training episodes (default: total_tiles * 5)
 time ./a.out 40 3 500

#execution - Q-learning INFERENCE (choice 4) -- FAST
# Uses learned Q-weights instead of expensive prediction lookahead
# Optional 3rd arg = number of threads
 time ./a.out 40 4

#For all graphs, run both run_graphs.sh and run_graphs_original.sh
