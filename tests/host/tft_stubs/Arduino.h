#pragma once
#include <cstdint>
#include <cassert>

enum { HIGH = 1, OUTPUT = 1, SPI3_HOST = 3, SPI_DMA_CH_AUTO = 0 };
static uint32_t clock_ms, yields;
static bool cs_high;
static struct {
    void begin(unsigned baud) { assert(baud == 115200); }
    void println(const char *) {}
} Serial;

inline uint32_t millis() { return clock_ms; }
inline void delay(uint32_t ms) { clock_ms += ms; }
inline void yield() { ++yields; }
inline void pinMode(int, int mode) { assert(mode == OUTPUT); }
inline void digitalWrite(int, int state) { cs_high = state == HIGH; }

#ifdef OWL_DISPLAY_UART
#include <deque>
enum { SERIAL_8N1 = 1 };
static struct {
    std::deque<uint8_t> input;
    void begin(unsigned baud, int mode, int rx, int tx) {
        assert(baud == 115200 && mode == SERIAL_8N1);
        assert(rx == OWL_DISPLAY_RX && tx == OWL_DISPLAY_TX);
    }
    int available() const { return int(input.size()); }
    int read() {
        if (input.empty()) return -1;
        int b = input.front();
        input.pop_front();
        return b;
    }
} Serial2;
#endif
