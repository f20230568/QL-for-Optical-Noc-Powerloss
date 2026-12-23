#!/bin/bash
# Runs the DP composite heuristic (predictiveOptical.cpp + graph.c + optical.c)
# for every routing heuristic, one after another, and writes results to its
# own folder.
#
# Keep these DP files in their own folder (e.g. DP/ next to the Q-learning
# code): they share file names with the Q-learning sources. App/ and
# OpticalData_Routing/ are looked up in this folder first, then in the parent
# folder, so nothing needs copying. Set DATA_ROOT to point elsewhere.
#
# Unlike the Q-learning run.sh, nothing is rewritten or recompiled per
# heuristic: the program is built once and told which power-loss file to read
# through PLOSS_FILE. The file for each graph is found anywhere under the
# heuristic's data folder (OpticalData_Routing/<folder>/.../appGraph<N>_loss.txt).
#
# Usage: bash run_dp.sh [threads]
#   MODE=1 Compo, 2 PDPCompo (default), 3 PCompo, 4 DPCompo, e.g. MODE=1 bash run_dp.sh
#   Each mode writes to its own folders: FINAL_DP_<routing> for PDPCompo,
#   FINAL_DP_<routing>_compo / _pcompo / _dpcompo for the others.
#   All four modes:  for m in 1 2 3 4; do MODE=$m bash run_dp.sh; done

# Data folders (inside OpticalData_Routing/) and matching output folders.
# Output folders are separate from the Q-learning FINAL_* folders so neither
# run overwrites the other.
HEURISTICS=("Graphs-OddEven" "Graphs-NegativeFirst" "Graphs-WestFirst" "Graphs-XY-Crux" "Graphs-XY-OR")
OUTPUT_DIRS=("FINAL_DP_oddeven" "FINAL_DP_negfirst" "FINAL_DP_westfirst" "FINAL_DP_xy_crux" "FINAL_DP_xy_or")

# Array of graph numbers
graphs=(1 2 3 4 5 6 7 8 12 13 14 18 19 20 21 22 23 40 41 50 51 52 64 100 101 102 103 104 105 106 107 108 112 117 42 62 110 113 118)  # <-- modify as needed

MODE="${MODE:-2}"
case "$MODE" in
    1) MODE_TAG="_compo" ;;
    2) MODE_TAG="" ;;          # PDPCompo keeps the plain folder names
    3) MODE_TAG="_pcompo" ;;
    4) MODE_TAG="_dpcompo" ;;
    *) echo "MODE must be 1, 2, 3 or 4"; exit 1 ;;
esac
THREADS="$1"     # optional; empty = all hardware threads

# Where App/ and OpticalData_Routing/ are
if [ -z "$DATA_ROOT" ]; then
    if [ -d "OpticalData_Routing" ]; then DATA_ROOT="."
    elif [ -d "../OpticalData_Routing" ]; then DATA_ROOT=".."
    else
        echo "OpticalData_Routing/ not found here or in the parent folder (set DATA_ROOT)"
        exit 1
    fi
fi
GRAPH_DIR="$DATA_ROOT/App"
if [ ! -d "$GRAPH_DIR" ]; then
    echo "$GRAPH_DIR not found"
    exit 1
fi
echo "Data: $DATA_ROOT/OpticalData_Routing, graphs: $GRAPH_DIR"

# Compile once
echo "Compiling predictiveOptical.cpp graph.c optical.c..."
if ! g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c -lm -o dp.out; then
    echo "Compilation failed"
    exit 1
fi

# Find the power-loss file for graph $2 under folder $1. If there is more than
# one, prefer a path containing /powerloss/.
find_loss_file() {
    local matches
    mapfile -t matches < <(find "$1" -type f -name "appGraph${2}_loss.txt" 2>/dev/null | sort)
    if [ ${#matches[@]} -eq 0 ]; then
        return 1
    fi
    if [ ${#matches[@]} -gt 1 ]; then
        for m in "${matches[@]}"; do
            case "$m" in */powerloss/*) echo "$m"; return 0 ;; esac
        done
    fi
    echo "${matches[0]}"
}

failed=()
declare -A missing_count

for i in "${!HEURISTICS[@]}"; do
    FOLDER="${HEURISTICS[$i]}"
    OUTPUT_DIR="${OUTPUT_DIRS[$i]}${MODE_TAG}"
    DATA_DIR="$DATA_ROOT/OpticalData_Routing/$FOLDER"

    echo "============================================="
    echo "Heuristic: $FOLDER  ->  $OUTPUT_DIR"
    echo "============================================="

    if [ ! -d "$DATA_DIR" ]; then
        echo "Folder $DATA_DIR not found - skipping"
        continue
    fi

    mkdir -p "$OUTPUT_DIR/results"

    for graph_number in "${graphs[@]}"; do
        loss_file=$(find_loss_file "$DATA_DIR" "$graph_number")
        if [ -z "$loss_file" ]; then
            echo "Graph $graph_number: no appGraph${graph_number}_loss.txt under $DATA_DIR - skipping"
            missing_count[$FOLDER]=$(( ${missing_count[$FOLDER]:-0} + 1 ))
            continue
        fi

        echo "Running for graph_number=$graph_number ($FOLDER)"
        outfile="$OUTPUT_DIR/graph_${graph_number}.txt"

        # Run and capture both stdout + stderr (including time)
        { time env PLOSS_FILE="$loss_file" GRAPH_DIR="$GRAPH_DIR" RESULTS_DIR="$OUTPUT_DIR/results" \
              ./dp.out "$graph_number" "$MODE" $THREADS; } > "$outfile" 2>&1
        status=$?

        if [ $status -ne 0 ]; then
            echo "FAILED (exit $status) - see $outfile"
            failed+=("$FOLDER/graph_$graph_number")
        else
            grep -m1 "Best Worst-Case Power Loss" "$outfile"
            echo "Saved output to $outfile"
        fi
        echo "-----------------------------"
    done
done

echo "All heuristics done."
for FOLDER in "${HEURISTICS[@]}"; do
    if [ -n "${missing_count[$FOLDER]}" ]; then
        echo "$FOLDER: ${missing_count[$FOLDER]} graph(s) skipped, no power-loss file"
    fi
done
if [ ${#failed[@]} -gt 0 ]; then
    echo "Failed (${#failed[@]}): ${failed[*]}"
fi
