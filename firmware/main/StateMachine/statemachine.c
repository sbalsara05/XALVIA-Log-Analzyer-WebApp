/**
 * @file statemachine.c
 * @brief Fixed-pool state machine — no heap allocation.
 *
 * Key improvements over the original malloc-based version:
 *   - All storage is a single static struct; malloc/realloc/free removed.
 *   - The 'static int count' bug (shared across all machine instances) is
 *     fixed: the index is derived from machine->numStates at add time.
 *   - Allocation failure cannot silently corrupt state.
 *   - destroyStateMachine() is now a safe reset with no dangling pointers.
 */

#include "StateMachine/statemachine.h"
#include <stddef.h>
#include <string.h>
#include <stdio.h>

/* Single static instance — only one state machine is needed for this app. */
static struct StateMachine s_machine;
static bool                s_in_use = false;

/* -------------------------------------------------------------------------
 * createStateMachine
 * ---------------------------------------------------------------------- */
struct StateMachine *createStateMachine(void)
{
    if (s_in_use) {
        printf("[SM] WARNING: createStateMachine called again — resetting existing instance\n");
    }
    memset(&s_machine, 0, sizeof(s_machine));
    s_machine.currentState = -1;
    s_machine.executeOnce  = true;
    s_machine.numStates    = 0;
    s_in_use               = true;
    return &s_machine;
}

/* -------------------------------------------------------------------------
 * destroyStateMachine
 * ---------------------------------------------------------------------- */
void destroyStateMachine(struct StateMachine *machine)
{
    if (machine == NULL) return;
    /* No heap to release — just zero the struct and mark it available. */
    memset(machine, 0, sizeof(*machine));
    machine->currentState = -1;
    s_in_use = false;
}

/* -------------------------------------------------------------------------
 * addState
 * ---------------------------------------------------------------------- */
struct State *addState(struct StateMachine *machine, void (*functionPointer)(void))
{
    if (machine == NULL) return NULL;

    if (machine->numStates >= SM_MAX_STATES) {
        printf("[SM] ERROR: addState — SM_MAX_STATES (%d) exceeded\n", SM_MAX_STATES);
        return NULL;
    }

    /* Carve the next slot out of the static pool. */
    struct State *s  = &machine->_pool[machine->numStates];
    s->stateLogic    = functionPointer;
    s->index         = machine->numStates;   /* Index == insertion order; no shared counter */

    machine->stateList[machine->numStates] = s;
    machine->numStates++;
    return s;
}

/* -------------------------------------------------------------------------
 * transitionToState
 * ---------------------------------------------------------------------- */
struct State *transitionToState(struct StateMachine *machine, struct State *state)
{
    if (machine == NULL || state == NULL) return NULL;
    machine->currentState = state->index;
    machine->executeOnce  = true;
    return state;
}

/* -------------------------------------------------------------------------
 * transitionToStateIndex
 * ---------------------------------------------------------------------- */
int transitionToStateIndex(struct StateMachine *machine, int index)
{
    if (machine == NULL) return -1;
    if (index < 0 || index >= machine->numStates) {
        printf("[SM] WARNING: transitionToStateIndex — index %d out of range\n", index);
        return machine->currentState;
    }
    machine->currentState = index;
    machine->executeOnce  = true;
    return index;
}

/* -------------------------------------------------------------------------
 * run
 * ---------------------------------------------------------------------- */
void run(struct StateMachine *machine)
{
    if (machine == NULL || machine->numStates == 0) return;

    /* Boot into state 0 on first call. */
    if (machine->currentState < 0) {
        machine->currentState = 0;
    }

    int prev_state = machine->currentState;

    /* Execute the active state's logic.  The logic may call
     * transitionToState(), changing machine->currentState.           */
    machine->stateList[machine->currentState]->stateLogic();

    /* If no transition occurred, clear the one-shot flag so the next
     * tick sees executeOnce == false (steady-state behaviour).
     * If a transition DID occur, transitionToState() already set
     * executeOnce = true, giving the new state its init call.        */
    if (machine->currentState == prev_state) {
        machine->executeOnce = false;
    }
}
