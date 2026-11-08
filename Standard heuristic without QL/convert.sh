#!/bin/bash

set -e

# Folders to process
FOLDERS=(
    "FINAL_negfirst"
    "FINAL_oddeven"
    "FINAL_westfirst"
    "FINAL_xy_or"
    "FINAL_xy_crux"
)

OUTPUT="ql_original.xlsx"

# Create a temporary Python script
PY_SCRIPT=$(mktemp /tmp/parserXXXX.py)

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import pandas as pd
from openpyxl.styles import Alignment, Font

output = sys.argv[1]
folders = sys.argv[2:]

NUM = r'[-+]?(?:\d+\.?\d*|\.\d+)(?:[eE][-+]?\d+)?'
FINAL_MARK = re.compile(r'^\*+\s*Final mapping\s*\*+$')
COST_LINE = re.compile(r'^Mapping Cost \(powerloss\)=\s*(' + NUM + r')\s*$')
TIME_LINE = re.compile(r'^(real|user|sys)\s+(\d+)m(\d+(?:[.,]\d+)?)s$')
GRID_ROW = re.compile(r'^\d+(?:\s+\d+)*$')


def natural_sort_key(s):
    """ Helper to sort strings containing numbers in 'human' order (1, 2, 10 instead of 1, 10, 2) """
    return [int(text) if text.isdigit() else text.lower() for text in re.split(r'(\d+)', s)]


def parse_file(path):
    """
    Expected format (standard heuristic, power-loss mode):

        ************** Final mapping ****************
        <grid: rows of integers, same count per row>
        Mapping Cost (powerloss)= <value>
        ...
        real    0m0.003s
        user    0m0.000s
        sys     0m0.003s

    Returns None (graph ignored) if any part is missing or malformed.
    """
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            lines = [l.strip() for l in f.read().splitlines()]
    except OSError:
        return None

    # 1. Last "Final mapping" marker
    marks = [i for i, l in enumerate(lines) if FINAL_MARK.match(l)]
    if not marks:
        return None
    i = marks[-1] + 1

    # 2. Grid rows right after the marker
    grid = []
    while i < len(lines) and GRID_ROW.match(lines[i]):
        grid.append(lines[i].split())
        i += 1
    if not grid or len({len(r) for r in grid}) != 1:
        return None
    cells = [int(v) for r in grid for v in r]
    # every tile holds a different task (no empty tile marker 65535)
    if len(set(cells)) != len(cells) or max(cells) >= len(cells):
        return None

    # 3. Power loss of the final mapping: the line right after the grid
    if i >= len(lines):
        return None
    m = COST_LINE.match(lines[i])
    if not m:
        return None
    power = float(m.group(1))

    # 4. Timing after the final mapping (all three required)
    times = {}
    for l in lines[i + 1:]:
        t = TIME_LINE.match(l)
        if t:
            times[t.group(1)] = int(t.group(2)) * 60 + float(t.group(3).replace(',', '.'))
    if not all(k in times for k in ("real", "user", "sys")):
        return None

    # Grid as aligned text (tabs do not line up inside an Excel cell)
    width = max(len(v) for r in grid for v in r)
    mapping_text = "\n".join(" ".join(v.rjust(width) for v in r) for r in grid)

    return {
        "File": os.path.basename(path),
        "PowerLoss": power,
        "SNR": None,
        "Real(s)": round(times["real"], 3),
        "User(s)": round(times["user"], 3),
        "Sys(s)": round(times["sys"], 3),
        "CPU Time(s)": round(times["user"] + times["sys"], 3),
        "Mapping Grid": mapping_text
    }


all_data = {}
skipped = []

for folder in folders:
    if not os.path.isdir(folder):
        continue

    # Sort files naturally so graph_2.txt comes before graph_10.txt
    files = [f for f in os.listdir(folder) if f.endswith(".txt")]
    files.sort(key=natural_sort_key)

    rows = []
    for file in files:
        full_path = os.path.join(folder, file)
        data = parse_file(full_path)
        if data:
            rows.append(data)
        else:
            skipped.append(full_path)

    if rows:
        cols = ["File", "PowerLoss", "SNR", "Real(s)", "User(s)", "Sys(s)", "CPU Time(s)", "Mapping Grid"]
        all_data[folder] = pd.DataFrame(rows)[cols]

if skipped:
    print(f"Ignored {len(skipped)} file(s) not in the expected format:")
    for p in skipped:
        print("  " + p)

if all_data:
    with pd.ExcelWriter(output, engine='openpyxl') as writer:
        for sheet_name, df in all_data.items():
            df.to_excel(writer, sheet_name=sheet_name, index=False)
            worksheet = writer.sheets[sheet_name]

            headers = [cell.value for cell in worksheet[1]]
            map_col_idx = headers.index("Mapping Grid") + 1

            for col in worksheet.columns:
                max_width = 10
                header_cell = col[0]
                column_letter = header_cell.column_letter
                is_map_col = (header_cell.column == map_col_idx)

                for cell in col:
                    if cell.value is not None:
                        lines = str(cell.value).split('\n')
                        line_max = max(len(l) for l in lines)
                        if line_max > max_width:
                            max_width = line_max

                        cell.alignment = Alignment(vertical='top', horizontal='left')

                        if is_map_col and cell.row > 1:
                            cell.alignment = Alignment(wrapText=True, vertical='top', horizontal='left')
                            cell.font = Font(name='Courier New', size=10)

                final_width = max_width + (2 if is_map_col else 4)
                worksheet.column_dimensions[column_letter].width = min(final_width, 120)

            for row_idx in range(2, worksheet.max_row + 1):
                cell_value = worksheet.cell(row=row_idx, column=map_col_idx).value
                if cell_value:
                    num_lines = str(cell_value).count('\n') + 1
                    worksheet.row_dimensions[row_idx].height = (num_lines * 15) + 5

    print(f"✅ Excel generated: {output} with {len(all_data)} naturally ordered sheets.")
else:
    print("❌ No valid data found.")
EOF

# Run the python script
python3 "$PY_SCRIPT" "$OUTPUT" "${FOLDERS[@]}"

# Clean up
rm "$PY_SCRIPT"