#include <assert.h>
#include <string.h>
#include "ssd1309.h"

typedef struct {
    unsigned int calls, fail_at, page, column;
    uint8_t memory[OWL_SSD1309_BYTES];
    int on, vcomh;
} Bus;

static int Write(void *context, const uint8_t *bytes, size_t length)
{
    Bus *bus = context;
    if (++bus->calls == bus->fail_at) return -1;
    assert(length >= 2);
    if (bytes[0] == 0x40) {
        assert(bus->page < 8 && bus->column + length - 1 <= 128);
        memcpy(bus->memory + bus->page * 128 + bus->column, bytes + 1, length - 1);
        bus->column += (unsigned int)(length - 1);
    } else {
        assert(bytes[0] == 0);
        for (size_t i = 1; i + 1 < length; ++i) {
            if (bytes[i] == 0xDB) bus->vcomh = bytes[i + 1];
        }
        if (length == 4 && (bytes[1] & 0xF8) == 0xB0) {
            bus->page = bytes[1] & 7;
            bus->column = (bytes[2] & 15) | ((bytes[3] & 15) << 4);
        } else if (length == 2 && bytes[1] == 0xAF) {
            bus->on = 1;
        }
    }
    return 0;
}

int main(void)
{
    Bus bus = {0};
    OwlSsd1309 display;
    uint8_t frame[OWL_SSD1309_BYTES] = {0};
    assert(OwlSsd1309Init(&display, Write, &bus) == 0);
    assert(bus.on && bus.vcomh == 0x34 && display.valid_pages == 255);
    unsigned int calls = bus.calls;
    assert(OwlSsd1309Refresh(&display, frame) == 0 && bus.calls == calls);
    frame[128 + 42] = 0x80;
    bus.fail_at = bus.calls + 3;
    assert(OwlSsd1309Refresh(&display, frame) != 0);
    assert(!(display.valid_pages & 2));
    bus.fail_at = 0;
    assert(OwlSsd1309Refresh(&display, frame) == 0);
    assert(memcmp(bus.memory, frame, sizeof(frame)) == 0);
    Bus failed = {0};
    failed.fail_at = 2;
    assert(OwlSsd1309Init(&display, Write, &failed) != 0);
    assert(!failed.on && display.valid_pages == 0);
    return 0;
}
