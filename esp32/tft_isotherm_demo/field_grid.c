#include "field_grid.h"
#include <string.h>

bool OwlFieldSubmit(OwlFieldInbox *box, const int16_t *values, size_t count,
                    const uint8_t *mask, size_t bytes, uint32_t version,
                    uint32_t first_ms, uint32_t last_ms, uint16_t done, uint16_t total)
{
    if (!box || !values || !mask || count != OWL_FIELD_POINTS || bytes != OWL_MASK_BYTES ||
        !total || done > total || last_ms - first_ms > INT32_MAX)
        return false;
    uint32_t delta = version - box->pending.version;
    if (box->seen && (!delta || delta > INT32_MAX)) return false;
    OwlField *f = &box->pending;
    memcpy(f->centi_c, values, sizeof(f->centi_c));
    memcpy(f->valid, mask, sizeof(f->valid));
    f->version = version;
    f->first_ms = first_ms;
    f->last_ms = last_ms;
    f->done = done;
    f->total = total;
    f->simulated = false;
    box->ready = box->seen = true;
    return true;
}

bool OwlFieldTake(OwlFieldInbox *box, OwlField *display)
{
    if (!box || !display || !box->ready) return false;
    *display = box->pending;
    box->ready = false;
    return true;
}

static bool Valid(const OwlField *f, int i)
{
    return (f->valid[i / 8] & (1u << (i % 8))) != 0;
}

bool OwlCellCovered(const OwlField *f, int col, int row)
{
    if (!f || col < 0 || col >= OWL_FIELD_COLS - 1 || row < 0 || row >= OWL_FIELD_ROWS - 1)
        return false;
    int i = row * OWL_FIELD_COLS + col;
    return Valid(f, i) && Valid(f, i + 1) &&
           Valid(f, i + OWL_FIELD_COLS) && Valid(f, i + OWL_FIELD_COLS + 1);
}

int OwlFieldAt(const OwlField *field, int x, int y)
{
    const int w = (OWL_FIELD_COLS - 1) * OWL_FIELD_CELL;
    const int h = (OWL_FIELD_ROWS - 1) * OWL_FIELD_CELL;
    if (!field || x < 0 || y < 0 || x > w || y > h) return OWL_FIELD_MIN;
    int col = x / OWL_FIELD_CELL, row = y / OWL_FIELD_CELL;
    if (col == OWL_FIELD_COLS - 1) --col;
    if (row == OWL_FIELD_ROWS - 1) --row;
    int fx = x - col * OWL_FIELD_CELL, fy = y - row * OWL_FIELD_CELL;
    int a = field->centi_c[row][col] * (OWL_FIELD_CELL - fx)
          + field->centi_c[row][col + 1] * fx;
    int b = field->centi_c[row + 1][col] * (OWL_FIELD_CELL - fx)
          + field->centi_c[row + 1][col + 1] * fx;
    return (a * (OWL_FIELD_CELL - fy) + b * fy) / (OWL_FIELD_CELL * OWL_FIELD_CELL);
}
