#!/bin/bash
# Compares the Deep Q-learning results (dql.xlsx, made by run_graphs.sh) with one other
# method's workbook in the same folder, and writes a comparison workbook with ratios.
#
# Usage: ./comparison_creator.sh 1|2|3        (or run it without an argument and type the number)
#   1  Heuristic   heuristic.xlsx                          -> dql_vs_heuristic.xlsx
#   2  Q-learning  ql.xlsx (or ql_new.xlsx if ql.xlsx is missing) -> dql_vs_ql.xlsx
#   3  Deep SARSA  dsarsa.xlsx                             -> dql_vs_dsarsa.xlsx
# Settings (environment variables):
#   DQL_FILE    Deep Q-learning workbook (default dql.xlsx)
#   OTHER_FILE  the workbook to compare with, overrides the default file of the choice
#   OUTPUT      output file name, overrides the default above
# Every workbook needs sheets named FINAL_<heuristic> (FINAL_negfirst, FINAL_oddeven,
# FINAL_westfirst, FINAL_xy_or, FINAL_xy_crux) with the columns File, PowerLoss and
# CPU Time(s); rows are matched by File. Mapping Grid is used if present.

# The whole script is one { ... } block, so bash reads all of it before running anything.
{
CHOICE="$1"
if [ -z "$CHOICE" ]; then
    echo "Compare Deep Q-learning with:"
    echo "  1) Heuristic   (heuristic.xlsx)"
    echo "  2) Q-learning  (ql.xlsx / ql_new.xlsx)"
    echo "  3) Deep SARSA  (dsarsa.xlsx)"
    read -r -p "Enter 1, 2 or 3: " CHOICE
fi

DQL_FILE="${DQL_FILE:-dql.xlsx}"
case "$CHOICE" in
    1) NAME="Heuristic";  SHORT="Heuristic"; DEFAULT="heuristic.xlsx"; OUT="dql_vs_heuristic.xlsx" ;;
    2) NAME="Q-learning"; SHORT="QL";        DEFAULT="ql.xlsx";        OUT="dql_vs_ql.xlsx"
       [ ! -f "$DEFAULT" ] && [ -f ql_new.xlsx ] && DEFAULT="ql_new.xlsx" ;;
    3) NAME="Deep SARSA"; SHORT="DSARSA";    DEFAULT="dsarsa.xlsx";    OUT="dql_vs_dsarsa.xlsx" ;;
    *) echo "Please give 1 (Heuristic), 2 (Q-learning) or 3 (Deep SARSA) - got '$CHOICE'"; exit 1 ;;
esac
OTHER_FILE="${OTHER_FILE:-$DEFAULT}"
OUTPUT="${OUTPUT:-$OUT}"

if [ ! -f "$DQL_FILE" ]; then
    echo "❌ $DQL_FILE not found - run ./run_graphs.sh first (or SKIP_RUN=1 ./run_graphs.sh to rebuild it)."
    exit 1
fi
if [ ! -f "$OTHER_FILE" ]; then
    echo "❌ $OTHER_FILE not found in this folder (set OTHER_FILE=<file> to use another name)."
    exit 1
fi
echo "Comparing $DQL_FILE (Deep Q-learning) with $OTHER_FILE ($NAME) -> $OUTPUT"

# Temporary Python script (removed however the script ends)
PY_SCRIPT=$(mktemp /tmp/dqlcmpXXXX.py)
trap 'rm -f "$PY_SCRIPT"' EXIT

cat << 'EOF' > "$PY_SCRIPT"
import os
import re
import sys
import openpyxl
from openpyxl.styles import Alignment, Font, Border, Side, PatternFill
from openpyxl.comments import Comment
from openpyxl.utils import get_column_letter as L

dql_path, other_path, other_name, short, output = sys.argv[1:6]

HEURISTICS = ["negfirst", "oddeven", "westfirst", "xy_or", "xy_crux"]
NAMES = {"negfirst": "Negative-First", "oddeven": "Odd-Even", "westfirst": "West-First",
         "xy_or": "XY-OR", "xy_crux": "XY-Crux"}


def natural_sort_key(s):
    return [int(t) if t.isdigit() else t.lower() for t in re.split(r'(\d+)', str(s))]


def number(v):
    if v is None or v == "":
        return None
    try:
        return float(v)
    except (TypeError, ValueError):
        return None


