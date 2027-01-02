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
#define OWL_MAP_CELLS ((OWL_FIELD_COLS - 1) * (OWL_FIELD_ROWS - 1))

/* Same origin as the temperature grid. One value per cell, not per vertex.
 * INT16_MIN = no difference, 255 = no confidence/risk. */
typedef struct {
    int16_t difference[OWL_MAP_CELLS]; /* current minus reference, 0.01 C */
    uint8_t confidence[OWL_MAP_CELLS]; /* 0..100 percent */
    uint8_t risk[OWL_MAP_CELLS];       /* 0 safe, 1 watch, 2 risk */
} OwlMapCells;

/* Rows run from the floor origin upward. Validity uses bit (i % 8), LSB first. */
typedef struct {
    int16_t centi_c[OWL_FIELD_ROWS][OWL_FIELD_COLS];
    uint8_t valid[OWL_MASK_BYTES];
    uint32_t version, first_ms, last_ms;
    uint16_t done, total;
    bool simulated;
    uint16_t width_px, height_px; /* both zero for the original 360x240 layout */
    bool has_cells;
    OwlMapCells cells;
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
/* Physical extents of this grid, in millimetres. Optional cells belong to this version. */
bool OwlFieldSubmitMap(OwlFieldInbox *box, const int16_t *values, size_t count,
                       const uint8_t *mask, size_t bytes, uint32_t version,
                       uint32_t first_ms, uint32_t last_ms, uint16_t done, uint16_t total,
                       uint16_t width_mm, uint16_t height_mm, const OwlMapCells *cells);
void OwlMapCellsInit(OwlMapCells *cells);
bool OwlCellCovered(const OwlField *field, int col, int row);
int OwlFieldAt(const OwlField *field, int x, int y);

#ifdef __cplusplus
}
#endif
#endif
