#include "enforcer_adapter.h"
#include "../src/configuration.h"
#include "../src/common.h"
#include <cstring>
#include <algorithm>
#include <iostream>

namespace dramsim3 {

static inline bool HasValidBankAddress(const Command& cmd) {
    return cmd.Rank() >= 0 && cmd.Bankgroup() >= 0 && cmd.Bank() >= 0;
}

static inline bool HasValidRank(const Command& cmd, int ranks) {
    return cmd.Rank() >= 0 && cmd.Rank() < ranks;
}

static inline uint16_t ToU16OrZero(int v) {
    return static_cast<uint16_t>(v >= 0 ? v : 0);
}

// Helper to compute linear bank index matching .erte spec
static inline uint32_t LinearIndex(const Config& cfg, uint16_t rank, uint16_t bg, uint16_t bank) {
    uint32_t banks_per_rank = cfg.bankgroups * cfg.banks_per_group;
    return rank * banks_per_rank + bg * cfg.banks_per_group + bank;
}

static inline bool FillBankInput(const Command& cmd,
                                 const enforcervars_bank_cmd_enf_t& vars,
                                 inputs_bank_cmd_enf_t* in) {
    in->cmd_valid = true;
    in->row = static_cast<int32_t>(cmd.Row());
    switch (cmd.cmd_type) {
        case CommandType::ACTIVATE: in->cmd_type = vars.CMD_ACT; return true;
        case CommandType::READ: in->cmd_type = vars.CMD_RD; return true;
        case CommandType::READ_PRECHARGE: in->cmd_type = vars.CMD_RD_AP; return true;
        case CommandType::WRITE: in->cmd_type = vars.CMD_WR; return true;
        case CommandType::WRITE_PRECHARGE: in->cmd_type = vars.CMD_WR_AP; return true;
        case CommandType::PRECHARGE: in->cmd_type = vars.CMD_PRE; return true;
        default: return false;
    }
}

static inline bool FillRankMiscInput(const Command& cmd,
                                     const enforcervars_rank_misc_enf_t& vars,
                                     inputs_rank_misc_enf_t* in) {
    in->cmd_valid = true;
    in->bankgroup = ToU16OrZero(cmd.Bankgroup());
    in->bank = ToU16OrZero(cmd.Bank());
    switch (cmd.cmd_type) {
        case CommandType::ACTIVATE: in->cmd_type = vars.CMD_ACT; return true;
        case CommandType::READ: in->cmd_type = vars.CMD_RD; return true;
        case CommandType::READ_PRECHARGE: in->cmd_type = vars.CMD_RD_AP; return true;
        case CommandType::WRITE: in->cmd_type = vars.CMD_WR; return true;
        case CommandType::WRITE_PRECHARGE: in->cmd_type = vars.CMD_WR_AP; return true;
        case CommandType::PRECHARGE: in->cmd_type = vars.CMD_PRE; return true;
        case CommandType::REFRESH_BANK: in->cmd_type = vars.CMD_REFB; return true;
        case CommandType::REFRESH: in->cmd_type = vars.CMD_REF; return true;
        default: return false;
    }
}

EasyRTEAdapter::EasyRTEAdapter(const Config& config)
    : config_(config) {
    uint32_t total_banks = config_.ranks * config_.bankgroups * config_.banks_per_group;
    enf_vec_.resize(total_banks);
    in_vec_.resize(total_banks);
    out_vec_.resize(total_banks);

    rank_enf_vec_.resize(static_cast<size_t>(config_.ranks));
    rank_in_vec_.resize(static_cast<size_t>(config_.ranks));
    rank_out_vec_.resize(static_cast<size_t>(config_.ranks));

    rank_misc_enf_vec_.resize(static_cast<size_t>(config_.ranks));
    rank_misc_in_vec_.resize(static_cast<size_t>(config_.ranks));
    rank_misc_out_vec_.resize(static_cast<size_t>(config_.ranks));

    // Enforcer must guard against the correct JEDEC timing (tRCD - AL).
    // When inject_samebank_bug=1 the scheduler uses (tRCD - AL - 1), which is 1 cycle
    // earlier than the enforcer allows, causing intended stalls.
    // The enforcer checks the *real* JEDEC constraint, not the buggy one.
    int enforced_tRCD = std::max(0, config_.tRCD - config_.AL);
    for (uint32_t i = 0; i < total_banks; ++i) {
        bank_cmd_enf_init_all_vars(&enf_vec_[i], &in_vec_[i], &out_vec_[i]);
        enf_vec_[i].tRCD = enforced_tRCD;
        enf_vec_[i].tRAS = config_.tRAS;
        enf_vec_[i].tRP  = config_.tRP;
        enf_vec_[i].tRC  = config_.tRC;
        enf_vec_[i].tWR  = config_.tWR;
        enf_vec_[i].tRTP = config_.tRTP;
        const uint64_t BIG = 1000000000ULL;
        enf_vec_[i].sinceACT = BIG;
        enf_vec_[i].sinceRD  = BIG;
        enf_vec_[i].sinceWR  = BIG;
        enf_vec_[i].sincePRE = BIG;
    }

    for (int r = 0; r < config_.ranks; r++) {
        rank_act_enf_init_all_vars(&rank_enf_vec_[r], &rank_in_vec_[r],
                                  &rank_out_vec_[r]);
        rank_enf_vec_[r].tRRD_S = static_cast<uint16_t>(config_.tRRD_S);
        rank_enf_vec_[r].tRRD_L = static_cast<uint16_t>(config_.tRRD_L);
        rank_enf_vec_[r].tFAW = static_cast<uint16_t>(config_.tFAW);
        const uint64_t BIG = 1000000000ULL;
        rank_enf_vec_[r].sinceLastACT = BIG;
        rank_enf_vec_[r].sinceACT0 = BIG;
        rank_enf_vec_[r].sinceACT1 = BIG;
        rank_enf_vec_[r].sinceACT2 = BIG;
        rank_enf_vec_[r].sinceACT3 = BIG;

        rank_misc_enf_init_all_vars(&rank_misc_enf_vec_[r],
                                    &rank_misc_in_vec_[r],
                                    &rank_misc_out_vec_[r]);
        rank_misc_enf_vec_[r].tCCD_S = static_cast<uint16_t>(config_.tCCD_S);
        rank_misc_enf_vec_[r].tCCD_L = static_cast<uint16_t>(config_.tCCD_L);
        rank_misc_enf_vec_[r].tWTR_S = static_cast<uint16_t>(config_.tWTR_S);
        rank_misc_enf_vec_[r].tWTR_L = static_cast<uint16_t>(config_.tWTR_L);
        // DRAMsim3 does not expose a standalone tRTW parameter in Config.
        // Use read->write spacing from current timing model.
        rank_misc_enf_vec_[r].tRTW = static_cast<uint16_t>(
            config_.RL + config_.burst_cycle - config_.WL + config_.tRTRS);
        rank_misc_enf_vec_[r].tREFI = static_cast<uint16_t>(std::min(config_.tREFI, 65535));
        rank_misc_enf_vec_[r].tRFC = static_cast<uint16_t>(std::min(config_.tRFC, 65535));
        rank_misc_enf_vec_[r].tRFCb = static_cast<uint16_t>(std::min(config_.tRFCb, 65535));
        rank_misc_enf_vec_[r].tREFIb = static_cast<uint16_t>(std::min(config_.tREFIb, 65535));
        rank_misc_enf_vec_[r].sinceLastRD = BIG;
        rank_misc_enf_vec_[r].sinceLastWR = BIG;
        rank_misc_enf_vec_[r].sinceLastREF = BIG;
        rank_misc_enf_vec_[r].sinceLastREFB = BIG;
    }
}

void EasyRTEAdapter::ProposeCommand(const Command& cmd) {
    (void)cmd;
    // No-op: we enforce directly in Enforce(). Kept for compatibility with callers.
}

static inline void DecrementTimer(dtimer_t* t) {
    if (*t > 0) {
        *t = *t - 1;
    }
}

bool EasyRTEAdapter::Enforce(const Command& cmd) {
    if (!cmd.IsValid()) {
        return true;
    }

    if (!HasValidRank(cmd, config_.ranks)) {
        return true;
    }

    int rank = cmd.Rank();

    // Rank-level P8/P9 speculative check.
    inputs_rank_misc_enf_t min = {};
    if (FillRankMiscInput(cmd, rank_misc_enf_vec_[rank], &min)) {
        outputs_rank_misc_enf_t mout = {};
        mout.cmd_allowed = true;
        mout.violation_code = 0;

        enforcervars_rank_misc_enf_t misc_backup = rank_misc_enf_vec_[rank];
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastRD);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastWR);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREF);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREFB);
        rank_misc_enf_run_output_enforcer_rankmisc(&rank_misc_enf_vec_[rank],
                                                   &min, &mout);
        rank_misc_enf_vec_[rank] = misc_backup;
        if (!mout.cmd_allowed) {
            return false;
        }
    }

    // Some commands (e.g., PRECHARGE_ALL) may be represented with addr fields = -1.
    // They are not enforceable by our per-bank/per-rank models, so skip them.
    if (!HasValidBankAddress(cmd)) {
        return true;
    }

    // Bank-level speculative check
    uint32_t bank_idx = LinearIndex(config_, cmd.Rank(), cmd.Bankgroup(), cmd.Bank());
    if (bank_idx >= enf_vec_.size()) {
        std::cerr << "ERROR: Bank index " << bank_idx
                  << " out of bounds in Enforce" << std::endl;
        return false;
    }

    inputs_bank_cmd_enf_t bin = {};
    if (!FillBankInput(cmd, enf_vec_[bank_idx], &bin)) {
        return true;
    }

    outputs_bank_cmd_enf_t bout = {};
    bout.cmd_allowed = true;
    bout.violation_code = 0;

    enforcervars_bank_cmd_enf_t bank_backup = enf_vec_[bank_idx];
    // The generated code increments dtimers before evaluating.
    // We manually increment dtimers once per DRAM cycle in AdvanceCycle(),
    // so we pre-decrement here to avoid double-counting and off-by-one stalls.
    DecrementTimer(&enf_vec_[bank_idx].sinceACT);
    DecrementTimer(&enf_vec_[bank_idx].sinceRD);
    DecrementTimer(&enf_vec_[bank_idx].sinceWR);
    DecrementTimer(&enf_vec_[bank_idx].sincePRE);
    bank_cmd_enf_run_output_enforcer_samebank(&enf_vec_[bank_idx], &bin, &bout);
    enf_vec_[bank_idx] = bank_backup;
    if (!bout.cmd_allowed) {
        return false;
    }

    // Rank-level ACT speculative check
    if (cmd.cmd_type == CommandType::ACTIVATE) {
        int r = rank;
        inputs_rank_act_enf_t rin = {};
        rin.cmd_valid = true;
        rin.cmd_type = rank_enf_vec_[r].CMD_ACT;
        rin.bankgroup = static_cast<uint16_t>(cmd.Bankgroup());
        rin.bank = static_cast<uint16_t>(cmd.Bank());

        outputs_rank_act_enf_t rout = {};
        rout.cmd_allowed = true;
        rout.violation_code = 0;

        enforcervars_rank_act_enf_t rank_backup = rank_enf_vec_[r];
        DecrementTimer(&rank_enf_vec_[r].sinceLastACT);
        DecrementTimer(&rank_enf_vec_[r].sinceACT0);
        DecrementTimer(&rank_enf_vec_[r].sinceACT1);
        DecrementTimer(&rank_enf_vec_[r].sinceACT2);
        DecrementTimer(&rank_enf_vec_[r].sinceACT3);
        rank_act_enf_run_output_enforcer_actrank(&rank_enf_vec_[r], &rin, &rout);
        rank_enf_vec_[r] = rank_backup;
        if (!rout.cmd_allowed) {
            return false;
        }
    }

    return true;
}

