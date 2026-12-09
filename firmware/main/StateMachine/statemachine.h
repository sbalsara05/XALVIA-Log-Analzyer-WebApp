/*
 * statemachine.h
 *
 *  Created on: 15-Mar-2024
 *      Author: root
 *
 *  Revised: fixed-pool implementation — no heap allocation.
 */

#ifndef MAIN_STATEMACHINE_STATEMACHINE_H_
#define MAIN_STATEMACHINE_STATEMACHINE_H_

#include <stdbool.h>
#include <stdint.h>

/** Maximum number of states that can be registered per machine. */
#define SM_MAX_STATES   16

struct State {
    int   index;
    void (*stateLogic)(void);
};

struct StateMachine {
    struct State  _pool[SM_MAX_STATES];       /**< Static storage — no heap needed  */
    struct State *stateList[SM_MAX_STATES];   /**< Pointers into _pool              */
    int     currentState;
    bool    executeOnce;                       /**< True on first run after transition */
    int     numStates;
};

/**
 * @brief Initialise and return a pointer to the single static state machine.
 *
 * If called more than once the existing instance is reset and reused.
 * Only one concurrent instance is supported (sufficient for this application).
 */
struct StateMachine *createStateMachine(void);

/**
 * @brief Reset the state machine (no memory to free in the fixed-pool version).
 */
void destroyStateMachine(struct StateMachine *machine);

/**
 * @brief Register a new state and return its handle.
 *
 * States are assigned sequential indices starting at 0 in the order they are added.
 * Returns NULL if SM_MAX_STATES would be exceeded.
 */
struct State *addState(struct StateMachine *machine, void (*functionPointer)(void));

/**
 * @brief Transition to a state by pointer, setting executeOnce = true.
 */
struct State *transitionToState(struct StateMachine *machine, struct State *state);

/**
 * @brief Transition to a state by index.  Returns new current index, or
 *        the unchanged index if @p index is out of range.
 */
int transitionToStateIndex(struct StateMachine *machine, int index);

/**
 * @brief Execute one tick of the state machine (calls the active state's logic).
 */
void run(struct StateMachine *machine);

#endif /* MAIN_STATEMACHINE_STATEMACHINE_H_ */
