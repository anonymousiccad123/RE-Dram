#include "bankstate.h"

namespace dramsim3 {

static inline uint64_t BugSignature(const Command& cmd,
                                    CommandType required_type,
                                    int open_row,
                                    int row_hits) {
    uint64_t sig = static_cast<uint64_t>(cmd.hex_addr);
    sig ^= (static_cast<uint64_t>(cmd.Rank() & 0xff) << 56);
    sig ^= (static_cast<uint64_t>(cmd.Bankgroup() & 0xff) << 48);
    sig ^= (static_cast<uint64_t>(cmd.Bank() & 0xff) << 40);
    sig ^= (static_cast<uint64_t>(cmd.Row() & 0xffff) << 16);
    sig ^= (static_cast<uint64_t>(open_row & 0xffff) << 2);
    sig ^= static_cast<uint64_t>(row_hits & 0x3f);
    sig ^= static_cast<uint64_t>(static_cast<int>(required_type) & 0xf);
    return sig;
}

BankState::BankState()
    : state_(State::CLOSED),
      cmd_timing_(static_cast<int>(CommandType::SIZE)),
      open_row_(-1),
      row_hit_count_(0) {
    cmd_timing_[static_cast<int>(CommandType::READ)] = 0;
    cmd_timing_[static_cast<int>(CommandType::READ_PRECHARGE)] = 0;
    cmd_timing_[static_cast<int>(CommandType::WRITE)] = 0;
    cmd_timing_[static_cast<int>(CommandType::WRITE_PRECHARGE)] = 0;
    cmd_timing_[static_cast<int>(CommandType::ACTIVATE)] = 0;
    cmd_timing_[static_cast<int>(CommandType::PRECHARGE)] = 0;
    cmd_timing_[static_cast<int>(CommandType::REFRESH)] = 0;
    cmd_timing_[static_cast<int>(CommandType::SREF_ENTER)] = 0;
    cmd_timing_[static_cast<int>(CommandType::SREF_EXIT)] = 0;
}


Command BankState::GetReadyCommand(const Command& cmd, uint64_t clk,
                                   const Config& config) const {
    CommandType required_type = CommandType::SIZE;
    switch (state_) {
        case State::CLOSED:
            switch (cmd.cmd_type) {
                case CommandType::READ:
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE:
                case CommandType::WRITE_PRECHARGE:
                    // BUG: allow RD/WR while CLOSED (skips ACT)
                    if (config.inject_bug_rw_before_act &&
                        config.ShouldInjectBug(
                            BugSignature(cmd, cmd.cmd_type, open_row_, row_hit_count_),
                            clk, 1)) {
                        required_type = cmd.cmd_type;
                    } else {
                        required_type = CommandType::ACTIVATE;
                    }
                    break;
                case CommandType::REFRESH:
                case CommandType::REFRESH_BANK:
                case CommandType::SREF_ENTER:
                    required_type = cmd.cmd_type;
                    break;
                default:
                    std::cerr << "Unknown type!" << std::endl;
                    AbruptExit(__FILE__, __LINE__);
                    break;
            }
            break;
        case State::OPEN:
            switch (cmd.cmd_type) {
                case CommandType::READ:
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE:
                case CommandType::WRITE_PRECHARGE:
                    if (cmd.Row() == open_row_) {
                        required_type = cmd.cmd_type;
                    } else {
                        // BUG: allow access to another row without PRE
                        if (config.inject_bug_wrong_row &&
                            config.ShouldInjectBug(
                                BugSignature(cmd, cmd.cmd_type, open_row_, row_hit_count_),
                                clk, 10)) {
                            required_type = cmd.cmd_type;
                        } else {
                            required_type = CommandType::PRECHARGE;
                        }
                    }
                    break;
                case CommandType::REFRESH:
                case CommandType::REFRESH_BANK:
                case CommandType::SREF_ENTER:
                    required_type = CommandType::PRECHARGE;
                    break;
                default:
                    std::cerr << "Unknown type!" << std::endl;
                    AbruptExit(__FILE__, __LINE__);
                    break;
            }
            break;
        case State::SREF:
            switch (cmd.cmd_type) {
                case CommandType::READ:
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE:
                case CommandType::WRITE_PRECHARGE:
                    required_type = CommandType::SREF_EXIT;
                    break;
                default:
                    std::cerr << "Unknown type!" << std::endl;
                    AbruptExit(__FILE__, __LINE__);
                    break;
            }
            break;
        case State::PD:
        case State::SIZE:
            std::cerr << "In unknown state" << std::endl;
            AbruptExit(__FILE__, __LINE__);
            break;
    }

    if (required_type != CommandType::SIZE) {
        uint64_t ready_clk = cmd_timing_[static_cast<int>(required_type)];
        bool allow_early = false;
        if (clk < ready_clk) {
            const uint64_t sig =
                BugSignature(cmd, required_type, open_row_, row_hit_count_);
            if (state_ == State::CLOSED && cmd.cmd_type == CommandType::ACTIVATE &&
                config.inject_bug_reactivate) {
                allow_early = config.ShouldInjectBug(sig, clk, 4);
            } else if (state_ == State::OPEN && cmd.cmd_type == CommandType::PRECHARGE) {
                if (config.inject_bug_tras || config.inject_bug_pre_recovery) {
                    allow_early = config.ShouldInjectBug(sig, clk, 5);
                }
            } else if (state_ == State::OPEN && cmd.Row() == open_row_ &&
                       (cmd.cmd_type == CommandType::READ ||
                        cmd.cmd_type == CommandType::READ_PRECHARGE ||
                        cmd.cmd_type == CommandType::WRITE ||
                        cmd.cmd_type == CommandType::WRITE_PRECHARGE)) {
                if (config.inject_bug_trcd) {
                    allow_early = config.ShouldInjectBug(sig, clk, 2);
                } else if (config.inject_bug_tccd && row_hit_count_ > 0) {
                    allow_early = config.ShouldInjectBug(sig, clk, 8);
                } else if (config.inject_bug_turnaround && row_hit_count_ > 0) {
                    allow_early = config.ShouldInjectBug(sig, clk, 9);
                }
            } else if ((required_type == CommandType::REFRESH ||
                        required_type == CommandType::REFRESH_BANK) &&
                       config.inject_bug_refresh) {
                allow_early = config.ShouldInjectBug(sig, clk, 11);
            }
        }

        if (clk >= ready_clk || allow_early) {
            return Command(required_type, cmd.addr, cmd.hex_addr);
        }
    }
    return Command();
}

void BankState::UpdateState(const Command& cmd, const Config& config) {
    switch (state_) {
        case State::OPEN:
            switch (cmd.cmd_type) {
                case CommandType::READ:
                case CommandType::WRITE:
                    row_hit_count_++;
                    break;
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE_PRECHARGE:
                case CommandType::PRECHARGE:
                    state_ = State::CLOSED;
                    open_row_ = -1;
                    row_hit_count_ = 0;
                    break;
                case CommandType::ACTIVATE:
                case CommandType::REFRESH:
                case CommandType::REFRESH_BANK:
                case CommandType::SREF_ENTER:
                case CommandType::SREF_EXIT:
                default:
                    AbruptExit(__FILE__, __LINE__);
            }
            break;
        case State::CLOSED:
            switch (cmd.cmd_type) {
                case CommandType::REFRESH:
                case CommandType::REFRESH_BANK:
                    break;
                case CommandType::ACTIVATE:
                    state_ = State::OPEN;
                    open_row_ = cmd.Row();
                    break;
                case CommandType::SREF_ENTER:
                    state_ = State::SREF;
                    break;
                case CommandType::READ:
                case CommandType::WRITE:
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE_PRECHARGE:
                    // BUG: tolerate illegal RD/WR while CLOSED so we can test the enforcer.
                    if (config.inject_bug_rw_before_act) {
                        // Keep bank CLOSED; do not change open_row_.
                        break;
                    }
                    [[fallthrough]];
                case CommandType::PRECHARGE:
                case CommandType::SREF_EXIT:
                default:
                    std::cout << cmd << std::endl;
                    AbruptExit(__FILE__, __LINE__);
            }
            break;
        case State::SREF:
            switch (cmd.cmd_type) {
                case CommandType::SREF_EXIT:
                    state_ = State::CLOSED;
                    break;
                case CommandType::READ:
                case CommandType::WRITE:
                case CommandType::READ_PRECHARGE:
                case CommandType::WRITE_PRECHARGE:
                case CommandType::ACTIVATE:
                case CommandType::PRECHARGE:
                case CommandType::REFRESH:
                case CommandType::REFRESH_BANK:
                case CommandType::SREF_ENTER:
                default:
                    AbruptExit(__FILE__, __LINE__);
            }
            break;
        default:
            AbruptExit(__FILE__, __LINE__);
    }
    return;
}

void BankState::UpdateTiming(CommandType cmd_type, uint64_t time) {
    cmd_timing_[static_cast<int>(cmd_type)] =
        std::max(cmd_timing_[static_cast<int>(cmd_type)], time);
    return;
}

}  // namespace dramsim3