def load(path, wanted):
    """{sheet: {file: {column: value}}} for the FINAL_<heuristic> sheets."""
    wb = openpyxl.load_workbook(path, data_only=True)
    out = {}
    for ws in wb.worksheets:
        if ws.title not in wanted:
            continue
        hdr = [c.value for c in ws[1]]
        if "File" not in hdr or "PowerLoss" not in hdr:
            print(f"⚠️  {os.path.basename(path)}: sheet {ws.title} has no File/PowerLoss column - skipped")
            continue
        rows = {}
        for r in ws.iter_rows(min_row=2, values_only=True):
            rec = {h: r[i] for i, h in enumerate(hdr) if h is not None and i < len(r)}
            f = rec.get("File")
            if f and number(rec.get("PowerLoss")) not in (None, 0.0):
                rows[str(f)] = rec
        out[ws.title] = rows
    return out


def tasks_of(file_name):
    m = re.search(r'(\d+)', file_name)
    if not m:
        return None
    try:
        with open(os.path.join("App", f"Graph{m.group(1)}.txt")) as fh:
            return int(fh.read().split()[0])
    except (OSError, ValueError, IndexError):
        return None


wanted = {"FINAL_" + h for h in HEURISTICS}
dql = load(dql_path, wanted)
oth = load(other_path, wanted)
if not dql:
    print(f"❌ No FINAL_<heuristic> sheets with results in {dql_path}.")
    sys.exit(1)
if not oth:
    print(f"❌ No FINAL_<heuristic> sheets with results in {other_path}.")
    sys.exit(1)

O = short   # column label of the other method
COLS = [  # (header, width, group)
    ("File", 15, "id"), ("Tasks", 7, "id"),
    ("DQL PowerLoss", 12, "final"), (f"{O} PowerLoss", 12, "final"),
    (f"PL Ratio (DQL/{O})", 13, "final"), ("Closer to 0 dB", 14, "final"),
    ("DQL construction PL", 13, "cons"), ("DQL best from", 26, "cons"),
    ("DQL inference CPU(s)", 12, "cpu"), (f"{O} CPU(s)", 11, "cpu"),
    (f"CPU Ratio (DQL/{O})", 13, "cpu"),
    ("DQL training CPU(s)", 12, "cpu"), ("DQL total CPU(s)", 11, "cpu"),
    (f"Total CPU Ratio (DQL total/{O})", 14, "cpu"),
    ("DQL Mapping Grid", 46, "grid"), (f"{O} Mapping Grid", 46, "grid"),
]
C = {name: i + 1 for i, (name, _, _) in enumerate(COLS)}
col = lambda name: L(C[name])
FILLS = {"final": "DCE9F7", "cons": "E6F4EA", "cpu": "FFF2CC", "id": "FFFFFF", "grid": "FFFFFF"}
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


def winner(n):
    D, X = f"{col('DQL PowerLoss')}{n}", f"{col(O + ' PowerLoss')}{n}"
    return (f'=IF(OR({D}="",{X}=""),"",IF(ABS({D})<ABS({X})-0.000001,"Deep Q-learning",'
            f'IF(ABS({D})>ABS({X})+0.000001,"{other_name}","Tie")))')


