#include <stdio.h>
#include <stdlib.h>
#include "temperature_history.h"
#include "oled_curve.h"

/* Export the same page buffer used on the board for offline preview. */
int main(int argc, char **argv)
{
    static OwlTemperatureHistory history;
    static uint8_t frame[OWL_OLED_BYTES];
    if (argc != 2) return 2;
    OwlSeedSimulation(&history);
    OwlRenderSimulatedCurve(frame, &history, OWL_WINDOW_SECONDS);
    FILE *output = fopen(argv[1], "wb");
    if (!output) return 1;
    int ok = fwrite(frame, 1, sizeof(frame), output) == sizeof(frame);
    if (fclose(output) != 0) ok = 0;
    return ok ? 0 : 1;
}
