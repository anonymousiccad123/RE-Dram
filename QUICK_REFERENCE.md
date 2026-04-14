# DRAMsim3 Runtime Enforcer - Quick Reference

Full documentation: [data/runtime-enforcer.md](data/runtime-enforcer.md)

## Build

```bash
make clean && make -j
```

## Run (baseline)

```bash
./dramsim3main.out configs/DDR4_8Gb_x8_3200_enforcer.ini -c 20000 -s random
```

Check key counters:

```bash
egrep 'num_enforcer_stalls|num_tRCD_stalls|num_tRAS_stalls|num_tRTP_stalls|num_tWR_stalls|num_tRP_stalls|num_tRC_stalls|num_wrong_row_stalls|num_need_pre_stalls|num_illegal_stalls|num_tRRD_stalls|num_tFAW_stalls|num_tCCD_stalls|num_tWTR_stalls|num_tRTW_stalls|num_tREFI_stalls|num_tRFC_stalls|num_tRFCb_stalls|num_tREFIb_stalls' dramsim3.txt
```

## Test suite

```bash
./test_enforcer.sh
```

Runs 13 scenarios (baseline + P1..P10 targeted injections + enforcer-off control):

1. No bugs (enforcer on)
2. tRCD bug injected
3. tRAS bug injected
4. Wrong-row bug injected
5. RW-before-ACT bug injected
6. Re-activate guard bug injected (tRP/tRC)
7. PRE recovery bug injected (tRTP/tWR)
8. Rank-ACT bug injected (tRRD/tFAW)
9. tCCD spacing bug injected
10. Turnaround bug injected (tWTR/tRTW)
11. Rank refresh bug injected (tREFI/tRFC)
12. Bank refresh bug injected (tRFCb/tREFIb)
13. Enforcer disabled

## INI flags (in `[other]`)

- `enable_runtime_enforcer`: enable/disable gating
- Bug injection flags (preferred):
	- `inject_bug_trcd`, `inject_bug_tras`, `inject_bug_wrong_row`, `inject_bug_rw_before_act`, `inject_bug_rank_act`
	- `inject_bug_reactivate`, `inject_bug_pre_recovery`
	- `inject_bug_tccd`, `inject_bug_turnaround`, `inject_bug_refresh`
- Legacy aliases (still supported): `inject_samebank_bug` (→ `inject_bug_trcd`), `inject_tRAS_bug` (→ `inject_bug_tras`)

## Enforced constraints (high level)

- Bank-level: P1-P5 and P10 (legality/open-row consistency and same-bank timing)
- Rank ACT-level: P6-P7 (tRRD/tFAW)
- Rank stream/refresh-level: P8-P9 (tCCD/tWTR/tRTW and refresh exclusion windows)
