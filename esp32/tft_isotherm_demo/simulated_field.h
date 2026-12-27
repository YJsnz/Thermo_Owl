#ifndef OWL_SIMULATED_FIELD_H
#define OWL_SIMULATED_FIELD_H

#include <stdint.h>

/* The displayed map is 30 by 20 cells, each 12 pixels wide and high. */
#define OWL_FIELD_COLS 31
#define OWL_FIELD_ROWS 21
#define OWL_FIELD_CELL 12
#define OWL_FIELD_MIN 2000
#define OWL_FIELD_MAX 3200

typedef struct {
    int16_t centi_c[OWL_FIELD_ROWS][OWL_FIELD_COLS];
} OwlSimulatedField;

#ifdef __cplusplus
extern "C" {
#endif

/* Phase is a frame number. Values are synthetic, in hundredths of a degree. */
void OwlGenerateField(OwlSimulatedField *field, uint32_t phase);
int OwlFieldAt(const OwlSimulatedField *field, int x, int y);

#ifdef __cplusplus
}
#endif

#endif
