#include "button_debounce.h"

int OwlButtonUpdate(OwlButtonDebounce *state, unsigned int pressed)
{
    if (pressed != state->candidate) {
        state->candidate = pressed;
        state->count = 1;
    } else if (state->count < 3) {
        state->count++;
    }
    if (state->count == 3 && state->stable != state->candidate) {
        state->stable = state->candidate;
        return 1;
    }
    return 0;
}
