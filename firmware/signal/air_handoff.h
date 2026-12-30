#ifndef OWL_AIR_HANDOFF_H
#define OWL_AIR_HANDOFF_H

#include "cusum.h"

/* Only a new sampling slot can produce a measurement or a missing step. */
typedef enum { OWL_AIR_SKIP, OWL_AIR_MISSING, OWL_AIR_MEASURE } OwlAirAction;

typedef struct {
    OwlSignalResult signal;
    OwlAirAction action;
    double temp_c; /* valid only for OWL_AIR_MEASURE */
} OwlAirResult;

typedef struct {
    OwlCusum detector;
    uint32_t seq, time_ms; /* last consumed slot, including missing slots */
    bool seen;
} OwlAirHandoff;

bool OwlAirInit(OwlAirHandoff *air, const OwlCusumConfig *config, uint32_t boot_id);
OwlAirResult OwlAirStep(OwlAirHandoff *air, OwlSample raw, uint32_t now_ms);

#endif