wb = openpyxl.Workbook()
wb.remove(wb.active)
sheet_info = []
for h in HEURISTICS:
    s = "FINAL_" + h
    d_rows, o_rows = dql.get(s, {}), oth.get(s, {})
    if not d_rows:
        continue
    title = NAMES[h]
    ws = wb.create_sheet(title)
    for name, width, group in COLS:
        cell = ws.cell(row=1, column=C[name], value=name)
        cell.font, cell.border, cell.alignment = HEAD_FONT, BORDER, HEAD_ALIGN
        cell.fill = PatternFill("solid", fgColor=FILLS[group])
        ws.column_dimensions[col(name)].width = width
    ws.row_dimensions[1].height = 48
    ws.freeze_panes = "C2"
    ws[f"{col(O + ' PowerLoss')}1"].comment = Comment(
        f"From {os.path.basename(other_path)}, sheet {s}, matched by File.", "comparison_creator.sh")
    ws[f"{col('DQL construction PL')}1"].comment = Comment(
        "Best mapping built by the Deep Q-learning agent itself, before refinement and search.", "comparison_creator.sh")
    ws[f"{col(f'Total CPU Ratio (DQL total/{O})')}1"].comment = Comment(
        f"DQL training + inference CPU divided by the {other_name} CPU(s) column of {os.path.basename(other_path)}.",
        "comparison_creator.sh")

    files = sorted(set(d_rows) | set(o_rows), key=natural_sort_key)
    both = 0
    for i, f in enumerate(files):
        n = i + 2
        d, o = d_rows.get(f), o_rows.get(f)
        put = lambda name, v: ws.cell(row=n, column=C[name], value=v)
        put("File", f)
        put("Tasks", (d or {}).get("Tasks") or tasks_of(f))
        if d:
            put("DQL PowerLoss", number(d.get("PowerLoss")))
            put("DQL construction PL", number(d.get("Construction PL")))
            put("DQL best from", d.get("Best from"))
            put("DQL inference CPU(s)", number(d.get("CPU Time(s)")))
            tr = number(d.get("Training CPU(s)"))
            put("DQL training CPU(s)", tr)
            if tr is not None and number(d.get("CPU Time(s)")) is not None:
                put("DQL total CPU(s)", f"={col('DQL inference CPU(s)')}{n}+{col('DQL training CPU(s)')}{n}")
            put("DQL Mapping Grid", d.get("Mapping Grid"))
        if o:
            put(f"{O} PowerLoss", number(o.get("PowerLoss")))
            put(f"{O} CPU(s)", number(o.get("CPU Time(s)")))
            put(f"{O} Mapping Grid", o.get("Mapping Grid"))
        if d and o:
            both += 1
            put(f"PL Ratio (DQL/{O})", ratio(n, "DQL PowerLoss", f"{O} PowerLoss"))
            put("Closer to 0 dB", winner(n))
            put(f"CPU Ratio (DQL/{O})", ratio(n, "DQL inference CPU(s)", f"{O} CPU(s)"))
            put(f"Total CPU Ratio (DQL total/{O})", ratio(n, "DQL total CPU(s)", f"{O} CPU(s)"))
        grids = [str(x.get("Mapping Grid")) for x in (d, o) if x and x.get("Mapping Grid")]
        for name, _, group in COLS:
            cell = ws.cell(row=n, column=C[name])
            if group == "grid":
                cell.alignment, cell.font = GRID_ALIGN, GRID_FONT
            else:
                cell.alignment = TOP_LEFT
            if "Ratio" in name:
                cell.number_format = "0.000"
        ws.row_dimensions[n].height = (max(g.count("\n") for g in grids) + 1) * 15 + 5 if grids else 15
    sheet_info.append((title, len(files) + 1))
    print(f"  {title}: {len(files)} graphs ({len(d_rows)} Deep Q-learning, {len(o_rows)} {other_name}, {both} in both)")

if not sheet_info:
    print("❌ No routing sheet in common.")
    sys.exit(1)

# ------------------------------------------------------------------ summary
ss = wb.create_sheet("Summary", 0)
S_COLS = [
    ("Routing", 15), ("Graphs in both", 9),
    ("DQL closer to 0 dB", 11), ("Tie", 7), (f"{other_name} closer to 0 dB", 12),
    (f"Geo-mean PL Ratio (DQL/{O})", 13), (f"Mean PL Ratio (DQL/{O})", 12),
    ("Final came from DQL agent", 12),
    ("Total DQL inference CPU(s)", 12), (f"Total {O} CPU(s)", 12), (f"Inference CPU Ratio (DQL/{O})", 13),
    ("Total DQL training CPU(s)", 12), ("Total DQL CPU(s) (train + infer)", 13),
    (f"Total CPU Ratio (DQL total/{O})", 13),
]
for c, (name, width) in enumerate(S_COLS, start=1):
    cell = ss.cell(row=1, column=c, value=name)
    cell.font, cell.border, cell.alignment = HEAD_FONT, BORDER, HEAD_ALIGN
    cell.fill = PatternFill("solid", fgColor="DCE9F7")
    ss.column_dimensions[L(c)].width = width
ss.row_dimensions[1].height = 62
ss.freeze_panes = "B2"

