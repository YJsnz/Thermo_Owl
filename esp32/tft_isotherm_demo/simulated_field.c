#include "simulated_field.h"

static int Triangle(uint32_t phase, int period, int amplitude)
{
    int p = (int)(phase % (uint32_t)period);
    if (p > period / 2) p = period - p;
    return p * amplitude / (period / 2);
}

void OwlGenerateField(OwlSimulatedField *field, uint32_t phase)
{
    if (!field) return;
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
            field->centi_c[y][x] = (int16_t)t;
        }
    }
}

int OwlFieldAt(const OwlSimulatedField *field, int x, int y)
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
