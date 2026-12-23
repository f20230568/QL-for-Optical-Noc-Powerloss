#!/bin/bash
# Runs training + inference for every routing heuristic, one after another.
# For each heuristic it rewrites the data folder in optical.c (and optical.h,
# if the path lives there), recompiles, and writes results to its own folder.
# optical.c / optical.h are restored to their original content at the end.
#
# Usage: bash run_graphs.sh
# Settings (edit below, or pass as environment variables):
#   METHOD   ql      linear Q-learning (choices 3/4)  -> FINAL_<heuristic>/
#            dsarsa  Deep SARSA        (choices 5/6)  -> FINAL_dsarsa_<heuristic>/
#            both    runs ql, then dsarsa
#   EPISODES training episodes per graph (default 5000)
#   FRESH    1 = delete saved weights before training (default), 0 = continue training them
#   DS_NSTEP n of n-step Deep SARSA (default 3)
#   QL_EVAL_EVERY / DS_EVAL_EVERY  best-snapshot selection while training (default 250, 0 = off)
#   GRAPHS   space-separated graph numbers, overrides the list below (e.g. GRAPHS="1 2 3")
# Inference output: <output folder>/graph_<N>.txt
# Training output:  train_logs/<output folder>/graph_<N>.txt   (for the training time)
# Afterwards:  ./convert.sh                                (dsarsa results -> dsarsa.xlsx)
#              PREFIX=FINAL_ OUTPUT=ql_new.xlsx ./convert.sh (ql results   -> ql_new.xlsx)
#              or ./both_run.sh, which runs METHOD=both and compares the two

# The whole script is one { ... } block, so bash reads all of it before running anything:
# editing or replacing this file while it runs cannot break the run.
{
METHOD="${METHOD:-dsarsa}"
EPISODES="${EPISODES:-500}"
FRESH="${FRESH:-1}"

# Data folders (inside OpticalData_Routing/) and matching output folder suffixes
HEURISTICS=("Graphs-OddEven" "Graphs-NegativeFirst" "Graphs-WestFirst" "Graphs-XY-Crux" "Graphs-XY-OR")
OUTPUT_SUFFIX=("oddeven" "negfirst" "westfirst" "xy_crux" "xy_or")

# Array of graph numbers
graphs=(1 2 3 4 5 6 7 8 12 13 14 18 19 20 21 22 23 40 41 50 51 52 64 100 101 102 103 104 105 106 107 108 112 117 42 62 110 113 118)  # <-- modify as needed
if [ -n "$GRAPHS" ]; then read -r -a graphs <<< "$GRAPHS"; fi

case "$METHOD" in
    ql)     METHODS=(ql) ;;
    dsarsa) METHODS=(dsarsa) ;;
    both)   METHODS=(ql dsarsa) ;;
    *)      echo "METHOD must be ql, dsarsa or both (got '$METHOD')"; exit 1 ;;
esac

# Files that may contain the data path
PATH_FILES=(optical.c)
[ -f optical.h ] && PATH_FILES+=(optical.h)

# Back up the originals and restore them however the script ends
for f in "${PATH_FILES[@]}"; do cp "$f" "$f.bak"; done
restore() {
    for f in "${PATH_FILES[@]}"; do [ -f "$f.bak" ] && mv "$f.bak" "$f"; done
}
trap restore EXIT

# Make sure the hard-coded folder is used (no environment override)
unset OPTICAL_DATA_DIR
mkdir -p results

for i in "${!HEURISTICS[@]}"; do
    FOLDER="${HEURISTICS[$i]}"

    echo "============================================="
    echo "Heuristic: $FOLDER"
    echo "============================================="

    if [ ! -d "OpticalData_Routing/$FOLDER" ]; then
        echo "Folder OpticalData_Routing/$FOLDER not found - skipping"
        continue
    fi

    # Point optical.c (and optical.h) at this heuristic's folder
    sed -i -E "s#OpticalData_Routing/Graphs-[A-Za-z-]+#OpticalData_Routing/$FOLDER#g" "${PATH_FILES[@]}"
    if ! grep -qs "OpticalData_Routing/$FOLDER" "${PATH_FILES[@]}"; then
        echo "Could not find the data path in ${PATH_FILES[*]} - stopping"
        exit 1
    fi

    # Compile
    g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c qlearning.cpp deepsarsa.cpp -lm -o a.out

    # Check if compilation succeeded
    if [ $? -ne 0 ]; then
        echo "Compilation failed"
        exit 1
    fi

    # Weight files carry the data folder in their name
    TAG=$(echo "OpticalData_Routing/$FOLDER" | sed -E 's#[^A-Za-z0-9_-]+#_#g; s#_+$##')

    for M in "${METHODS[@]}"; do
        if [ "$M" = "ql" ]; then
            TRAIN=3; INFER=4; OUTPUT_DIR="FINAL_${OUTPUT_SUFFIX[$i]}"; WPREFIX="qweights_ploss"
        else
            TRAIN=5; INFER=6; OUTPUT_DIR="FINAL_dsarsa_${OUTPUT_SUFFIX[$i]}"; WPREFIX="dsarsa_ploss"
        fi

        # Create output directory
        mkdir -p "$OUTPUT_DIR"

        # Run for each graph number
        for graph_number in "${graphs[@]}"; do
            echo "Running $M for graph_number=$graph_number ($FOLDER)"

            if [ "$FRESH" = "1" ]; then
                rm -f "results/${WPREFIX}_${TAG}_Graph${graph_number}.txt"
            fi

            # Output file per graph; training log kept separately (convert.sh reads only the output folder)
            outfile="$OUTPUT_DIR/graph_${graph_number}.txt"
            trainlog="train_logs/$OUTPUT_DIR/graph_${graph_number}.txt"
            mkdir -p "train_logs/$OUTPUT_DIR"
            { time ./a.out "$graph_number" "$TRAIN" "$EPISODES"; } > "$trainlog" 2>&1
            echo "Training log saved to $trainlog"
            # Run and capture both stdout + stderr (including time)
            { time ./a.out "$graph_number" "$INFER"; } > "$outfile" 2>&1

            echo "Saved output to $outfile"
            echo "-----------------------------"
        done
    done
done

# Training logs are only needed for the Training CPU(s) column, which is now in the Excel file.
# Delete them once the Excel file has been written (kept if it failed, or with KEEP_LOGS=1).
if [ "$KEEP_LOGS" != "1" ] && [ -d train_logs ]; then
    if [ $PY_STATUS -eq 0 ]; then
        for s in "${OUTPUT_SUFFIX[@]}"; do
            rm -rf "train_logs/FINAL_dql_$s"
        done
        rmdir train_logs 2>/dev/null   # removed only if nothing else is in it
        echo "Training logs deleted (training times are kept in $OUTPUT)."
    else
        echo "Excel file was not written - training logs kept in train_logs/."
    fi
fi

echo "All heuristics done."

exit
}