void EasyRTEAdapter::ObserveIssued(const Command& cmd) {
    if (!cmd.IsValid()) {
        return;
    }

    if (!HasValidRank(cmd, config_.ranks)) {
        return;
    }

    int rank = cmd.Rank();

    // Commit rank-level P8/P9 state updates.
    inputs_rank_misc_enf_t min = {};
    if (FillRankMiscInput(cmd, rank_misc_enf_vec_[rank], &min)) {
        outputs_rank_misc_enf_t mout = {};
        mout.cmd_allowed = true;
        mout.violation_code = 0;
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastRD);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastWR);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREF);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREFB);
        rank_misc_enf_run_output_enforcer_rankmisc(&rank_misc_enf_vec_[rank],
                                                   &min, &mout);
    }

    if (!HasValidBankAddress(cmd)) {
        return;
    }

    uint32_t bank_idx = LinearIndex(config_, cmd.Rank(), cmd.Bankgroup(), cmd.Bank());
    if (bank_idx >= enf_vec_.size()) {
        std::cerr << "ERROR: Bank index " << bank_idx
                  << " out of bounds in ObserveIssued" << std::endl;
        return;
    }

    inputs_bank_cmd_enf_t bin = {};
    if (!FillBankInput(cmd, enf_vec_[bank_idx], &bin)) {
        return;
    }

    // Commit bank-level state update
    outputs_bank_cmd_enf_t bout = {};
    bout.cmd_allowed = true;
    bout.violation_code = 0;
    DecrementTimer(&enf_vec_[bank_idx].sinceACT);
    DecrementTimer(&enf_vec_[bank_idx].sinceRD);
    DecrementTimer(&enf_vec_[bank_idx].sinceWR);
    DecrementTimer(&enf_vec_[bank_idx].sincePRE);
    bank_cmd_enf_run_output_enforcer_samebank(&enf_vec_[bank_idx], &bin, &bout);

    // Commit rank-level ACT state update
    if (cmd.cmd_type == CommandType::ACTIVATE) {
        int r = rank;
        inputs_rank_act_enf_t rin = {};
        rin.cmd_valid = true;
        rin.cmd_type = rank_enf_vec_[r].CMD_ACT;
        rin.bankgroup = static_cast<uint16_t>(cmd.Bankgroup());
        rin.bank = static_cast<uint16_t>(cmd.Bank());
        outputs_rank_act_enf_t rout = {};
        rout.cmd_allowed = true;
        rout.violation_code = 0;
        DecrementTimer(&rank_enf_vec_[r].sinceLastACT);
        DecrementTimer(&rank_enf_vec_[r].sinceACT0);
        DecrementTimer(&rank_enf_vec_[r].sinceACT1);
        DecrementTimer(&rank_enf_vec_[r].sinceACT2);
        DecrementTimer(&rank_enf_vec_[r].sinceACT3);
        rank_act_enf_run_output_enforcer_actrank(&rank_enf_vec_[r], &rin, &rout);
    }
}

