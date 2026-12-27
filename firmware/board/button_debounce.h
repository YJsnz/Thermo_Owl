#ifndef THERMO_BUTTON_DEBOUNCE_H
#define THERMO_BUTTON_DEBOUNCE_H

/* Three consecutive samples at 10 ms intervals confirm a state change. */
typedef struct {
    unsigned int stable;
    unsigned int candidate;
    unsigned int count;
} OwlButtonDebounce;

/* Returns 1 only when stable changes. Input must be 0 or 1. */
int OwlButtonUpdate(OwlButtonDebounce *state, unsigned int pressed);

#endif
