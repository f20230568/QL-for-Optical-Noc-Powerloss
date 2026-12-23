#!/bin/bash
# Collects the DP run outputs (written by run_dp.sh) into one Excel file,
# one sheet per routing heuristic and mode.
#
# Usage: bash convert_dp.sh            -> dp.xlsx
#        bash convert_dp.sh other.xlsx -> other.xlsx

set -e

OUTPUT="${1:-dp.xlsx}"

# Create a temporary Python script
PY_SCRIPT=$(mktemp /tmp/parserXXXX.py)

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import pandas as pd
from openpyxl.styles import Alignment, Font

OUTPUT = sys.argv[1]

# Same routing order as the Q-learning workbook; each mode found gets its own
# sheets (PDPCompo first, then Compo, PCompo, DPCompo).
routings = ["FINAL_DP_negfirst", "FINAL_DP_oddeven", "FINAL_DP_westfirst",
            "FINAL_DP_xy_or", "FINAL_DP_xy_crux"]
folders = [r + tag for tag in ["", "_compo", "_pcompo", "_dpcompo"] for r in routings]

NUM = r'([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)'

def natural_sort_key(s):
    """ Helper to sort strings containing numbers in 'human' order (1, 2, 10 instead of 1, 10, 2) """
    return [int(text) if text.isdigit() else text.lower() for text in re.split(r'(\d+)', s)]

def parse_time_to_seconds(line):
    """Converts 0m2.558s format to 2.558 float"""
    m = re.search(r'(\d+)m([\d.]+)s', line)
    if not m:
        return 0.0
    return int(m.group(1)) * 60 + float(m.group(2))

def first_float(pattern, content):
    m = re.search(pattern, content)
    return float(m.group(1)) if m else None

def parse_file(path):
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            content = f.read()
    except OSError:
        return None

    graph_match = re.search(r'graph_(\d+)\.txt$', path)
    graph = int(graph_match.group(1)) if graph_match else None

    # Timing from bash `time` (real / user / sys)
    real_val = user_val = sys_val = 0.0
    for line in content.split('\n'):
        l = line.strip()
        if l.startswith("real"): real_val = parse_time_to_seconds(l)
        elif l.startswith("user"): user_val = parse_time_to_seconds(l)
        elif l.startswith("sys"): sys_val = parse_time_to_seconds(l)

    power = first_float(r'Best Worst-Case Power Loss Found:\s*' + NUM, content)

    # Failed run: keep a row with the error so it is visible in the sheet
    if power is None:
        err = re.search(r'^Error:.*$', content, re.MULTILINE)
        return {
            "File": os.path.basename(path),
            "Graph": graph,
            "Status": err.group(0) if err else "no result (run did not finish)",
        }

    mode_match = re.search(r'^Mode:\s*(\w+)\s*\((\d+) thread', content, re.MULTILINE)
    mode = mode_match.group(1) if mode_match else ""
    threads = int(mode_match.group(2)) if mode_match else None

    info = re.search(r'Tasks:\s*(\d+), edges:\s*(\d+), routers:\s*(\d+)', content)

    evals = first_float(r'Evaluations:\s*(\d+)', content)
    hits = first_float(r'cache hits\s*(\d+)', content)
    misses = first_float(r'misses\s*(\d+)', content)

    # Mapping grid: everything between "Final Mapping (Grid):" and the closing *** line
    mapping_content = ""
    map_block = re.search(r'Final Mapping \(Grid\):\s*\n(.*?)\n\*{5,}', content, re.DOTALL)
    if map_block:
        mapping_content = map_block.group(1).strip()

    return {
        "File": os.path.basename(path),
        "Graph": graph,
        "Status": "ok",
        "Mode": mode,
        "Threads": threads,
        "Tasks": int(info.group(1)) if info else None,
        "Edges": int(info.group(2)) if info else None,
        "Routers": int(info.group(3)) if info else None,
        "PowerLoss": power,
        "Opt Time(s)": first_float(r'Optimization time:\s*' + NUM, content),
        "Evaluations": int(evals) if evals is not None else None,
        "Cache Hits": int(hits) if hits is not None else None,
        "Cache Misses": int(misses) if misses is not None else None,
        "Real(s)": real_val,
        "User(s)": user_val,
        "Sys(s)": sys_val,
        "CPU Time(s)": user_val + sys_val,
        "Mapping Grid": mapping_content
    }

