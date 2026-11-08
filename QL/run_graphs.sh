#!/bin/bash
# Runs training + inference for every routing heuristic, one after another.
# For each heuristic it rewrites the data folder in optical.c (and optical.h,
# if the path lives there), recompiles, and writes results to its own folder.
# optical.c / optical.h are restored to their original content at the end.

# Data folders (inside OpticalData_Routing/) and matching output folders
HEURISTICS=("Graphs-OddEven" "Graphs-NegativeFirst" "Graphs-WestFirst" "Graphs-XY-Crux" "Graphs-XY-OR")
OUTPUT_DIRS=("FINAL_oddeven" "FINAL_negfirst" "FINAL_westfirst" "FINAL_xy_crux" "FINAL_xy_or")

# Array of graph numbers
graphs=(1 2 3 4 5 6 7 8 12 13 14 18 19 20 21 22 23 40 41 50 51 52 64 100 101 102 103 104 105 106 107 108 112 117 42 62 110 113 118)  # <-- modify as needed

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
    OUTPUT_DIR="${OUTPUT_DIRS[$i]}"

    echo "============================================="
    echo "Heuristic: $FOLDER  ->  $OUTPUT_DIR"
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
    g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c qlearning.cpp -lm -o a.out

    # Check if compilation succeeded
    if [ $? -ne 0 ]; then
        echo "Compilation failed"
        exit 1
    fi

    # Create output directory
    mkdir -p "$OUTPUT_DIR"

    # Run for each graph number
    for graph_number in "${graphs[@]}"; do
        echo "Running for graph_number=$graph_number ($FOLDER)"

        # Output file per graph
        outfile="$OUTPUT_DIR/graph_${graph_number}.txt"
        { time ./a.out "$graph_number" 3 5000; }
        # Run and capture both stdout + stderr (including time)
        { time ./a.out "$graph_number" 4; } > "$outfile" 2>&1

        echo "Saved output to $outfile"
        echo "-----------------------------"
    done
done

echo "All heuristics done."
