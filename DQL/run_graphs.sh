#!/bin/bash
# Deep Q-learning (Double DQN) for every routing heuristic, then one Excel file.
#
# For each heuristic it rewrites the data folder in optical.c (and optical.h, if
# the path lives there), recompiles, trains (choice 3) and runs inference (choice 4)
# on every graph. optical.c / optical.h are restored to their original content at the end.
# Then it writes dql.xlsx with one sheet per heuristic (FINAL_<heuristic>) and a Summary sheet.
#
# Usage: ./run_graphs.sh
# Settings (pass as environment variables, e.g.  EPISODES=3000 ./run_graphs.sh):
#   EPISODES  training episodes per graph (default 5000)
#   FRESH     1 = delete saved weights before training (default), 0 = continue training them
#   GRAPHS    space-separated graph numbers, overrides the list below (e.g. GRAPHS="1 2 3")
#   SKIP_RUN  1 = do not run anything, only rebuild the Excel file from the existing folders
#   OUTPUT    Excel file name (default dql.xlsx)
#   KEEP_LOGS 1 = keep the training logs; by default they are deleted once the Excel file is written
#   DQL_NSTEP / DQL_BATCH / DQL_NEW_PER_UPDATE / DQL_EVAL_EVERY / QL_SEARCH_SECONDS
#             passed straight to the program (see ./a.out with no arguments)
# Inference output: FINAL_dql_<heuristic>/graph_<N>.txt
# Training output:  train_logs/FINAL_dql_<heuristic>/graph_<N>.txt   (read for the training time,
#                   then deleted after the Excel file is written, unless KEEP_LOGS=1)
# Results of an earlier run (FINAL_dql_* and their training logs) are moved to
# old_results_dql_<date>/ before a new run starts, so they are never mixed.
# Afterwards: ./comparison_creator.sh 1|2|3   (DQL vs heuristic / Q-learning / Deep SARSA)

