#pragma once

#include <cstdint>
#include <cassert>
#include <vector>
#include "../src/common.h"      // Command, CommandType
#include "../src/configuration.h" // Config

// Include generated enforcer header (user must generate first): F_bank_cmd_enf.h
extern "C" {
#include "F_bank_cmd_enf.h"
#include "F_rank_act_enf.h"
#include "F_rank_misc_enf.h"
}

namespace dramsim3 {

class EasyRTEAdapter {
public:
    explicit EasyRTEAdapter(const Config& config);

    // Load a proposed command into enforcer instance for (rank,bg,bank)
    void ProposeCommand(const Command& cmd);

    // Run enforcer; returns true if command remains valid
    bool Enforce(const Command& cmd);

    // Notify adapter that command was actually issued so timers reset
    void ObserveIssued(const Command& cmd);

    // Advance timers for a cycle when no command is proposed/issued
    void AdvanceCycle();

    // Get the type of violation that occurred
    int GetViolationType(const Command& cmd);

private:
    const Config& config_;
    // One enforcer instance per physical bank
    std::vector<enforcervars_bank_cmd_enf_t> enf_vec_;
    std::vector<inputs_bank_cmd_enf_t> in_vec_;  // unused but required by API
    std::vector<outputs_bank_cmd_enf_t> out_vec_;

    // One rank-level enforcer per rank
    std::vector<enforcervars_rank_act_enf_t> rank_enf_vec_;
    std::vector<inputs_rank_act_enf_t> rank_in_vec_;
    std::vector<outputs_rank_act_enf_t> rank_out_vec_;

    // One rank-level stream/refresh enforcer per rank (P8/P9)
    std::vector<enforcervars_rank_misc_enf_t> rank_misc_enf_vec_;
    std::vector<inputs_rank_misc_enf_t> rank_misc_in_vec_;
    std::vector<outputs_rank_misc_enf_t> rank_misc_out_vec_;
};

} // namespace dramsim3
