#include "F_rank_act_enf.h"

// Trivial controller: does nothing. The adapter treats outputs as already set.
void rank_act_enf_run(inputs_rank_act_enf_t* inputs, outputs_rank_act_enf_t* outputs) {
    (void)inputs;
    (void)outputs;
}
