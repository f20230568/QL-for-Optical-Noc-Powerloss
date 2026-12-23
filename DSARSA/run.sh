#run this: sh run.sh

#compilation (linear Q-learning + Deep SARSA)
g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c qlearning.cpp deepsarsa.cpp -lm

#Pick the routing heuristic's data folder (default: OpticalData_Routing/Graphs-OddEven).
#Weights and results are stored per folder, so each heuristic is trained separately.
#export OPTICAL_DATA_DIR=OpticalData_Routing/Graphs-OddEven

#Optional: seed (default 12345), time budget in seconds for the perturbation
#search at the end of inference (default 10, 0 = no limit), and n of n-step
#Deep SARSA (default 3).
#export QL_SEED=12345
#export QL_SEARCH_SECONDS=10
#export DS_NSTEP=3
#Best-snapshot selection while training (both agents): every N episodes the greedy
#policy is evaluated from every start router and the best weights are kept (0 = off).
#export QL_EVAL_EVERY=250
#export DS_EVAL_EVERY=250

#Linear Q-learning TRAINING (choice 3), optional 3rd arg = episodes (default tiles*10)
#Weights -> results/qweights_ploss_<datadir-tag>_Graph40.txt (re-running resumes training)
 time ./a.out 40 3 5000

#Linear Q-learning INFERENCE (choice 4)
#Optional 3rd arg = local-refinement swap limit (default 4*tiles, 0 = no refinement)
#Optional 4th arg = perturbation kicks (default 64*tiles, 0 = off)
 time ./a.out 40 4

#Deep SARSA TRAINING (choice 5), optional 3rd arg = episodes (default tiles*10)
#Weights -> results/dsarsa_ploss_<datadir-tag>_Graph40.txt (re-running resumes training)
 time ./a.out 40 5 5000

#Deep SARSA INFERENCE (choice 6), same optional arguments as choice 4
 time ./a.out 40 6

#All graphs and all five routing heuristics: bash run_graphs.sh
#(set METHOD=ql, dsarsa or both inside it or in the environment)

#To skip QL and run DSARSA then get sheet
# 1) run only Deep SARSA (compiles, then trains + runs every graph and routing heuristic)
METHOD=dsarsa bash run_graphs.sh

# 2) build comparison.xlsx (Deep SARSA vs Q-learning vs heuristic) without rerunning anything
SKIP_RUN=1 sh both_run.sh