void EasyRTEAdapter::AdvanceCycle() {
    // Manual timer advancement for the cycle.
    for (size_t i = 0; i < enf_vec_.size(); ++i) {
        enf_vec_[i].sinceACT++;
        enf_vec_[i].sinceRD++;
        enf_vec_[i].sinceWR++;
        enf_vec_[i].sincePRE++;
    }
    for (int r = 0; r < config_.ranks; r++) {
        rank_enf_vec_[r].sinceLastACT++;
        rank_enf_vec_[r].sinceACT0++;
        rank_enf_vec_[r].sinceACT1++;
        rank_enf_vec_[r].sinceACT2++;
        rank_enf_vec_[r].sinceACT3++;

        rank_misc_enf_vec_[r].sinceLastRD++;
        rank_misc_enf_vec_[r].sinceLastWR++;
        rank_misc_enf_vec_[r].sinceLastREF++;
        rank_misc_enf_vec_[r].sinceLastREFB++;
    }
}

int EasyRTEAdapter::GetViolationType(const Command& cmd) {
    if (!cmd.IsValid()) {
        return 0;
    }

    if (!HasValidRank(cmd, config_.ranks)) {
        return 0;
    }

    int rank = cmd.Rank();

    // First, ask rank-level stream/refresh constraints (P8/P9).
    inputs_rank_misc_enf_t min = {};
    if (FillRankMiscInput(cmd, rank_misc_enf_vec_[rank], &min)) {
        outputs_rank_misc_enf_t mout = {};
        mout.cmd_allowed = true;
        mout.violation_code = 0;
        enforcervars_rank_misc_enf_t backup = rank_misc_enf_vec_[rank];
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastRD);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastWR);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREF);
        DecrementTimer(&rank_misc_enf_vec_[rank].sinceLastREFB);
        rank_misc_enf_run_output_enforcer_rankmisc(&rank_misc_enf_vec_[rank],
                                                   &min, &mout);
        rank_misc_enf_vec_[rank] = backup;
        if (!mout.cmd_allowed && mout.violation_code != 0) {
            return static_cast<int>(mout.violation_code);
        }
    }

    if (!HasValidBankAddress(cmd)) {
        return 0;
    }

    // First, ask the bank-level spec (speculative)
    uint32_t bank_idx = LinearIndex(config_, cmd.Rank(), cmd.Bankgroup(), cmd.Bank());
    if (bank_idx < enf_vec_.size()) {
        inputs_bank_cmd_enf_t bin = {};
        if (FillBankInput(cmd, enf_vec_[bank_idx], &bin)) {
            outputs_bank_cmd_enf_t bout = {};
            bout.cmd_allowed = true;
            bout.violation_code = 0;
            enforcervars_bank_cmd_enf_t backup = enf_vec_[bank_idx];
            DecrementTimer(&enf_vec_[bank_idx].sinceACT);
            DecrementTimer(&enf_vec_[bank_idx].sinceRD);
            DecrementTimer(&enf_vec_[bank_idx].sinceWR);
            DecrementTimer(&enf_vec_[bank_idx].sincePRE);
            bank_cmd_enf_run_output_enforcer_samebank(&enf_vec_[bank_idx], &bin, &bout);
            enf_vec_[bank_idx] = backup;
            if (!bout.cmd_allowed && bout.violation_code != 0) {
                return static_cast<int>(bout.violation_code);
            }
        }
    }

    // Then rank ACT constraints
    if (cmd.cmd_type == CommandType::ACTIVATE) {
        int r = rank;
        outputs_rank_act_enf_t rout = {};
        rout.cmd_allowed = true;
        rout.violation_code = 0;
        inputs_rank_act_enf_t rin = {};
        rin.cmd_valid = true;
        rin.cmd_type = rank_enf_vec_[r].CMD_ACT;
        rin.bankgroup = static_cast<uint16_t>(cmd.Bankgroup());
        rin.bank = static_cast<uint16_t>(cmd.Bank());
        enforcervars_rank_act_enf_t backup = rank_enf_vec_[r];
        DecrementTimer(&rank_enf_vec_[r].sinceLastACT);
        DecrementTimer(&rank_enf_vec_[r].sinceACT0);
        DecrementTimer(&rank_enf_vec_[r].sinceACT1);
        DecrementTimer(&rank_enf_vec_[r].sinceACT2);
        DecrementTimer(&rank_enf_vec_[r].sinceACT3);
        rank_act_enf_run_output_enforcer_actrank(&rank_enf_vec_[r], &rin, &rout);
        rank_enf_vec_[r] = backup;
        if (!rout.cmd_allowed && rout.violation_code != 0) {
            return static_cast<int>(rout.violation_code);
        }
    }

    return 0;
}

} // namespace dramsim3