cols = ["File", "Graph", "Status", "Mode", "Threads", "Tasks", "Edges", "Routers",
        "PowerLoss", "Opt Time(s)", "Evaluations", "Cache Hits", "Cache Misses",
        "Real(s)", "User(s)", "Sys(s)", "CPU Time(s)", "Mapping Grid"]

all_data = {}
summary = []

for folder in folders:
    if not os.path.isdir(folder):
        continue

    # Only the per-graph logs (the results/ subfolder is skipped)
    files = [f for f in os.listdir(folder)
             if f.endswith(".txt") and os.path.isfile(os.path.join(folder, f))]
    files.sort(key=natural_sort_key)

    rows = []
    for file in files:
        data = parse_file(os.path.join(folder, file))
        if data:
            rows.append(data)

    if rows:
        df = pd.DataFrame(rows)
        for c in cols:
            if c not in df.columns:
                df[c] = None
        df = df[cols]
        # Keep whole numbers as integers even when a failed row leaves gaps
        for c in ["Graph", "Threads", "Tasks", "Edges", "Routers", "Evaluations", "Cache Hits", "Cache Misses"]:
            df[c] = pd.to_numeric(df[c], errors='coerce').astype("Int64")
        # Drop columns that are empty for every row (e.g. cache columns in Compo mode)
        df = df.dropna(axis=1, how='all')
        all_data[folder] = df
        ok = (df["Status"] == "ok").sum()
        summary.append((folder, ok, len(df) - ok))

if all_data:
    with pd.ExcelWriter(OUTPUT, engine='openpyxl') as writer:
        for sheet_name, df in all_data.items():
            df.to_excel(writer, sheet_name=sheet_name[:31], index=False)
            worksheet = writer.sheets[sheet_name[:31]]

            headers = [cell.value for cell in worksheet[1]]
            map_col_idx = headers.index("Mapping Grid") + 1 if "Mapping Grid" in headers else None

            for col in worksheet.columns:
                max_width = 10
                header_cell = col[0]
                column_letter = header_cell.column_letter
                is_map_col = (header_cell.column == map_col_idx)

                for cell in col:
                    if cell.value is not None and cell.value != "":
                        lines = str(cell.value).split('\n')
                        line_max = max(len(l.expandtabs(4)) for l in lines)
                        if line_max > max_width:
                            max_width = line_max

                        cell.alignment = Alignment(vertical='top', horizontal='left')

                        if is_map_col and cell.row > 1:
                            cell.alignment = Alignment(wrapText=True, vertical='top', horizontal='left')
                            cell.font = Font(name='Courier New', size=10)

                final_width = max_width + (2 if is_map_col else 4)
                worksheet.column_dimensions[column_letter].width = min(final_width, 120)

            if map_col_idx:
                for row_idx in range(2, worksheet.max_row + 1):
                    cell_value = worksheet.cell(row=row_idx, column=map_col_idx).value
                    if cell_value:
                        num_lines = str(cell_value).count('\n') + 1
                        worksheet.row_dimensions[row_idx].height = (num_lines * 15) + 5

            worksheet.freeze_panes = "B2"

    print(f"✅ Excel generated: {OUTPUT} with {len(all_data)} naturally ordered sheets.")
    for folder, ok, bad in summary:
        print(f"   {folder}: {ok} ok" + (f", {bad} failed" if bad else ""))
else:
    print("❌ No valid data found (run run_dp.sh first).")
EOF

# Run the python script
python3 "$PY_SCRIPT" "$OUTPUT"

# Clean up
rm "$PY_SCRIPT"
