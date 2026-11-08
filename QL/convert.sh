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

OUTPUT="ql.xlsx"

# Create a temporary Python script
PY_SCRIPT=$(mktemp /tmp/parserXXXX.py)

cat << 'EOF' > $PY_SCRIPT
import os
import re
import pandas as pd
from openpyxl.styles import Alignment, Font

folders = [
    "FINAL_negfirst",
    "FINAL_oddeven",
    "FINAL_westfirst",
    "FINAL_xy_or",
    "FINAL_xy_crux"
]

def natural_sort_key(s):
    """ Helper to sort strings containing numbers in 'human' order (1, 2, 10 instead of 1, 10, 2) """
    return [int(text) if text.isdigit() else text.lower() for text in re.split(r'(\d+)', s)]

def parse_time_to_seconds(line):
    """Converts 0m2.558s format to 2.558 float"""
    m = re.search(r'(\d+)m([\d.]+)s', line)
    if not m:
        return 0.0
    return int(m.group(1)) * 60 + float(m.group(2))

def parse_file(path):
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            content = f.read()
    except:
        return None

    # 1. Regex for Power Loss and SNR
    power_match = re.search(r'Best Worst-Case Power Loss:\s*([-+]?\d*\.\d+|\d+)', content)
    snr_match = re.search(r'SNR at this Power Loss:\s*([-+]?\d*\.\d+|\d+)', content)
    
    if not power_match or not snr_match:
        return None

    power = float(power_match.group(1))
    snr = float(snr_match.group(1))

    # VALIDATION: Skip placeholder values or failed runs
    if power == 0 or snr == 100 or "Weights not found" in content:
        return None

    # 2. Capture Mapping Grid: everything between "Mapping:" and "real"
    mapping_content = ""
    map_block_match = re.search(r'Mapping:\s*\n(.*?)\nreal', content, re.DOTALL)
    if map_block_match:
        mapping_content = map_block_match.group(1).strip()
    else:
        map_block_match = re.search(r'Mapping:\s*\n(.*?)\n\s*\n', content, re.DOTALL)
        if map_block_match:
            mapping_content = map_block_match.group(1).strip()

    # 3. Parse Timing Metrics
    real_val = user_val = sys_val = 0.0
    for line in content.split('\n'):
        l = line.strip()
        if l.startswith("real"): real_val = parse_time_to_seconds(l)
        elif l.startswith("user"): user_val = parse_time_to_seconds(l)
        elif l.startswith("sys"): sys_val = parse_time_to_seconds(l)

    cpu_time = user_val + sys_val

    return {
        "File": os.path.basename(path),
        "PowerLoss": power,
        "SNR": snr,
        "Real(s)": real_val,
        "User(s)": user_val,
        "Sys(s)": sys_val,
        "CPU Time(s)": cpu_time,
        "Mapping Grid": mapping_content
    }

all_data = {}

for folder in folders:
    if not os.path.isdir(folder):
        continue

    # Sort files naturally so Graph2.txt comes before Graph10.txt
    files = [f for f in os.listdir(folder) if f.endswith(".txt")]
    files.sort(key=natural_sort_key)

    rows = []
    for file in files:
        full_path = os.path.join(folder, file)
        data = parse_file(full_path)
        if data:
            rows.append(data)

    if rows:
        df = pd.DataFrame(rows)
        cols = ["File", "PowerLoss", "SNR", "Real(s)", "User(s)", "Sys(s)", "CPU Time(s)", "Mapping Grid"]
        existing_cols = [c for c in cols if c in df.columns]
        all_data[folder] = df[existing_cols]

if all_data:
    with pd.ExcelWriter("ql.xlsx", engine='openpyxl') as writer:
        for sheet_name, df in all_data.items():
            df.to_excel(writer, sheet_name=sheet_name, index=False)
            worksheet = writer.sheets[sheet_name]
            
            headers = [cell.value for cell in worksheet[1]]
            map_col_idx = None
            if "Mapping Grid" in headers:
                map_col_idx = headers.index("Mapping Grid") + 1

            for col in worksheet.columns:
                max_width = 10
                header_cell = col[0]
                column_letter = header_cell.column_letter
                current_col_idx = header_cell.column
                is_map_col = (current_col_idx == map_col_idx)

                for cell in col:
                    if cell.value:
                        val_str = str(cell.value)
                        lines = val_str.split('\n')
                        line_max = max(len(l) for l in lines)
                        if line_max > max_width:
                            max_width = line_max
                        
                        cell.alignment = Alignment(vertical='top', horizontal='left')
                        
                        if is_map_col and cell.row > 1:
                            cell.alignment = Alignment(wrapText=True, vertical='top', horizontal='left')
                            cell.font = Font(name='Courier New', size=10)
                
                final_width = max_width + 4
                if is_map_col:
                    final_width = max_width + 2
                worksheet.column_dimensions[column_letter].width = min(final_width, 120)

            for row_idx in range(2, worksheet.max_row + 1):
                if map_col_idx:
                    cell_value = worksheet.cell(row=row_idx, column=map_col_idx).value
                    if cell_value:
                        num_lines = str(cell_value).count('\n') + 1
                        worksheet.row_dimensions[row_idx].height = (num_lines * 15) + 5

    print(f"✅ Excel generated: ql.xlsx with {len(all_data)} naturally ordered sheets.")
else:
    print("❌ No valid data found.")
EOF

# Run the python script
python3 $PY_SCRIPT

# Clean up
rm $PY_SCRIPT