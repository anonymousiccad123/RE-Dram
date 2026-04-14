#!/bin/bash
# Colorful test script for the DRAMsim3 Runtime Enforcer

set -euo pipefail

BASE_CONFIG="configs/DDR4_8Gb_x8_3200_enforcer.ini"
STATS_FILE="dramsim3.txt"
TMP_CONFIGS=()
NUM_CYCLES="${NUM_CYCLES:-100000}"
BUG_RATE_PCT="${BUG_RATE_PCT:-100}"
BUG_SEED="${BUG_SEED:-1}"
STREAM_TYPE="${STREAM_TYPE:-random}"

# ---------- colour setup ----------
if [[ -t 1 ]]; then
RED=$(printf '\033[1;31m')
GREEN=$(printf '\033[1;32m')
YELLOW=$(printf '\033[1;33m')
BLUE=$(printf '\033[1;34m')
CYAN=$(printf '\033[1;36m')
MAGENTA=$(printf '\033[1;35m')
DIM=$(printf '\033[2m')
BOLD=$(printf '\033[1m')
RESET=$(printf '\033[0m')
else
RED=""; GREEN=""; YELLOW=""; BLUE=""; CYAN=""; MAGENTA=""; DIM=""; BOLD=""; RESET=""
fi

# ---------- cleanup ----------
cleanup() {
if ((${#TMP_CONFIGS[@]})); then
rm -f "${TMP_CONFIGS[@]}"
fi
}
trap cleanup EXIT

# ---------- config generation ----------
generate_config() {
local trcd="$1" tras="$2" wrong_row="$3" rw_before_act="$4" rank_act="$5"
local reactivate="$6" pre_recovery="$7" tccd="$8" turnaround="$9"
local refresh_bug="${10}" refresh_policy="${11}" enforcer="${12}"
local tmp_cfg
tmp_cfg=$(mktemp /tmp/dramsim3_cfgXXXX.ini)
TMP_CONFIGS+=("$tmp_cfg")
sed "s/inject_bug_trcd = .*/inject_bug_trcd = ${trcd}/" "$BASE_CONFIG" \
| sed "s/inject_bug_tras = .*/inject_bug_tras = ${tras}/" \
| sed "s/inject_bug_wrong_row = .*/inject_bug_wrong_row = ${wrong_row}/" \
| sed "s/inject_bug_rw_before_act = .*/inject_bug_rw_before_act = ${rw_before_act}/" \
| sed "s/inject_bug_rank_act = .*/inject_bug_rank_act = ${rank_act}/" \
| sed "s/inject_bug_reactivate = .*/inject_bug_reactivate = ${reactivate}/" \
| sed "s/inject_bug_pre_recovery = .*/inject_bug_pre_recovery = ${pre_recovery}/" \
| sed "s/inject_bug_tccd = .*/inject_bug_tccd = ${tccd}/" \
| sed "s/inject_bug_turnaround = .*/inject_bug_turnaround = ${turnaround}/" \
| sed "s/inject_bug_refresh = .*/inject_bug_refresh = ${refresh_bug}/" \
| sed "s/bug_injection_rate_pct = .*/bug_injection_rate_pct = ${BUG_RATE_PCT}/" \
| sed "s/bug_injection_seed = .*/bug_injection_seed = ${BUG_SEED}/" \
| sed "s/refresh_policy = .*/refresh_policy = ${refresh_policy}/" \
| sed "s/enable_runtime_enforcer = .*/enable_runtime_enforcer = ${enforcer}/" \
> "$tmp_cfg"
echo "$tmp_cfg"
}

# ---------- stat helpers ----------
sanitize_value() {
local raw="$1"
if [[ "$raw" =~ ^[0-9]+$ ]]; then echo "$raw"; else echo 0; fi
}

extract_stat() {
local stat_name="$1"
if ! grep -q "$stat_name" "$STATS_FILE" 2>/dev/null; then echo 0; return; fi
local line value
line=$(grep "$stat_name" "$STATS_FILE" | tail -n1)
value=$(echo "$line" | awk -F '=' '{gsub(/^[ \t]+|[ \t]+$/,"",$2); split($2,a," "); print a[1]}')
sanitize_value "$value"
}

extract_float_stat() {
local stat_name="$1"
if ! grep -q "$stat_name" "$STATS_FILE" 2>/dev/null; then echo "0"; return; fi
local line value
line=$(grep "$stat_name" "$STATS_FILE" | tail -n1)
value=$(echo "$line" | awk -F '=' '{gsub(/^[ \t]+|[ \t]+$/,"",$2); split($2,a," "); print a[1]}')
echo "$value"
}

check_expectation() {
local value="$1" expectation="$2"
case "$expectation" in
zero)    [[ "$value" -eq 0 ]] ;;
nonzero) [[ "$value" -gt 0 ]] ;;
*)       return 0 ;;
esac
}

