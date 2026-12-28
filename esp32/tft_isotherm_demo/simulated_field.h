#ifndef OWL_SIMULATED_FIELD_H
#define OWL_SIMULATED_FIELD_H
#include "field_grid.h"

typedef OwlField OwlSimulatedField;
#ifdef __cplusplus
extern "C" {
#endif
void OwlGenerateField(OwlSimulatedField *field, uint32_t phase);
#ifdef __cplusplus
}
#endif
#endif
