#ifndef OWL_FIELD_GRID_H
#define OWL_FIELD_GRID_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

/* The displayed map is 30 by 20 cells, each 12 pixels wide and high. */
#define OWL_FIELD_COLS 31
#define OWL_FIELD_ROWS 21
#define OWL_FIELD_CELL 12
#define OWL_FIELD_MIN 2000
#define OWL_FIELD_MAX 3200

#define OWL_FIELD_POINTS (OWL_FIELD_COLS * OWL_FIELD_ROWS)
#define OWL_MASK_BYTES ((OWL_FIELD_POINTS + 7) / 8)

/* Rows run from the floor origin upward. Validity uses bit (i % 8), LSB first. */
typedef struct {
    int16_t centi_c[OWL_FIELD_ROWS][OWL_FIELD_COLS];
    uint8_t valid[OWL_MASK_BYTES];
    uint32_t version, first_ms, last_ms;
    uint16_t done, total;
    bool simulated;
} OwlField;

typedef struct {
    OwlField pending;
    bool seen, ready;
} OwlFieldInbox;

#ifdef __cplusplus
extern "C" {
#endif

/* Single owner. Feed complete, decoded grid snapshots between SPI tiles.
 * Reset the inbox on an authenticated session change, never on a stale packet. */
bool OwlFieldSubmit(OwlFieldInbox *box, const int16_t *values, size_t count,
                    const uint8_t *mask, size_t bytes, uint32_t version,
                    uint32_t first_ms, uint32_t last_ms, uint16_t done, uint16_t total);
bool OwlFieldTake(OwlFieldInbox *box, OwlField *display);
bool OwlCellCovered(const OwlField *field, int col, int row);
int OwlFieldAt(const OwlField *field, int x, int y);

#ifdef __cplusplus
}
#endif
#endif