# ---------- storage arrays ----------
declare -a TEST_NAMES=()
declare -a TEST_SCENARIOS=()
declare -a TEST_VERDICTS=()

VIOLATION_NAMES=("tRCD" "tRAS" "tRTP" "tWR" "tRP" "tRC" "WrongRow" "NeedPre" "Illegal" "tRRD" "tFAW" "tCCD" "tWTR" "tRTW" "tREFI" "tRFC" "tRFCb" "tREFIb")
STAT_KEYS=("num_tRCD_stalls" "num_tRAS_stalls" "num_tRTP_stalls" "num_tWR_stalls" \
           "num_tRP_stalls" "num_tRC_stalls" "num_wrong_row_stalls" "num_need_pre_stalls" "num_illegal_stalls" \
           "num_tRRD_stalls" "num_tFAW_stalls" "num_tCCD_stalls" "num_tWTR_stalls" "num_tRTW_stalls" "num_tREFI_stalls" "num_tRFC_stalls" "num_tRFCb_stalls" "num_tREFIb_stalls")
NUM_VIOLATIONS=${#VIOLATION_NAMES[@]}

declare -a VIOLATION_VALS=()
declare -a TOTAL_STALLS=()
declare -a TEST_CYCLES=()
declare -a TEST_AVG_LAT=()
declare -a TEST_BW=()
declare -a TEST_WALL_MS=()
declare -a TEST_ENF_US=()
declare -a TEST_ENF_CALLS=()

# ---------- run a single test ----------
test_idx=0

run_case() {
local name="$1" scenario="$2"
local trcd="$3" tras="$4" wrong_row="$5" rw_before_act="$6" rank_act="$7"
local reactivate="$8" pre_recovery="$9" tccd="${10}" turnaround="${11}"
local refresh_bug="${12}" refresh_policy="${13}" enforcer="${14}"
local exp_enf="${15}" exp_stat="${16}" exp_stat_mode="${17}"

printf "  %s▸ Running %-7s …%s" "$DIM" "$name" "$RESET"

local cfg
cfg=$(generate_config "$trcd" "$tras" "$wrong_row" "$rw_before_act" "$rank_act" \
                    "$reactivate" "$pre_recovery" "$tccd" "$turnaround" \
                    "$refresh_bug" "$refresh_policy" "$enforcer")
local t0 t1 wall_ms

# Prevent stale parsing when the simulator aborts late (after printing stats)
rm -f "$STATS_FILE"

t0=$(date +%s%N)
set +e
./dramsim3main.out "$cfg" -c "$NUM_CYCLES" -s "$STREAM_TYPE" >/dev/null 2>&1
local sim_rc=$?
set -e
t1=$(date +%s%N)
wall_ms=$(( (t1 - t0) / 1000000 ))

if [[ "$sim_rc" -ne 0 && ! -f "$STATS_FILE" ]]; then
   printf "\r  %s✗ %-7s crashed (no stats)%s\n" "$DIM" "$name" "$RESET"
   TEST_NAMES+=("$name")
   TEST_SCENARIOS+=("$scenario")
   TEST_VERDICTS+=("FAIL")
   TOTAL_STALLS+=("0")
   TEST_CYCLES+=("0")
   TEST_AVG_LAT+=("0")
   TEST_BW+=("0")
   TEST_WALL_MS+=("$wall_ms")
   TEST_ENF_US+=("0")
   TEST_ENF_CALLS+=("0")
   for ((i = 0; i < NUM_VIOLATIONS; i++)); do
      VIOLATION_VALS+=("0")
   done
   test_idx=$((test_idx + 1))
   return
fi

# gather stats
local enf_val cycles avg_lat bw enf_us enf_calls
enf_val=$(extract_stat "num_enforcer_stalls")
cycles=$(extract_stat "num_cycles")
avg_lat=$(extract_float_stat "average_read_latency")
bw=$(extract_float_stat "average_bandwidth")
enf_us=$(extract_float_stat "enforcer_time_us")
enf_calls=$(extract_float_stat "enforcer_call_count")

# per-violation stats
local i val
for ((i = 0; i < NUM_VIOLATIONS; i++)); do
val=$(extract_stat "${STAT_KEYS[$i]}")
VIOLATION_VALS+=("$val")
done

# verdict
local verdict specific_ok=true spec_val=0
if [[ "$exp_stat" != "-" ]]; then
local key raw
IFS=',' read -r -a exp_keys <<< "$exp_stat"
for key in "${exp_keys[@]}"; do
raw=$(extract_stat "$key")
spec_val=$((spec_val + raw))
done
if ! check_expectation "$spec_val" "$exp_stat_mode"; then
specific_ok=false
fi
fi

if [[ "$BUG_RATE_PCT" =~ ^[0-9]+$ ]] && (( BUG_RATE_PCT < 100 )); then
   # With probabilistic injection, a single run may not trigger rare bugs.
   # Surface that as WARN instead of silently passing.
   if [[ "$exp_enf" == "zero" ]]; then
      if check_expectation "$enf_val" "zero"; then
         verdict="PASS"
      else
         verdict="FAIL"
      fi
   else
      if [[ "$enf_val" -gt 0 && "$specific_ok" == true ]]; then
         verdict="PASS"
      else
         verdict="WARN"
      fi
   fi
elif check_expectation "$enf_val" "$exp_enf" && [[ "$specific_ok" == true ]]; then
   verdict="PASS"
else
   verdict="FAIL"
fi

local vcolor
if [[ "$verdict" == "PASS" ]]; then
   vcolor="$GREEN"
elif [[ "$verdict" == "WARN" ]]; then
   vcolor="$YELLOW"
else
   vcolor="$RED"
fi
printf "\r  %s✓ %-7s done%s  [%s%s%s]\n" "$DIM" "$name" "$RESET" "$vcolor" "$verdict" "$RESET"

TEST_NAMES+=("$name")
TEST_SCENARIOS+=("$scenario")
TEST_VERDICTS+=("$verdict")
TOTAL_STALLS+=("$enf_val")
TEST_CYCLES+=("$cycles")
TEST_AVG_LAT+=("$avg_lat")
TEST_BW+=("$bw")
TEST_WALL_MS+=("$wall_ms")
TEST_ENF_US+=("$enf_us")
TEST_ENF_CALLS+=("$enf_calls")
test_idx=$((test_idx + 1))
}

# ========== printing functions ==========

print_banner() {
printf "\n"
printf "%s╔═══════════════════════════════════════════╗%s\n" "$BLUE" "$RESET"
printf "%s║  %sDRAMsim3 Runtime Enforcer Test Suite%s  %s║%s\n" "$BLUE" "$MAGENTA" "$RESET" "$BLUE" "$RESET"
printf "%s╚═══════════════════════════════════════════╝%s\n" "$BLUE" "$RESET"
printf "\n"
}

print_summary_table() {
printf "%s%s── Summary ──%s\n\n" "$BOLD" "$YELLOW" "$RESET"

printf "%s┌─────────┬────────────────────────────────┬───────────────┬────────┐%s\n" "$CYAN" "$RESET"
printf "%s│ %-7s │ %-30s │ %13s │ %-6s │%s\n" "$CYAN" "Test" "Scenario" "Total Stalls" "Result" "$RESET"
printf "%s├─────────┼────────────────────────────────┼───────────────┼────────┤%s\n" "$CYAN" "$RESET"

local i
for ((i = 0; i < test_idx; i++)); do
local color
if [[ "${TEST_VERDICTS[$i]}" == "PASS" ]]; then color="$GREEN"; else color="$RED"; fi
printf "%s│%s %-7s %s│%s %-30s %s│%s %13s %s│%s %s%-6s%s %s│%s\n" \
"$CYAN" "$RESET" "${TEST_NAMES[$i]}" \
"$CYAN" "$RESET" "${TEST_SCENARIOS[$i]}" \
"$CYAN" "$RESET" "${TOTAL_STALLS[$i]}" \
"$CYAN" "$color" "${TEST_VERDICTS[$i]}" "$RESET" "$CYAN" "$RESET"
done

printf "%s└─────────┴────────────────────────────────┴───────────────┴────────┘%s\n" "$CYAN" "$RESET"
printf "\n"
}

print_violation_breakdown() {
printf "%s%s── Detailed Violation Breakdown ──%s\n\n" "$BOLD" "$YELLOW" "$RESET"

# header row
printf "%s%-8s%s" "$CYAN" "Test" "$RESET"
local v
for v in "${VIOLATION_NAMES[@]}"; do
printf " %s│%s %8s" "$CYAN" "$RESET" "$v"
done
printf "\n"

# separator
printf "%s────────%s" "$CYAN" "$RESET"
for ((v = 0; v < NUM_VIOLATIONS; v++)); do
printf "%s─┼─────────%s" "$CYAN" "$RESET"
done
printf "\n"

# data rows
local i j idx val
for ((i = 0; i < test_idx; i++)); do
printf "%-8s" "${TEST_NAMES[$i]}"
for ((j = 0; j < NUM_VIOLATIONS; j++)); do
idx=$((i * NUM_VIOLATIONS + j))
val="${VIOLATION_VALS[$idx]}"
if [[ "$val" -gt 0 ]]; then
printf " %s│%s %s%8s%s" "$CYAN" "$RESET" "$RED" "$val" "$RESET"
else
printf " %s│%s %s%8s%s" "$CYAN" "$RESET" "$DIM" "$val" "$RESET"
fi
done
printf "\n"
done
printf "\n"
}

print_overhead_table() {
printf "%s%s── Enforcer Overhead ──%s\n\n" "$BOLD" "$YELLOW" "$RESET"

printf "%s┌─────────┬──────────┬──────────────┬──────────────┬──────────────────┬──────────────────┐%s\n" "$CYAN" "$RESET"
printf "%s│ %-7s │ %8s │ %12s │ %12s │ %16s │ %16s │%s\n" \
"$CYAN" "Test" "Cycles" "Enf. Stalls" "Overhead %" "Avg Rd Lat (cy)" "Bandwidth (GB/s)" "$RESET"
printf "%s├─────────┼──────────┼──────────────┼──────────────┼──────────────────┼──────────────────┤%s\n" "$CYAN" "$RESET"

local i
for ((i = 0; i < test_idx; i++)); do
local cycles="${TEST_CYCLES[$i]}"
local stalls="${TOTAL_STALLS[$i]}"
local avg_lat="${TEST_AVG_LAT[$i]}"
local bw="${TEST_BW[$i]}"

local overhead_pct
if [[ "$cycles" -gt 0 ]]; then
overhead_pct=$(awk "BEGIN { printf \"%.4f%%\", ($stalls / $cycles) * 100 }")
else
overhead_pct="0.0000%"
fi

local oh_color
if [[ "$stalls" -gt 0 ]]; then oh_color="$YELLOW"; else oh_color="$GREEN"; fi

# Pre-format values so ANSI codes don't break printf width alignment
local oh_str cy_str st_str lat_str bw_str
printf -v oh_str  "%12s" "$overhead_pct"
printf -v cy_str  "%8s"  "$cycles"
printf -v st_str  "%12s" "$stalls"
printf -v lat_str "%16s" "$avg_lat"
printf -v bw_str  "%16s" "$bw"

printf "%s│%s %-7s %s│%s %s %s│%s %s %s│%s %s%s%s %s│%s %s %s│%s %s %s│%s\n" \
"$CYAN" "$RESET" "${TEST_NAMES[$i]}" \
"$CYAN" "$RESET" "$cy_str" \
"$CYAN" "$RESET" "$st_str" \
"$CYAN" "$oh_color" "$oh_str" "$RESET" \
"$CYAN" "$RESET" "$lat_str" \
"$CYAN" "$RESET" "$bw_str" \
"$CYAN" "$RESET"
done

printf "%s└─────────┴──────────┴──────────────┴──────────────┴──────────────────┴──────────────────┘%s\n" "$CYAN" "$RESET"
printf "\n"
printf "  %sOverhead %% = (Enforcer Stalls / Total Cycles) × 100%s\n" "$DIM" "$RESET"
printf "\n"
}

print_runtime_table() {
printf "%s%s── Simulator Runtime Overhead ──%s\n\n" "$BOLD" "$YELLOW" "$RESET"

printf "%s┌─────────┬──────────────┬──────────────┬──────────────────┬──────────────┐%s\n" "$CYAN" "$RESET"
printf "%s│ %-7s │ %12s │ %12s │ %16s │ %12s │%s\n" \
"$CYAN" "Test" "Wall Time(ms)" "Enf. Time(µs)" "Enforcer Calls" "per-call (ns)" "$RESET"
printf "%s├─────────┼──────────────┼──────────────┼──────────────────┼──────────────┤%s\n" "$CYAN" "$RESET"

local i
for ((i = 0; i < test_idx; i++)); do
local wall="${TEST_WALL_MS[$i]}"
local enf_us_raw="${TEST_ENF_US[$i]}"
local enf_calls_raw="${TEST_ENF_CALLS[$i]}"

# Convert from possible scientific notation to clean integers/decimals
local enf_us enf_calls
enf_us=$(awk "BEGIN { printf \"%.1f\", $enf_us_raw }")
enf_calls=$(awk "BEGIN { printf \"%d\", $enf_calls_raw }")

# compute per-call cost in nanoseconds
local per_call_ns
if [[ "$enf_calls" -gt 0 ]] 2>/dev/null; then
per_call_ns=$(awk "BEGIN { printf \"%.1f\", ($enf_us * 1000.0) / $enf_calls }")
else
per_call_ns="N/A"
fi

local w_str e_str c_str p_str
printf -v w_str  "%12s" "$wall"
printf -v e_str  "%12s" "$enf_us"
printf -v c_str  "%16s" "$enf_calls"
printf -v p_str  "%12s" "$per_call_ns"

printf "%s│%s %-7s %s│%s %s %s│%s %s %s│%s %s %s│%s %s %s│%s\n" \
"$CYAN" "$RESET" "${TEST_NAMES[$i]}" \
"$CYAN" "$RESET" "$w_str" \
"$CYAN" "$RESET" "$e_str" \
"$CYAN" "$RESET" "$c_str" \
"$CYAN" "$RESET" "$p_str" \
"$CYAN" "$RESET"
done

printf "%s└─────────┴──────────────┴──────────────┴──────────────────┴──────────────┘%s\n" "$CYAN" "$RESET"
printf "\n"
printf "  %sEnf. Time = wall-clock time spent inside Enforce()+ProposeCommand() calls%s\n" "$DIM" "$RESET"
printf "  %sper-call  = Enf. Time / Enforcer Calls  (cost of a single enforce check)%s\n" "$DIM" "$RESET"
printf "\n"
}

print_footer() {
local pass=0 fail=0 warn=0 i
for ((i = 0; i < test_idx; i++)); do
if [[ "${TEST_VERDICTS[$i]}" == "PASS" ]]; then
   ((pass++)) || true
elif [[ "${TEST_VERDICTS[$i]}" == "WARN" ]]; then
   ((warn++)) || true
else
   ((fail++)) || true
fi
done

printf "%s╔═══════════════════════════════════════════╗%s\n" "$BLUE" "$RESET"
if [[ "$fail" -eq 0 && "$warn" -eq 0 ]]; then
printf "%s║  %s✓  All %d tests PASSED                   %s║%s\n" "$BLUE" "$GREEN" "$pass" "$BLUE" "$RESET"
elif [[ "$fail" -eq 0 ]]; then
printf "%s║  %s!  %d PASSED, %d WARN                    %s║%s\n" "$BLUE" "$YELLOW" "$pass" "$warn" "$BLUE" "$RESET"
else
printf "%s║  %s✗  %d PASSED, %d WARN, %d FAILED          %s║%s\n" "$BLUE" "$RED" "$pass" "$warn" "$fail" "$BLUE" "$RESET"
fi
printf "%s╚═══════════════════════════════════════════╝%s\n" "$BLUE" "$RESET"
}

# ==================== main ====================

print_banner
printf "  ${DIM}Bug injection rate: ${BUG_RATE_PCT}%% (seed ${BUG_SEED})${RESET}\n\n"
printf "  ${DIM}Simulation cycles per test: ${NUM_CYCLES}${RESET}\n\n"
printf "  ${DIM}Traffic stream: ${STREAM_TYPE}${RESET}\n\n"

# Arguments:
# run_case name scenario trcd tras wrong_row rw_before_act rank_act reactivate pre_recovery tccd turnaround refresh_bug refresh_policy enforcer exp_enf exp_stat exp_stat_mode
run_case "Test 1"  "Baseline (no bugs)"                       0 0 0 0 0 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 zero    -                     any
run_case "Test 2"  "P2 tRCD bug injected"                     1 0 0 0 0 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tRCD_stalls       nonzero
run_case "Test 3"  "P3 tRAS bug injected"                     0 1 0 0 0 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tRAS_stalls       nonzero
run_case "Test 4"  "P10 wrong-row bug injected"               0 0 1 0 0 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_wrong_row_stalls  nonzero
run_case "Test 5"  "P1 RW-before-ACT bug injected"            0 0 0 1 0 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_illegal_stalls    nonzero
run_case "Test 6"  "P4 re-activate guard bug injected"        0 0 0 0 0 1 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tRP_stalls,num_tRC_stalls nonzero
run_case "Test 7"  "P5 PRE recovery bug injected"             0 0 0 0 0 0 1 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tRTP_stalls,num_tWR_stalls nonzero
run_case "Test 8"  "P6/P7 rank ACT bug injected"              0 0 0 0 1 0 0 0 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tFAW_stalls       nonzero
run_case "Test 9"  "P8 tCCD bug injected"                     0 0 0 0 0 0 0 1 0 0 RANK_LEVEL_STAGGERED 1 nonzero num_tCCD_stalls       nonzero
run_case "Test 10" "P8 turnaround bug injected"               0 0 0 0 0 0 0 0 1 0 RANK_LEVEL_STAGGERED 1 nonzero num_tWTR_stalls,num_tRTW_stalls nonzero
run_case "Test 11" "P9 rank refresh bug injected"             0 0 0 0 0 0 0 0 0 1 RANK_LEVEL_STAGGERED 1 nonzero num_tREFI_stalls,num_tRFC_stalls nonzero
run_case "Test 12" "P9 bank refresh bug injected"             0 0 0 0 0 0 0 0 0 1 BANK_LEVEL_STAGGERED 1 nonzero num_tRFCb_stalls,num_tREFIb_stalls nonzero
run_case "Test 13" "Enforcer disabled + all bugs"             1 1 1 1 1 1 1 1 1 1 RANK_LEVEL_STAGGERED 0 zero    -                     any

printf "\n"
print_summary_table
print_violation_breakdown
print_footer
