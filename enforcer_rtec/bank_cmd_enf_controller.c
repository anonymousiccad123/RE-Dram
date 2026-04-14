#include "F_bank_cmd_enf.h"

// Trivial controller: does nothing. We treat outputs as already set before enforcement.
// The adapter sets outputs_* fields prior to calling bank_cmd_enf_run_via_enforcer.
void bank_cmd_enf_run(inputs_bank_cmd_enf_t* inputs, outputs_bank_cmd_enf_t* outputs) {
    (void)inputs; // unused
    // No changes to outputs; enforcement acts on proposed values.
}
