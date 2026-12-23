#!/bin/bash
#
# Runs linear Q-learning AND Deep SARSA on every graph and routing heuristic
# (run_graphs.sh with METHOD=both), then builds comparison.xlsx comparing the two,
# and both against the standard heuristic in heuristic.xlsx (if present).
#
# Usage:  ./both_run.sh                 (or: bash both_run.sh)
#
# Settings (environment variables):
#   EPISODES=5000            training episodes per graph
#   GRAPHS="1 2 3"           graph numbers (default: the list in run_graphs.sh)
#   SKIP_RUN=1               do not run anything, only rebuild comparison.xlsx from the
#                            existing FINAL_<h>/, FINAL_dsarsa_<h>/ and train_logs/ folders
#   BASELINE=heuristic.xlsx  standard-heuristic results (sheets FINAL_<h>, columns File/PowerLoss/CPU Time(s))
#   OUTPUT=comparison.xlsx
#   QL_SEARCH_SECONDS, DS_NSTEP, QL_SEED are passed through to the program.
#
# Before running, existing FINAL_* and train_logs folders are moved to old_results_<date>/
# so results of different runs are never mixed.
#
# comparison.xlsx, one sheet per routing heuristic (one row per graph):
#   final worst-case power loss of both methods, ratio DS/QL and which is closer to 0 dB;
#   each agent's own best construction before any refinement (shows what the agent itself
#   contributes), and where the final mapping came from (agent, greedy, + perturbation search);
#   inference, training and total CPU time with ratios; heuristic power loss / CPU and
#   both methods' ratios to it; both mapping grids.
# Summary sheet: counts, geometric-mean ratios and CPU totals per routing heuristic (formulas).

