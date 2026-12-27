#include "ssd1309.h"
#include <string.h>

int OwlSsd1309Refresh(OwlSsd1309 *display, const uint8_t frame[OWL_SSD1309_BYTES])
{
    if (!display || !display->write || !frame) return -1;
    for (unsigned int page = 0; page < OWL_SSD1309_PAGES; ++page) {
        const uint8_t *source = frame + page * OWL_SSD1309_WIDTH;
        uint8_t *previous = display->previous + page * OWL_SSD1309_WIDTH;
        uint8_t mask = (uint8_t)(1u << page);
        if ((display->valid_pages & mask) && memcmp(source, previous, OWL_SSD1309_WIDTH) == 0)
            continue;
        /* A partial transfer cannot be trusted on the next refresh. */
        display->valid_pages &= (uint8_t)~mask;
        uint8_t address[] = {0x00, (uint8_t)(0xB0u | page), 0x00, 0x10};
        if (display->write(display->context, address, sizeof(address)) != 0) return -1;
        for (unsigned int column = 0; column < OWL_SSD1309_WIDTH; column += 32u) {
            uint8_t packet[33] = {0x40};
            memcpy(packet + 1, source + column, 32);
            if (display->write(display->context, packet, sizeof(packet)) != 0) return -1;
        }
        memcpy(previous, source, OWL_SSD1309_WIDTH);
        display->valid_pages |= mask;
    }
    return 0;
}

int OwlSsd1309Init(OwlSsd1309 *display, OwlOledWrite write, void *context)
{
    /* SSD1309, 128x64, page addressing, external module supply configuration. */
    static const uint8_t setup[] = {
        0x00, 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40,
        0x20, 0x02, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0x7F,
        0xD9, 0x22, 0xDB, 0x20, 0xA4, 0xA6, 0x2E
    };
    static const uint8_t on[] = {0x00, 0xAF};
    static const uint8_t blank[OWL_SSD1309_BYTES] = {0};
    if (!display || !write) return -1;
    display->write = write;
    display->context = context;
    display->valid_pages = 0;
    if (write(context, setup, sizeof(setup)) != 0 ||
        OwlSsd1309Refresh(display, blank) != 0 ||
        write(context, on, sizeof(on)) != 0) {
        display->valid_pages = 0;
        return -1;
    }
    return 0;
}
