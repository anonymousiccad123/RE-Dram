# DRAMsim3 Runtime Enforcer (easy-rte)

This folder contains the active easy-rte specifications and the C++ adapter used to enforce a subset of JEDEC constraints at runtime.

It includes:

- A **bank-level** enforcer (one instance per physical bank) for same-bank timing + sequencing
- A **rank-level** enforcer (one instance per rank) for ACT spacing/window constraints
- A **rank-level stream/refresh** enforcer (one instance per rank) for P8/P9 constraints

## What is used

- Specs (authoritative):
  - [bank_cmd_enf.erte](bank_cmd_enf.erte)
  - [rank_act_enf.erte](rank_act_enf.erte)
  - [rank_misc_enf.erte](rank_misc_enf.erte)
- Generated C:
  - [F_bank_cmd_enf.c](F_bank_cmd_enf.c), [F_bank_cmd_enf.h](F_bank_cmd_enf.h)
  - [F_rank_act_enf.c](F_rank_act_enf.c), [F_rank_act_enf.h](F_rank_act_enf.h)
  - [F_rank_misc_enf.c](F_rank_misc_enf.c), [F_rank_misc_enf.h](F_rank_misc_enf.h)
- Adapter glue:
  - [enforcer_adapter.cc](enforcer_adapter.cc), [enforcer_adapter.h](enforcer_adapter.h)
  - Trivial controllers: `bank_cmd_enf_controller.c`, `rank_act_enf_controller.c`

DRAMsim3 calls the adapter to gate ready commands during command selection. If a candidate would violate policy, the candidate is skipped and `num_enforcer_stalls` is incremented.

## Generation

Assuming easy-rte tools are built under the sibling repo `easy-rte/`:

```bash
cd DRAMsim3/enforcer_rtec

../../easy-rte/easy-rte-parser -i bank_cmd_enf.erte -o bank_cmd_enf.xml
../../easy-rte/easy-rte-c -i bank_cmd_enf.xml -o .

../../easy-rte/easy-rte-parser -i rank_act_enf.erte -o rank_act_enf.xml
../../easy-rte/easy-rte-c -i rank_act_enf.xml -o .

../../easy-rte/easy-rte-parser -i rank_misc_enf.erte -o rank_misc_enf.xml
../../easy-rte/easy-rte-c -i rank_misc_enf.xml -o .
```

## Notes

- The adapter overwrites timing parameters from DRAMsim3 `Config` at init.
- The adapter advances dtimers once per DRAM cycle via `AdvanceCycle()` and pre-decrements before calling generated output enforcers to avoid double counting.

## Other docs

- Full end-to-end doc: [data/runtime-enforcer.md](../data/runtime-enforcer.md)