for i, (title, last) in enumerate(sheet_info):
    n = i + 2
    rng = lambda name: f"'{title}'!{col(name)}2:{col(name)}{last}"
    # CPU totals use only the graphs present in both workbooks (rows with a winner)
    vals = [
        title,
        f'=COUNTIF({rng("Closer to 0 dB")},"?*")',
        f'=COUNTIF({rng("Closer to 0 dB")},"Deep Q-learning")', f'=COUNTIF({rng("Closer to 0 dB")},"Tie")',
        f'=COUNTIF({rng("Closer to 0 dB")},"{other_name}")',
        f'=IFERROR(GEOMEAN({rng(f"PL Ratio (DQL/{O})")}),"")',
        f'=IFERROR(AVERAGE({rng(f"PL Ratio (DQL/{O})")}),"")',
        f'=COUNTIF({rng("DQL best from")},"Deep Q-learning*")',
        f'=SUMIF({rng("Closer to 0 dB")},"?*",{rng("DQL inference CPU(s)")})',
        f'=SUMIF({rng("Closer to 0 dB")},"?*",{rng(f"{O} CPU(s)")})',
        f'=IF(J{n}=0,"",I{n}/J{n})',
        f'=SUMIF({rng("Closer to 0 dB")},"?*",{rng("DQL training CPU(s)")})',
        f'=SUMIF({rng("Closer to 0 dB")},"?*",{rng("DQL total CPU(s)")})',
        f'=IF(J{n}=0,"",M{n}/J{n})',
    ]
    for c, v in enumerate(vals, start=1):
        cell = ss.cell(row=n, column=c, value=v)
        cell.alignment = TOP_LEFT
        if "Ratio" in S_COLS[c - 1][0] or "CPU" in S_COLS[c - 1][0]:
            cell.number_format = "0.000"

tot = len(sheet_info) + 2
ss.cell(row=tot, column=1, value="All").font = Font(bold=True)
for c in range(2, len(S_COLS) + 1):
    name = S_COLS[c - 1][0]
    if "Geo-mean" in name or "Mean" in name:
        continue
    if name.startswith("Inference CPU Ratio"):
        v = f'=IF(J{tot}=0,"",I{tot}/J{tot})'
    elif name.startswith("Total CPU Ratio"):
        v = f'=IF(J{tot}=0,"",M{tot}/J{tot})'
    else:
        v = f"=SUM({L(c)}2:{L(c)}{tot - 1})"
    cell = ss.cell(row=tot, column=c, value=v)
    cell.font = Font(bold=True)
    if "Ratio" in name or "CPU" in name:
        cell.number_format = "0.000"
# geo-mean over every graph in both workbooks
allr = ",".join(f"'{t}'!{col(f'PL Ratio (DQL/{O})')}2:{col(f'PL Ratio (DQL/{O})')}{last}" for t, last in sheet_info)
c = [k for k, (name, _) in enumerate(S_COLS, start=1) if name.startswith("Geo-mean")][0]
cell = ss.cell(row=tot, column=c, value=f'=IFERROR(GEOMEAN({allr}),"")')
cell.font, cell.number_format = Font(bold=True), "0.000"
c = [k for k, (name, _) in enumerate(S_COLS, start=1) if name.startswith("Mean")][0]
cell = ss.cell(row=tot, column=c, value=f'=IFERROR(AVERAGE({allr}),"")')
cell.font, cell.number_format = Font(bold=True), "0.000"

notes = [
    f"Deep Q-learning: {os.path.basename(dql_path)}. {other_name}: {os.path.basename(other_path)}. Rows are matched by File within the same routing.",
    "Power loss values are negative: a PL ratio below 1 means Deep Q-learning is closer to 0 dB (better). A CPU ratio below 1 means Deep Q-learning is faster.",
    f"Inference CPU = user + sys of the run that produced the mapping. Total DQL CPU adds the training run; the {other_name} workbook holds no training time, so its CPU(s) column is compared as is.",
    "CPU totals and ratios in this sheet use only the graphs present in both workbooks.",
]
for k, t in enumerate(notes):
    ss.cell(row=tot + 2 + k, column=1, value=t).font = Font(italic=True, size=10)

wb.calculation.fullCalcOnLoad = True   # Excel / LibreOffice compute the formulas on opening
wb.save(output)
print(f"✅ Excel generated: {output} with a Summary sheet and {len(sheet_info)} routing sheet(s).")
EOF

python3 "$PY_SCRIPT" "$DQL_FILE" "$OTHER_FILE" "$NAME" "$SHORT" "$OUTPUT"

exit
}
