#include <cstdio>
#include <ctime>
#include <cstring>
#include "tft_isotherm_demo.ino"

static OwlWireTx tx;
static OwlField sample;
static unsigned tiles, longest;
static uint8_t marks[3][2];
static size_t capacity = 7;

bool lgfx::LGFX_Device::init() { return cs_high; }

void lgfx::LGFX_Device::pushImage(int x, int y, int w, int h, const swap565_t *pixels)
{
    assert(x == 0 && w == 480 && h == 8 && y == int(tiles % 40) * 8);
    if (y == 16) {
        auto *p = reinterpret_cast<const uint8_t *>(pixels);
        for (unsigned i = 0; i < 3; ++i) std::memcpy(marks[i], p + 2*(310+i*12), 2);
    }
    ++tiles;
}

static size_t Write(void *, const uint8_t *p, size_t n)
{
    assert(n <= 128);
    if (n > longest) longest = unsigned(n);
    n = n < capacity ? n : capacity;
    Serial2.input.insert(Serial2.input.end(), p, p+n);
    return n;
}

static void Queue(uint32_t v)
{
    OwlGenerateField(&sample, v);
    assert(OwlWireQueue(&tx, &sample, 900, 600, {1, OWL_TFT_LINES, 0}));
}

static void Drain()
{
    for (int i = 0; i < 800 && (tx.queued || tx.sent < tx.used); ++i)
        assert(OwlWireWrite(&tx, tx.used == tx.sent, false, Write, nullptr));
    assert(!tx.queued && tx.used == tx.sent);
}

static void Pump()
{
    for (int i = 0; i < 100 && !Serial2.input.empty(); ++i) loop();
    assert(Serial2.input.empty());
}

int main()
{
    auto start = std::clock();
    setup();
    tx.session = 7;
    assert(!OwlDisplayInbox());
    assert(OwlWireCrc(reinterpret_cast<const uint8_t *>("123456789"),9) == 0x29B1);
    Queue(1);
    assert(!OwlWireWrite(&tx, false, false, Write, nullptr));
    capacity = 0;
    assert(!OwlWireWrite(&tx, true, false, Write, nullptr));
    capacity = 7;
    assert(!OwlWireWrite(&tx, true, true, Write, nullptr));
    assert(OwlWireWrite(&tx, true, false, Write, nullptr) == 7);
    Queue(2); // The started field stays intact, newer snapshots share one waiting slot.
    Drain();
    const size_t snapshot = 1404 + 15 * 24 + 27;
    assert(Serial2.input.size() == 2 * snapshot);
    Serial2.input[snapshot + 40] ^= 1;
    Serial2.input[120 + 40] ^= 1;
    Pump();
    assert(link_rx.errors && !tiles);
    clock_ms = UINT32_MAX - 250;
    // Use a new version after the damaged stream.
    Queue(3);
    capacity = 128;
    assert(OwlWireWrite(&tx, true, false, Write, nullptr) == 120);
    Pump();
    assert(link_rx.assembling);
    clock_ms += OWL_WIRE_TIMEOUT;
    loop();
    assert(!link_rx.assembling && !tiles);
    Queue(4);
    Drain();
    auto ui = Serial2.input;
    ui.erase(ui.begin(), ui.end()-27);
    Serial2.input.erase(Serial2.input.end()-27, Serial2.input.end());
    Pump();
    assert(!tiles && link_rx.inbox.ready);
    Serial2.input = ui;
    Pump();
    assert(field.version == 4 && tiles == 1 && field.simulated);
    assert(!std::memcmp(field.valid, sample.valid, sizeof field.valid));
    assert(!std::memcmp(field.centi_c, sample.centi_c, sizeof field.centi_c));
    assert(field.done == sample.done && field.total == sample.total);
    Queue(5);
    assert(OwlWireSetView(&tx, {2, OWL_TFT_HEAT, 1}));
    Drain();
    Pump();
    assert(tiles < 40 && field.version == 4 && rendering == OWL_TFT_LINES);
    for (unsigned i = tiles; i < 40; ++i) loop();
    assert(tiles == 40);
    assert(marks[1][0] == 0x3e);
    clock_ms += 200;
    for (int i = 0; i < 40; ++i) loop();
    assert(tiles == 80 && field.version == 5 && rendering == OWL_TFT_HEAT);
    assert(marks[2][0] == 0xf8);
    assert(!OwlWireSetView(&tx, {3, 0, 0}));
    assert(OwlWireSetView(&tx, {0, OWL_TFT_RISK, 0}));
    Drain();
    assert(Serial2.input.size() == 27);
    auto update = Serial2.input;
    clock_ms += 200;
    Pump();
    assert(tiles == 81 && field.version == 5 && rendering == OWL_TFT_RISK);
    for (unsigned i = tiles; i < 120; ++i) loop();
    assert(tiles == 120);
    clock_ms += 500;
    Serial2.input = update;
    Pump();
    tx.session = 8;
    Queue(6);
    Drain();
    Pump();
    assert(tiles == 120 && field.version == 5 && marks[0][0] == 0x3e);
    clock_ms += OWL_WIRE_STALE;
    for (int i = 0; i < 40; ++i) loop();
    assert(stale && tiles == 160 && field.version == 5);
    for (auto &mark : marks) assert(mark[0] == 0xf8);
    tx.session = 7;
    Queue(7);
    assert(OwlWireWrite(&tx, true, false, Write, nullptr) == 120);
    Serial2.input.resize(23);
    Pump();
    assert(link_rx.used == 23);
    clock_ms += OWL_WIRE_TIMEOUT;
    loop();
    assert(!link_rx.used && stale && tiles == 160);
    Queue(8);
    Drain();
    Pump();
    for (unsigned i = tiles; i < 200; ++i) loop();
    assert(tiles == 200 && !stale && field.version == 8 && marks[1][0] == 0x3e);
    assert(longest == 120 && yields == tiles);
    std::printf("Host replay CPU time %.1f ms, stale and recovery OK / ",
                1000.0 * (std::clock() - start) / CLOCKS_PER_SEC);
    std::printf("UART loop OK: %u tiles, max %u B, TX=%zu RX=%zu tile=%zu bytes\n",
                tiles, longest, sizeof tx, sizeof link_rx, sizeof tile);
}
