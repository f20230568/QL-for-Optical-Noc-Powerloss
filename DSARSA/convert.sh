#!/bin/bash
#
# Builds dsarsa.xlsx: Deep SARSA results per routing heuristic, compared with the
# standard heuristic results in heuristic.xlsx (same folder).
#
# Usage:  ./convert.sh                      (or: sh convert.sh)
#
# Deep SARSA results are read from FINAL_dsarsa_<heuristic>/graph_<N>.txt (written by
# run_graphs.sh). If none of those folders exist, the run columns of an existing
# dsarsa.xlsx are used instead, so the script can also just add / refresh the
# comparison columns of that file.
#
# Every sheet gets, next to the Deep SARSA columns:
#   PowerLoss (original), CPU Time(s) (original)          <- heuristic.xlsx, matched by File
#   PowerLoss Ratio (new/original), CPU Time Ratio (new/original)   (Excel formulas)
# A graph missing from heuristic.xlsx keeps these four cells empty.
# A Summary sheet adds per-heuristic counts, geometric-mean ratios and CPU totals.
#
# Optional overrides (environment variables):
#   PREFIX=FINAL_dsarsa_   BASELINE=heuristic.xlsx   OUTPUT=dsarsa.xlsx
#   e.g. PREFIX=FINAL_ OUTPUT=ql_new.xlsx ./convert.sh   (linear Q-learning results)
#
# CPU times are those of the inference run (time ./a.out <graph> 6); training is not included.

set -e

PREFIX="${PREFIX:-FINAL_dsarsa_}"
BASELINE="${BASELINE:-heuristic.xlsx}"
OUTPUT="${OUTPUT:-dsarsa.xlsx}"

# Create a temporary Python script (removed however the script ends)
PY_SCRIPT=$(mktemp /tmp/parserXXXX.py)
trap 'rm -f "$PY_SCRIPT"' EXIT

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import openpyxl
from openpyxl.styles import Alignment, Font, Border, Side
from openpyxl.comments import Comment
from openpyxl.utils import get_column_letter as L

prefix, baseline_path, output = sys.argv[1], sys.argv[2], sys.argv[3]

HEURISTICS = ["negfirst", "oddeven", "westfirst", "xy_or", "xy_crux"]
NAMES = {"negfirst": "Negative-First", "oddeven": "Odd-Even", "westfirst": "West-First",
         "xy_or": "XY-OR", "xy_crux": "XY-Crux"}
RUN_COLS = ["File", "PowerLoss", "SNR", "Real(s)", "User(s)", "Sys(s)", "CPU Time(s)"]
CMP_COLS = ["PowerLoss (original)", "CPU Time(s) (original)",
            "PowerLoss Ratio (new/original)", "CPU Time Ratio (new/original)"]
HEADERS = RUN_COLS + CMP_COLS + ["Mapping Grid"]
WIDTHS = {"A": 17, "B": 14, "G": 24, "H": 22, "I": 24, "J": 31, "K": 30, "L": 65}


def natural_sort_key(s):
    """ Helper to sort strings containing numbers in 'human' order (1, 2, 10 instead of 1, 10, 2) """
    return [int(text) if text.isdigit() else text.lower() for text in re.split(r'(\d+)', s)]


def parse_time_to_seconds(line):
    """Converts 0m2.558s format to 2.558 float"""
    m = re.search(r'(\d+)m([\d.,]+)s', line)
    if not m:
        return 0.0
    return int(m.group(1)) * 60 + float(m.group(2).replace(',', '.'))


NUM = r'([-+]?\d*\.?\d+(?:[eE][-+]?\d+)?)'


def parse_file(path):
    """One inference output (time ./a.out <graph> 6). None if it is not a complete result."""
    try:
        with open(path, 'r', encoding='utf-8', errors='ignore') as f:
            content = f.read()
    except OSError:
        return None

    power_match = re.search(r'Best Worst-Case Power Loss:\s*' + NUM, content)
    snr_match = re.search(r'SNR at this Power Loss:\s*' + NUM, content)
    if not power_match or not snr_match:
        return None
    power = float(power_match.group(1))
    snr = float(snr_match.group(1))
    if power == 0:
        return None

    # Mapping grid: everything between "Mapping:" and the time output (or a blank line)
    mapping_content = ""
    m = re.search(r'Mapping:\s*\n(.*?)\n\s*real', content, re.DOTALL)
    if not m:
        m = re.search(r'Mapping:\s*\n(.*?)\n\s*\n', content, re.DOTALL)
    if m:
        mapping_content = m.group(1).strip("\n")

    times = {}
    for line in content.split('\n'):
        l = line.strip()
        for k in ("real", "user", "sys"):
            if l.startswith(k):
                times[k] = parse_time_to_seconds(l)
    if "real" not in times:
        return None
    user, system = times.get("user", 0.0), times.get("sys", 0.0)

    return {"File": os.path.basename(path), "PowerLoss": power, "SNR": snr,
            "Real(s)": times["real"], "User(s)": user, "Sys(s)": system,
            "CPU Time(s)": round(user + system, 3), "Mapping Grid": mapping_content}