# The whole script is one { ... } block, so bash reads all of it before running anything:
# editing or replacing this file while it runs cannot break the run.
{
set -e

SKIP_RUN="${SKIP_RUN:-0}"
BASELINE="${BASELINE:-heuristic.xlsx}"
OUTPUT="${OUTPUT:-comparison.xlsx}"

if [ "$SKIP_RUN" != "1" ]; then
    if [ ! -f run_graphs.sh ]; then
        echo "run_graphs.sh not found in this folder"
        exit 1
    fi
    OLD=$(ls -d FINAL_* train_logs 2>/dev/null || true)
    if [ -n "$OLD" ]; then
        BACKUP="old_results_$(date +%Y%m%d_%H%M%S)"
        mkdir -p "$BACKUP"
        # shellcheck disable=SC2086
        mv $OLD "$BACKUP"/
        echo "Previous result folders moved to $BACKUP/"
    fi
    METHOD=both bash run_graphs.sh
fi

# Create a temporary Python script (removed however the script ends)
PY_SCRIPT=$(mktemp /tmp/compareXXXX.py)
trap 'rm -f "$PY_SCRIPT"' EXIT

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import openpyxl
from openpyxl.styles import Alignment, Font, Border, Side, PatternFill
from openpyxl.comments import Comment
from openpyxl.utils import get_column_letter as L

baseline_path, output = sys.argv[1], sys.argv[2]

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


def cpu_time(content):
    t = {}
    for line in content.split('\n'):
        l = line.strip()
        for k in ("real", "user", "sys"):
            if l.startswith(k) and seconds(l) is not None:
                t[k] = seconds(l)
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
    return {"pl": float(pw.group(1)),
            "cons": float(cons.group(1)) if cons else None,
            "src": src.group(1).strip() if src else None,
            "cpu": cpu_time(c),
            "grid": grid.group(1).strip("\n") if grid else ""}


def parse_train(path):
    c = read(path)
    return cpu_time(c) if c else None


def tasks_of(file_name):
    m = re.search(r'(\d+)', file_name)
    if not m:
        return None
    c = read(os.path.join("App", f"Graph{m.group(1)}.txt"))
    try:
        return int(c.split()[0]) if c else None
    except ValueError:
        return None


def baseline_lookup(path):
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
data = {}
skipped = []
for h in HEURISTICS:
    rows = {}
    for method, folder in (("ql", "FINAL_" + h), ("ds", "FINAL_dsarsa_" + h)):
        if not os.path.isdir(folder):
            continue
        for f in os.listdir(folder):
            if not f.endswith(".txt"):
                continue
            r = parse_infer(os.path.join(folder, f))
            if r is None:
                skipped.append(os.path.join(folder, f))
                continue
            r["train_cpu"] = parse_train(os.path.join("train_logs", folder, f))
            rows.setdefault(f, {})[method] = r
    if rows:
        data[h] = rows
if skipped:
    print(f"Ignored {len(skipped)} file(s) without a complete result:")
    for p in sorted(skipped, key=natural_sort_key):
        print("  " + p)
if not data:
    print("❌ No results found in FINAL_<heuristic>/ or FINAL_dsarsa_<heuristic>/ folders.")
    sys.exit(1)

base = baseline_lookup(baseline_path)
if base is None:
    print(f"⚠️  {baseline_path} not found: heuristic columns will be empty.")
    base = {}

# ------------------------------------------------------------------ layout
COLS = [  # (header, width, group)
    ("File", 15, "id"), ("Tasks", 7, "id"),
    ("QL PowerLoss", 13, "final"), ("DSARSA PowerLoss", 15, "final"),
    ("PL Ratio (DSARSA/QL)", 14, "final"), ("Closer to 0 dB", 13, "final"),
    ("QL construction PL", 14, "cons"), ("DSARSA construction PL", 15, "cons"),
    ("Construction Ratio (DSARSA/QL)", 15, "cons"), ("Construction closer to 0 dB", 14, "cons"),
    ("QL best from", 22, "cons"), ("DSARSA best from", 22, "cons"),
    ("QL inference CPU(s)", 12, "cpu"), ("DSARSA inference CPU(s)", 13, "cpu"),
    ("Inference CPU Ratio (DSARSA/QL)", 15, "cpu"),
    ("QL training CPU(s)", 12, "cpu"), ("DSARSA training CPU(s)", 13, "cpu"),
    ("Training CPU Ratio (DSARSA/QL)", 15, "cpu"),
    ("QL total CPU(s)", 11, "cpu"), ("DSARSA total CPU(s)", 12, "cpu"),
    ("Total CPU Ratio (DSARSA/QL)", 14, "cpu"),
    ("Heuristic PowerLoss", 13, "heur"), ("Heuristic CPU(s)", 11, "heur"),
    ("PL Ratio (QL/Heuristic)", 13, "heur"), ("PL Ratio (DSARSA/Heuristic)", 14, "heur"),
    ("CPU Ratio (QL/Heuristic)", 13, "heur"), ("CPU Ratio (DSARSA/Heuristic)", 14, "heur"),
    ("QL Mapping Grid", 46, "grid"), ("DSARSA Mapping Grid", 46, "grid"),
]
C = {name: i + 1 for i, (name, _, _) in enumerate(COLS)}
col = lambda name: L(C[name])
FILLS = {"final": "DCE9F7", "cons": "E6F4EA", "cpu": "FFF2CC", "heur": "FCE4D6",
         "id": "FFFFFF", "grid": "FFFFFF"}

HEAD_FONT = Font(name="Cambria", size=11, bold=True)
THIN = Side(style="thin")
BORDER = Border(left=THIN, right=THIN, top=THIN, bottom=THIN)
TOP_LEFT = Alignment(vertical="top", horizontal="left")
HEAD_ALIGN = Alignment(vertical="top", horizontal="left", wrapText=True)
GRID_ALIGN = Alignment(wrapText=True, vertical="top", horizontal="left")
GRID_FONT = Font(name="Courier New", size=10)


def ratio(n, a, b):
    """a/b as a formula, empty when either is missing or b is 0."""
    A, B = f"{col(a)}{n}", f"{col(b)}{n}"
    return f'=IF(OR({A}="",{B}="",{B}=0),"",{A}/{B})'


def winner(n, ql, ds):
    Q, D = f"{col(ql)}{n}", f"{col(ds)}{n}"
    return (f'=IF(OR({Q}="",{D}=""),"",IF(ABS({D})<ABS({Q})-0.000001,"Deep SARSA",'
            f'IF(ABS({D})>ABS({Q})+0.000001,"Q-learning","Tie")))')


wb = openpyxl.Workbook()
wb.remove(wb.active)
sheet_info = []

for h in HEURISTICS:
    if h not in data:
        continue
    title = NAMES[h]
    ws = wb.create_sheet(title)
    for name, width, group in COLS:
        cell = ws.cell(row=1, column=C[name], value=name)
        cell.font = HEAD_FONT
        cell.border = BORDER
        cell.alignment = HEAD_ALIGN
        cell.fill = PatternFill("solid", fgColor=FILLS[group])
        ws.column_dimensions[col(name)].width = width
    ws.row_dimensions[1].height = 48
    ws.freeze_panes = "C2"
    ws[f"{col('QL construction PL')}1"].comment = Comment(
        "Best mapping built by the agent itself, over all start tiles, before refinement and search.", "both_run.sh")
    ws[f"{col('QL best from')}1"].comment = Comment(
        "Where the final mapping came from: the agent's construction or the greedy one, and whether the "
        "perturbation search improved it.", "both_run.sh")
    ws[f"{col('QL training CPU(s)')}1"].comment = Comment(
        "User + sys time of the training run (train_logs/). Empty if no training log was found.", "both_run.sh")
    ws[f"{col('Heuristic PowerLoss')}1"].comment = Comment(
        f"From {os.path.basename(baseline_path)}, sheet FINAL_{h}, matched by File.", "both_run.sh")

    lookup = base.get("FINAL_" + h, {})
    files = sorted(data[h], key=natural_sort_key)
    for i, f in enumerate(files):
        n = i + 2
        q, d = data[h][f].get("ql"), data[h][f].get("ds")
        put = lambda name, v: ws.cell(row=n, column=C[name], value=v)
        put("File", f)
        put("Tasks", tasks_of(f))
        if q:
            put("QL PowerLoss", q["pl"]); put("QL construction PL", q["cons"]); put("QL best from", q["src"])
            put("QL inference CPU(s)", q["cpu"]); put("QL training CPU(s)", q["train_cpu"])
            put("QL Mapping Grid", q["grid"])
            if q["cpu"] is not None and q["train_cpu"] is not None:
                put("QL total CPU(s)", f"={col('QL inference CPU(s)')}{n}+{col('QL training CPU(s)')}{n}")
        if d:
            put("DSARSA PowerLoss", d["pl"]); put("DSARSA construction PL", d["cons"]); put("DSARSA best from", d["src"])
            put("DSARSA inference CPU(s)", d["cpu"]); put("DSARSA training CPU(s)", d["train_cpu"])
            put("DSARSA Mapping Grid", d["grid"])
            if d["cpu"] is not None and d["train_cpu"] is not None:
                put("DSARSA total CPU(s)", f"={col('DSARSA inference CPU(s)')}{n}+{col('DSARSA training CPU(s)')}{n}")
        if q and d:
            put("PL Ratio (DSARSA/QL)", ratio(n, "DSARSA PowerLoss", "QL PowerLoss"))
            put("Closer to 0 dB", winner(n, "QL PowerLoss", "DSARSA PowerLoss"))
            put("Construction Ratio (DSARSA/QL)", ratio(n, "DSARSA construction PL", "QL construction PL"))
            put("Construction closer to 0 dB", winner(n, "QL construction PL", "DSARSA construction PL"))
            put("Inference CPU Ratio (DSARSA/QL)", ratio(n, "DSARSA inference CPU(s)", "QL inference CPU(s)"))
            put("Training CPU Ratio (DSARSA/QL)", ratio(n, "DSARSA training CPU(s)", "QL training CPU(s)"))
            put("Total CPU Ratio (DSARSA/QL)", ratio(n, "DSARSA total CPU(s)", "QL total CPU(s)"))
        if f in lookup:
            hpl, hcpu = lookup[f]
            put("Heuristic PowerLoss", hpl)
            put("Heuristic CPU(s)", hcpu)
            if q:
                put("PL Ratio (QL/Heuristic)", ratio(n, "QL PowerLoss", "Heuristic PowerLoss"))
                put("CPU Ratio (QL/Heuristic)", ratio(n, "QL inference CPU(s)", "Heuristic CPU(s)"))
            if d:
                put("PL Ratio (DSARSA/Heuristic)", ratio(n, "DSARSA PowerLoss", "Heuristic PowerLoss"))
                put("CPU Ratio (DSARSA/Heuristic)", ratio(n, "DSARSA inference CPU(s)", "Heuristic CPU(s)"))
        for name, _, group in COLS:
            cell = ws.cell(row=n, column=C[name])
            if group == "grid":
                cell.alignment = GRID_ALIGN
                cell.font = GRID_FONT
            else:
                cell.alignment = TOP_LEFT
            if "Ratio" in name:
                cell.number_format = "0.000"
        lines = max((str(x["grid"]).count("\n") + 1) for x in (q, d) if x and x["grid"]) if (q and q["grid"]) or (d and d["grid"]) else 1
        ws.row_dimensions[n].height = lines * 15 + 5
    sheet_info.append((title, len(files) + 1))
    print(f"  {title}: {len(files)} graphs "
          f"({sum(1 for f in files if 'ql' in data[h][f])} Q-learning, {sum(1 for f in files if 'ds' in data[h][f])} Deep SARSA, "
          f"{sum(1 for f in files if f in lookup)} with heuristic result)")

# ------------------------------------------------------------------ summary
ss = wb.create_sheet("Summary", 0)
S_COLS = [
    ("Routing", 15), ("Graphs with both", 10),
    ("Final: DSARSA closer to 0 dB", 13), ("Final: Tie", 8), ("Final: QL closer to 0 dB", 12),
    ("Geo-mean PL Ratio (DSARSA/QL)", 14),
    ("Construction: DSARSA closer", 13), ("Construction: Tie", 11), ("Construction: QL closer", 13),
    ("Geo-mean Construction Ratio (DSARSA/QL)", 15),
    ("QL final came from QL agent", 13), ("DSARSA final came from DSARSA agent", 15),
    ("Total QL inference CPU(s)", 12), ("Total DSARSA inference CPU(s)", 13), ("Inference CPU Ratio (DSARSA/QL)", 13),
    ("Total QL training CPU(s)", 12), ("Total DSARSA training CPU(s)", 13), ("Training CPU Ratio (DSARSA/QL)", 13),
    ("Graphs with heuristic", 11),
    ("QL closer than heuristic", 11), ("QL tie heuristic", 9), ("QL worse than heuristic", 11),
    ("DSARSA closer than heuristic", 12), ("DSARSA tie heuristic", 10), ("DSARSA worse than heuristic", 12),
    ("Geo-mean PL Ratio (QL/Heuristic)", 13), ("Geo-mean PL Ratio (DSARSA/Heuristic)", 14),
]
for c, (name, width) in enumerate(S_COLS, start=1):
    cell = ss.cell(row=1, column=c, value=name)
    cell.font = HEAD_FONT
    cell.border = BORDER
    cell.alignment = HEAD_ALIGN
    ss.column_dimensions[L(c)].width = width
ss.row_dimensions[1].height = 62
ss.freeze_panes = "B2"

for i, (title, last) in enumerate(sheet_info):
    n = i + 2
    rng = lambda name: f"'{title}'!{col(name)}2:{col(name)}{last}"
    vals = [
        title,
        f'=COUNTIF({rng("Closer to 0 dB")},"?*")',
        f'=COUNTIF({rng("Closer to 0 dB")},"Deep SARSA")', f'=COUNTIF({rng("Closer to 0 dB")},"Tie")',
        f'=COUNTIF({rng("Closer to 0 dB")},"Q-learning")',
        f'=IFERROR(GEOMEAN({rng("PL Ratio (DSARSA/QL)")}),"")',
        f'=COUNTIF({rng("Construction closer to 0 dB")},"Deep SARSA")',
        f'=COUNTIF({rng("Construction closer to 0 dB")},"Tie")',
        f'=COUNTIF({rng("Construction closer to 0 dB")},"Q-learning")',
        f'=IFERROR(GEOMEAN({rng("Construction Ratio (DSARSA/QL)")}),"")',
        f'=COUNTIF({rng("QL best from")},"Q-learning*")',
        f'=COUNTIF({rng("DSARSA best from")},"Deep SARSA*")',
        f'=SUM({rng("QL inference CPU(s)")})', f'=SUM({rng("DSARSA inference CPU(s)")})',
        f'=IF(M{n}=0,"",N{n}/M{n})',
        f'=SUM({rng("QL training CPU(s)")})', f'=SUM({rng("DSARSA training CPU(s)")})',
        f'=IF(P{n}=0,"",Q{n}/P{n})',
        f'=COUNT({rng("Heuristic PowerLoss")})',
        f'=COUNTIF({rng("PL Ratio (QL/Heuristic)")},"<1")', f'=COUNTIF({rng("PL Ratio (QL/Heuristic)")},1)',
        f'=COUNTIF({rng("PL Ratio (QL/Heuristic)")},">1")',
        f'=COUNTIF({rng("PL Ratio (DSARSA/Heuristic)")},"<1")', f'=COUNTIF({rng("PL Ratio (DSARSA/Heuristic)")},1)',
        f'=COUNTIF({rng("PL Ratio (DSARSA/Heuristic)")},">1")',
        f'=IFERROR(GEOMEAN({rng("PL Ratio (QL/Heuristic)")}),"")',
        f'=IFERROR(GEOMEAN({rng("PL Ratio (DSARSA/Heuristic)")}),"")',
    ]
    for c, v in enumerate(vals, start=1):
        cell = ss.cell(row=n, column=c, value=v)
        cell.alignment = TOP_LEFT
        if "Ratio" in S_COLS[c - 1][0]:
            cell.number_format = "0.000"
        elif "CPU" in S_COLS[c - 1][0]:
            cell.number_format = "0.000"

tot = len(sheet_info) + 2
if sheet_info:
    ss.cell(row=tot, column=1, value="All").font = Font(bold=True)
    for c in range(2, len(S_COLS) + 1):
        name = S_COLS[c - 1][0]
        if "Geo-mean" in name:
            continue
        if name == "Inference CPU Ratio (DSARSA/QL)":
            v = f'=IF(M{tot}=0,"",N{tot}/M{tot})'
        elif name == "Training CPU Ratio (DSARSA/QL)":
            v = f'=IF(P{tot}=0,"",Q{tot}/P{tot})'
        else:
            v = f"=SUM({L(c)}2:{L(c)}{tot - 1})"
        cell = ss.cell(row=tot, column=c, value=v)
        cell.font = Font(bold=True)
        if "Ratio" in name or "CPU" in name:
            cell.number_format = "0.000"

notes = [
    "Power loss values are negative: a ratio below 1 means the numerator is closer to 0 dB (better). A CPU ratio below 1 means the numerator is faster.",
    "Final = the mapping each method reports after refinement and perturbation search. Construction = the best mapping the agent itself built, before any refinement.",
    "If Final differs much more than Construction, the gain comes from the shared search, not from the agent. "
    "'Final came from agent' counts graphs whose final mapping started from the agent's construction rather than the greedy one.",
    "Inference CPU = time ./a.out <graph> 4 or 6. Training CPU = the training run (train_logs/). Totals use the graphs each sheet lists.",
]
for k, t in enumerate(notes):
    ss.cell(row=tot + 2 + k, column=1, value=t).font = Font(italic=True, size=10)

wb.calculation.fullCalcOnLoad = True   # Excel / LibreOffice compute the formulas on opening
wb.save(output)
print(f"✅ Excel generated: {output} with a Summary sheet and {len(sheet_info)} routing sheet(s).")
EOF

python3 "$PY_SCRIPT" "$BASELINE" "$OUTPUT"

exit
}