# The whole script is one { ... } block, so bash reads all of it before running anything:
# editing or replacing this file while it runs cannot break the run.
{
EPISODES="${EPISODES:-500}"
FRESH="${FRESH:-1}"
SKIP_RUN="${SKIP_RUN:-0}"
OUTPUT="${OUTPUT:-dql.xlsx}"

# Data folders (inside OpticalData_Routing/) and matching output folder suffixes
HEURISTICS=("Graphs-OddEven" "Graphs-NegativeFirst" "Graphs-WestFirst" "Graphs-XY-Crux" "Graphs-XY-OR")
OUTPUT_SUFFIX=("oddeven" "negfirst" "westfirst" "xy_crux" "xy_or")

# Array of graph numbers
graphs=(1 2 3 4 5 6 7 8 12 13 14 18 19 20 21 22 23 40 41 50 51 52 64 100 101 102 103 104 105 106 107 108 112 117 42 62 110 113 118)  # <-- modify as needed
if [ -n "$GRAPHS" ]; then read -r -a graphs <<< "$GRAPHS"; fi

if [ "$SKIP_RUN" != "1" ]; then
    # Keep earlier results aside instead of mixing them with the new ones
    OLD=()
    for s in "${OUTPUT_SUFFIX[@]}"; do
        [ -d "FINAL_dql_$s" ] && OLD+=("FINAL_dql_$s")
    done
    if [ ${#OLD[@]} -gt 0 ]; then
        DEST="old_results_dql_$(date +%Y%m%d_%H%M%S)"
        mkdir -p "$DEST/train_logs"
        for d in "${OLD[@]}"; do
            mv "$d" "$DEST/"
            [ -d "train_logs/$d" ] && mv "train_logs/$d" "$DEST/train_logs/"
        done
        echo "Earlier results moved to $DEST/"
    fi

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
        g++ -O2 -pthread predictiveOptical.cpp graph.c optical.c qlearning.cpp deepql.cpp -lm -o a.out

        # Check if compilation succeeded
        if [ $? -ne 0 ]; then
            echo "Compilation failed"
            exit 1
        fi

        # Weight files carry the data folder in their name
        TAG=$(echo "OpticalData_Routing/$FOLDER" | sed -E 's#[^A-Za-z0-9_-]+#_#g; s#_+$##')
        OUTPUT_DIR="FINAL_dql_${OUTPUT_SUFFIX[$i]}"
        mkdir -p "$OUTPUT_DIR" "train_logs/$OUTPUT_DIR"

        # Run for each graph number
        for graph_number in "${graphs[@]}"; do
            echo "Running Deep Q-learning for graph_number=$graph_number ($FOLDER)"

            if [ "$FRESH" = "1" ]; then
                rm -f "results/dql_ploss_${TAG}_Graph${graph_number}.txt"
            fi

            # Output file per graph; training log kept separately
            outfile="$OUTPUT_DIR/graph_${graph_number}.txt"
            trainlog="train_logs/$OUTPUT_DIR/graph_${graph_number}.txt"
            { time ./a.out "$graph_number" 3 "$EPISODES"; } > "$trainlog" 2>&1
            echo "Training log saved to $trainlog"
            # Run and capture both stdout + stderr (including time)
            { time ./a.out "$graph_number" 4; } > "$outfile" 2>&1

            echo "Saved output to $outfile"
            echo "-----------------------------"
        done
    done

    restore
    trap - EXIT
    echo "All heuristics done."
fi

# ------------------------------------------------------------------ Excel
# Temporary Python script (removed however the script ends)
PY_SCRIPT=$(mktemp /tmp/dqlxlsxXXXX.py)
trap 'rm -f "$PY_SCRIPT"' EXIT

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import openpyxl
from openpyxl.styles import Alignment, Font, Border, Side, PatternFill
from openpyxl.comments import Comment
from openpyxl.utils import get_column_letter as L

output = sys.argv[1]

HEURISTICS = ["negfirst", "oddeven", "westfirst", "xy_or", "xy_crux"]
NAMES = {"negfirst": "Negative-First", "oddeven": "Odd-Even", "westfirst": "West-First",
         "xy_or": "XY-OR", "xy_crux": "XY-Crux"}
NUM = r'([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)'


def natural_sort_key(s):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r'(\d+)', s)]


def seconds(line):
    m = re.search(r'(\d+)m([\d.,]+)s', line)
    return int(m.group(1)) * 60 + float(m.group(2).replace(',', '.')) if m else None


def read(path):
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            return f.read()
    except OSError:
        return None


def times(content):
    t = {}
    for line in content.split('\n'):
        l = line.strip()
        for k in ("real", "user", "sys"):
            if l.startswith(k) and seconds(l) is not None:
                t[k] = round(seconds(l), 3)
    return t


def cpu(t):
    if "user" not in t and "sys" not in t:
        return None
    return round(t.get("user", 0.0) + t.get("sys", 0.0), 3)


def parse_infer(path):
    c = read(path)
    if not c:
        return None
    pw = re.search(r'Best Worst-Case Power Loss:\s*' + NUM, c)
    if not pw or float(pw.group(1)) == 0:
        return None
    cons = re.search(r'construction \(before any refinement\):\s*' + NUM, c)
    src = re.search(r'best from (.*?)\)\.\s*$', c, re.MULTILINE)
    grid = re.search(r'Mapping:\s*\n(.*?)\n\s*(?:real|\n)', c, re.DOTALL)
    t = times(c)
    return {"pl": float(pw.group(1)),
            "cons": float(cons.group(1)) if cons else None,
            "src": src.group(1).strip() if src else None,
            "real": t.get("real"), "user": t.get("user"), "sys": t.get("sys"), "cpu": cpu(t),
            "grid": grid.group(1).strip("\n") if grid else ""}


def tasks_of(file_name):
    m = re.search(r'(\d+)', file_name)
    if not m:
        return None
    c = read(os.path.join("App", f"Graph{m.group(1)}.txt"))
    try:
        return int(c.split()[0]) if c else None
    except ValueError:
        return None


data, skipped = {}, []
for h in HEURISTICS:
    folder = "FINAL_dql_" + h
    if not os.path.isdir(folder):
        continue
    rows = {}
    for f in os.listdir(folder):
        if not f.endswith(".txt"):
            continue
        r = parse_infer(os.path.join(folder, f))
        if r is None:
            skipped.append(os.path.join(folder, f))
            continue
        tc = read(os.path.join("train_logs", folder, f))
        r["train"] = cpu(times(tc)) if tc else None
        rows[f] = r
    if rows:
        data[h] = rows
if skipped:
    print(f"Ignored {len(skipped)} file(s) without a complete result:")
    for p in sorted(skipped, key=natural_sort_key):
        print("  " + p)
if not data:
    print("❌ No results found in FINAL_dql_<heuristic>/ folders.")
    sys.exit(1)

COLS = [  # (header, width)
    ("File", 15), ("Tasks", 7), ("PowerLoss", 11), ("Construction PL", 13), ("Best from", 26),
    ("Real(s)", 9), ("User(s)", 9), ("Sys(s)", 8), ("CPU Time(s)", 11),
    ("Training CPU(s)", 11), ("Total CPU(s)", 11), ("Mapping Grid", 46),
]
C = {name: i + 1 for i, (name, _) in enumerate(COLS)}
col = lambda name: L(C[name])
HEAD_FONT = Font(name="Cambria", size=11, bold=True)
THIN = Side(style="thin")
BORDER = Border(left=THIN, right=THIN, top=THIN, bottom=THIN)
TOP_LEFT = Alignment(vertical="top", horizontal="left")
HEAD_ALIGN = Alignment(vertical="top", horizontal="left", wrapText=True)
GRID_ALIGN = Alignment(wrapText=True, vertical="top", horizontal="left")
GRID_FONT = Font(name="Courier New", size=10)
HEAD_FILL = PatternFill("solid", fgColor="DCE9F7")

wb = openpyxl.Workbook()
wb.remove(wb.active)
sheet_info = []
for h in HEURISTICS:
    if h not in data:
        continue
    title = "FINAL_" + h
    ws = wb.create_sheet(title)
    for name, width in COLS:
        cell = ws.cell(row=1, column=C[name], value=name)
        cell.font, cell.border, cell.alignment, cell.fill = HEAD_FONT, BORDER, HEAD_ALIGN, HEAD_FILL
        ws.column_dimensions[col(name)].width = width
    ws.row_dimensions[1].height = 32
    ws.freeze_panes = "B2"
    ws[f"{col('Construction PL')}1"].comment = Comment(
        "Best mapping built by the Deep Q-learning agent itself, over all start tiles, before refinement and search.",
        "run_graphs.sh")
    ws[f"{col('CPU Time(s)')}1"].comment = Comment("User + sys time of the inference run (./a.out <graph> 4).",
                                                    "run_graphs.sh")
    ws[f"{col('Training CPU(s)')}1"].comment = Comment(
        "User + sys time of the training run (train_logs/). Empty if no training log was found.", "run_graphs.sh")
    files = sorted(data[h], key=natural_sort_key)
    for i, f in enumerate(files):
        n, r = i + 2, data[h][f]
        total = round(r["cpu"] + r["train"], 3) if r["cpu"] is not None and r["train"] is not None else None
        vals = {"File": f, "Tasks": tasks_of(f), "PowerLoss": r["pl"], "Construction PL": r["cons"],
                "Best from": r["src"], "Real(s)": r["real"], "User(s)": r["user"], "Sys(s)": r["sys"],
                "CPU Time(s)": r["cpu"], "Training CPU(s)": r["train"], "Total CPU(s)": total,
                "Mapping Grid": r["grid"]}
        for name, _ in COLS:
            cell = ws.cell(row=n, column=C[name], value=vals[name])
            if name == "Mapping Grid":
                cell.alignment, cell.font = GRID_ALIGN, GRID_FONT
            else:
                cell.alignment = TOP_LEFT
        ws.row_dimensions[n].height = (r["grid"].count("\n") + 1) * 15 + 5 if r["grid"] else 15
    sheet_info.append((h, title, len(files) + 1))
    print(f"  {title}: {len(files)} graphs")

ss = wb.create_sheet("Summary")
S_COLS = [("Routing", 15), ("Sheet", 16), ("Graphs", 8), ("Mean PowerLoss", 12), ("Mean Construction PL", 13),
          ("Final came from DQL agent", 13), ("Improved by perturbation search", 14),
          ("Total inference CPU(s)", 12), ("Total training CPU(s)", 12), ("Total CPU(s)", 12)]
for c, (name, width) in enumerate(S_COLS, start=1):
    cell = ss.cell(row=1, column=c, value=name)
    cell.font, cell.border, cell.alignment, cell.fill = HEAD_FONT, BORDER, HEAD_ALIGN, HEAD_FILL
    ss.column_dimensions[L(c)].width = width
ss.row_dimensions[1].height = 48
for i, (h, title, last) in enumerate(sheet_info):
    n = i + 2
    rng = lambda name: f"'{title}'!{col(name)}2:{col(name)}{last}"
    vals = [NAMES[h], title, f'=COUNT({rng("PowerLoss")})',
            f'=IFERROR(AVERAGE({rng("PowerLoss")}),"")', f'=IFERROR(AVERAGE({rng("Construction PL")}),"")',
            f'=COUNTIF({rng("Best from")},"Deep Q-learning*")', f'=COUNTIF({rng("Best from")},"*perturbation*")',
            f'=SUM({rng("CPU Time(s)")})', f'=SUM({rng("Training CPU(s)")})', f'=SUM({rng("Total CPU(s)")})']
    for c, v in enumerate(vals, start=1):
        cell = ss.cell(row=n, column=c, value=v)
        cell.alignment = TOP_LEFT
        if c >= 4 and c not in (6, 7):
            cell.number_format = "0.000"
tot = len(sheet_info) + 2
ss.cell(row=tot, column=1, value="All").font = Font(bold=True)
for c in (3, 6, 7, 8, 9, 10):
    cell = ss.cell(row=tot, column=c, value=f"=SUM({L(c)}2:{L(c)}{tot - 1})")
    cell.font = Font(bold=True)
    if c >= 8:
        cell.number_format = "0.000"
ss.cell(row=tot + 2, column=1,
        value="Power loss values are negative: closer to 0 dB is better. CPU Time(s) is the inference run only; "
              "Training CPU(s) the training run; Total CPU(s) both.").font = Font(italic=True, size=10)

wb.calculation.fullCalcOnLoad = True   # Excel / LibreOffice compute the formulas on opening
wb.save(output)
print(f"✅ Excel generated: {output} with {len(sheet_info)} routing sheet(s) and a Summary sheet.")
EOF

python3 "$PY_SCRIPT" "$OUTPUT"
PY_STATUS=$?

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

exit
}