def rows_from_folders():
    """{sheet: [row dict]} from FINAL_<...><heuristic>/ folders, or None if none exist."""
    found = False
    data = {}
    skipped = []
    for h in HEURISTICS:
        folder = prefix + h
        if not os.path.isdir(folder):
            continue
        found = True
        files = sorted([f for f in os.listdir(folder) if f.endswith(".txt")], key=natural_sort_key)
        rows = []
        for f in files:
            r = parse_file(os.path.join(folder, f))
            if r:
                rows.append(r)
            else:
                skipped.append(os.path.join(folder, f))
        if rows:
            data["FINAL_" + h] = rows
    if skipped:
        print(f"Ignored {len(skipped)} file(s) without a complete result:")
        for p in skipped:
            print("  " + p)
    return data if found else None


def rows_from_workbook(path):
    """{sheet: [row dict]} from the run columns of an existing output workbook."""
    wb = openpyxl.load_workbook(path)
    data = {}
    for ws in wb.worksheets:
        if ws.title == "Summary":
            continue
        hdr = [c.value for c in ws[1]]
        if "File" not in hdr or "PowerLoss" not in hdr:
            continue
        idx = {h: i for i, h in enumerate(hdr)}
        rows = []
        for r in ws.iter_rows(min_row=2, values_only=True):
            if not r[idx["File"]]:
                continue
            row = {c: (r[idx[c]] if c in idx else None) for c in RUN_COLS + ["Mapping Grid"]}
            rows.append(row)
        if rows:
            data[ws.title] = rows
    return data


def baseline_lookup(path):
    """{sheet: {File: (PowerLoss, CPU Time)}} from heuristic.xlsx, or None if missing."""
    if not os.path.isfile(path):
        return None
    wb = openpyxl.load_workbook(path, data_only=True)
    out = {}
    for ws in wb.worksheets:
        hdr = [c.value for c in ws[1]]
        if "File" not in hdr or "PowerLoss" not in hdr or "CPU Time(s)" not in hdr:
            continue
        fi, pi, ci = hdr.index("File"), hdr.index("PowerLoss"), hdr.index("CPU Time(s)")
        out[ws.title] = {r[fi]: (r[pi], r[ci]) for r in ws.iter_rows(min_row=2, values_only=True) if r[fi]}
    return out


# ------------------------------------------------------------------ gather
data = rows_from_folders()
if data is not None:
    print(f"Deep SARSA results read from {prefix}<heuristic>/ folders.")
elif os.path.isfile(output):
    data = rows_from_workbook(output)
    print(f"No {prefix}<heuristic>/ folders found: using the run columns of {output}.")
else:
    data = {}
if not data:
    print(f"❌ No valid data found (no {prefix}<heuristic>/ folders and no {output}).")
    sys.exit(1)

base = baseline_lookup(baseline_path)
if base is None:
    print(f"⚠️  {baseline_path} not found: the comparison columns will be empty.")
    base = {}

# ------------------------------------------------------------------ write
HEAD_FONT = Font(name="Cambria", size=11, bold=True)
THIN = Side(style="thin")
HEAD_BORDER = Border(left=THIN, right=THIN, top=THIN, bottom=THIN)
TOP_LEFT = Alignment(vertical="top", horizontal="left")
GRID_ALIGN = Alignment(wrapText=True, vertical="top", horizontal="left")
GRID_FONT = Font(name="Courier New", size=10)

wb = openpyxl.Workbook()
wb.remove(wb.active)
order = ["FINAL_" + h for h in HEURISTICS]
sheets = [s for s in order if s in data] + [s for s in data if s not in order]
summary_info = []

