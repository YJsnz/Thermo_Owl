#include "simulated_field.h"
#include <string.h>

static int Triangle(uint32_t phase, int period, int amplitude)
{
    int p = (int)(phase % (uint32_t)period);
    if (p > period / 2) p = period - p;
    return p * amplitude / (period / 2);
}

void OwlGenerateField(OwlSimulatedField *field, uint32_t phase)
{
    if (!field) return;
    memset(field, 0, sizeof(*field));
    field->version = phase;
    field->simulated = true;
    field->total = OWL_FIELD_POINTS;
    field->done = (uint16_t)(390 + Triangle(phase, 48, 261));
    int ax = 7 + Triangle(phase, 64, 13);
    int ay = 5 + Triangle(phase + 12u, 48, 8);
    int bx = 24 - Triangle(phase + 7u, 80, 10);
    int by = 15 - Triangle(phase + 3u, 56, 7);
    for (int y = 0; y < OWL_FIELD_ROWS; ++y) {
        for (int x = 0; x < OWL_FIELD_COLS; ++x) {
            int dx = x - ax, dy = y - ay;
            int ex = x - bx, ey = y - by;
            int t = 2070 + 1050 * 18 / (18 + dx * dx + dy * dy)
                         + 720 * 12 / (12 + ex * ex + ey * ey);
            if (t > OWL_FIELD_MAX) t = OWL_FIELD_MAX;
            int i = y * OWL_FIELD_COLS + x;
            if (i < field->done && !(x < 5 && y < 6))
                field->valid[i / 8] |= (uint8_t)(1u << (i % 8));
            field->centi_c[y][x] = (int16_t)t;
        }
    }
}
