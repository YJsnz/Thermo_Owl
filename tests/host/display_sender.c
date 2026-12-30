/* Host substitute for the Hi3861 producer. No serial device is opened here. */
#include "display_wire.h"
#include "simulated_field.h"
#include <stdio.h>
#include <stdlib.h>

static size_t Save(void *ctx, const uint8_t *packet, size_t size)
{
    return fwrite(packet, 1, size, (FILE *)ctx);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 1;
    static OwlWireTx tx;
    static OwlField sample;
    tx.session = (uint32_t)strtoul(argv[1], NULL, 10);
    FILE *fp = fopen(argv[2], "wb");
    if (!fp) return 2;
    for (unsigned i = 1; i <= 6; ++i) {
        OwlGenerateField(&sample, i);
        sample.first_ms = i * 1000;
        sample.last_ms = sample.first_ms + 500;
        OwlWireView view = {(uint8_t)((i-1)%3), (uint8_t)(i%2), i==4};
        if (!OwlWireQueue(&tx, &sample, 900, 600, view)) return 3;
        while (tx.queued || tx.sent != tx.used)
            if (!OwlWireWrite(&tx, true, false, Save, fp)) return 4;
    }
    return fclose(fp) != 0;
}