for sheet in sheets:
    rows = data[sheet]
    ws = wb.create_sheet(sheet)
    for c, h in enumerate(HEADERS, start=1):
        cell = ws.cell(row=1, column=c, value=h)
        cell.font = HEAD_FONT
        cell.border = HEAD_BORDER
        cell.alignment = TOP_LEFT
    ws["H1"].comment = Comment(f"Copied from {os.path.basename(baseline_path)}, same sheet, matched by File. "
                               "Empty = graph not in that file.", "convert.sh")
    ws["K1"].comment = Comment("Empty when the graph is missing in the heuristic results or its CPU time is 0.",
                               "convert.sh")

    lookup = base.get(sheet, {})
    matched = 0
    for i, r in enumerate(rows):
        n = i + 2
        for c, h in enumerate(RUN_COLS, start=1):
            ws.cell(row=n, column=c, value=r.get(h))
        grid = r.get("Mapping Grid") or ""
        ws.cell(row=n, column=12, value=grid)
        if r["File"] in lookup:
            opl, ocpu = lookup[r["File"]]
            if opl is not None:
                ws.cell(row=n, column=8, value=opl)
                ws.cell(row=n, column=10, value=f'=IF(H{n}=0,"",B{n}/H{n})').number_format = "0.000"
            if ocpu is not None:
                ws.cell(row=n, column=9, value=ocpu)
                ws.cell(row=n, column=11, value=f'=IF(I{n}=0,"",G{n}/I{n})').number_format = "0.000"
            matched += 1
        for c in range(1, 13):
            ws.cell(row=n, column=c).alignment = GRID_ALIGN if c == 12 else TOP_LEFT
        ws.cell(row=n, column=12).font = GRID_FONT
        if grid:
            ws.row_dimensions[n].height = (str(grid).count("\n") + 1) * 15 + 5

    for col, w in WIDTHS.items():
        ws.column_dimensions[col].width = w
    summary_info.append((sheet, len(rows), matched, len(rows) + 1))
    missing = len(rows) - matched
    print(f"  {sheet}: {len(rows)} graphs, {matched} matched in {os.path.basename(baseline_path)}"
          + (f", {missing} without a heuristic result" if missing else ""))

# ------------------------------------------------------------------ summary
ss = wb.create_sheet("Summary")
sum_headers = ["Routing", "Sheet", "Graphs", "Compared",
               "Deep SARSA closer to 0 dB", "Tie", "Heuristic closer to 0 dB",
               "Geo-mean PowerLoss ratio", "Geo-mean CPU ratio",
               "Total CPU Deep SARSA (s)", "Total CPU heuristic (s)", "Total CPU ratio"]
for c, h in enumerate(sum_headers, start=1):
    cell = ss.cell(row=1, column=c, value=h)
    cell.font = HEAD_FONT
    cell.border = HEAD_BORDER
    cell.alignment = Alignment(vertical="top", horizontal="left", wrapText=True)
for i, (sheet, n_rows, matched, last) in enumerate(summary_info):
    n = i + 2
    s = f"'{sheet}'!"
    J, K, H, I, G = (f"{s}{col}2:{col}{last}" for col in "JKHIG")
    h = sheet.replace("FINAL_", "")
    vals = [NAMES.get(h, h), sheet, f"=COUNTA({s}A2:A{last})", f"=COUNT({H})",
            f'=COUNTIF({J},"<1")', f"=COUNTIF({J},1)", f'=COUNTIF({J},">1")',
            f'=IFERROR(GEOMEAN({J}),"")', f'=IFERROR(GEOMEAN({K}),"")',
            f'=SUMIF({I},"<>",{G})', f"=SUM({I})", f'=IF(K{n}=0,"",J{n}/K{n})']
    for c, v in enumerate(vals, start=1):
        cell = ss.cell(row=n, column=c, value=v)
        cell.alignment = TOP_LEFT
        if c in (8, 9, 12):
            cell.number_format = "0.000"
        elif c in (10, 11):
            cell.number_format = "0.000"
tot = len(summary_info) + 2
if summary_info:
    ss.cell(row=tot, column=1, value="All").font = Font(bold=True)
    for c in range(3, 8):
        col = L(c)
        ss.cell(row=tot, column=c, value=f"=SUM({col}2:{col}{tot - 1})").font = Font(bold=True)
    for c in (10, 11):
        col = L(c)
        cell = ss.cell(row=tot, column=c, value=f"=SUM({col}2:{col}{tot - 1})")
        cell.font = Font(bold=True)
        cell.number_format = "0.000"
    cell = ss.cell(row=tot, column=12, value=f'=IF(K{tot}=0,"",J{tot}/K{tot})')
    cell.font = Font(bold=True)
    cell.number_format = "0.000"
notes = [
    "Ratios are new / original = Deep SARSA / heuristic. PowerLoss values are negative, so a PowerLoss ratio",
    "below 1 means Deep SARSA's worst-case power loss is closer to 0 dB; a CPU ratio below 1 means Deep SARSA is faster.",
    "Counts and totals use only graphs present in both files. Total CPU ratio = total Deep SARSA / total heuristic CPU time.",
    "CPU times are inference runs only; training time is not included.",
]
for k, t in enumerate(notes):
    ss.cell(row=tot + 2 + k, column=1, value=t).font = Font(italic=True, size=10)
for c, w in zip("ABCDEFGHIJKL", [16, 18, 9, 10, 14, 7, 14, 14, 12, 14, 14, 12]):
    ss.column_dimensions[c].width = w
ss.row_dimensions[1].height = 45

wb.calculation.fullCalcOnLoad = True   # Excel / LibreOffice compute the formulas on opening
wb.save(output)
print(f"✅ Excel generated: {output} with {len(sheets)} heuristic sheet(s) and a Summary sheet.")
EOF

# Run the python script
python3 "$PY_SCRIPT" "$PREFIX" "$BASELINE" "$OUTPUT"
