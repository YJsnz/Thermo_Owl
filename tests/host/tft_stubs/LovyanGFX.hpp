#pragma once
#include <cstdint>

/* Host-only recording sink. Does not model SPI timing or panel electronics. */
namespace lgfx {
using swap565_t = uint16_t;

class Bus_SPI {
public:
    struct Config {
        int spi_host, spi_mode, freq_write, freq_read, spi_3wire, use_lock;
        int dma_channel, pin_sclk, pin_mosi, pin_miso, pin_dc;
    };
    Config config() { return {}; }
    void config(Config) {}
};

class Panel_ST7796 {
public:
    struct Config {
        int pin_cs, pin_rst, pin_busy, panel_width, panel_height;
        int offset_x, offset_y, offset_rotation, readable, invert;
        int rgb_order, dlen_16bit, bus_shared;
    };
    Config config() { return {}; }
    void config(Config) {}
    void setBus(Bus_SPI *) {}
};

class LGFX_Device {
public:
    bool init();
    void setPanel(Panel_ST7796 *) {}
    void setRotation(int) {}
    void pushImage(int x, int y, int width, int height, const swap565_t *pixels);
};
}
