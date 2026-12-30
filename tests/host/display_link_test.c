/* Two logical endpoints and a byte stream, no UART or motor commands. */
#ifdef OWL_BOARD_CODEC
#include "display_wire.h"
#define SimView OwlWireView
#define SimLink OwlWireLink
#define SimPack OwlWirePack
#define SimEncode OwlWireEncode
#define SimReceive OwlWireReceive
#define SimBeginFrame OwlWireBeginFrame
#define SimCrc OwlWireCrc
#define SIM_SIZE OWL_WIRE_SIZE
#define SIM_CHUNK OWL_WIRE_CHUNK
#define SIM_HEADER OWL_WIRE_HEADER
#define SIM_WIRE OWL_WIRE_MAX
#define SIM_UI OWL_WIRE_UI
#define SIM_FIELD OWL_WIRE_FIELD
#define SIM_TIMEOUT OWL_WIRE_TIMEOUT
#else
#include "sim_link.h"
#endif
#include "sim_panel.h"
#include "simulated_field.h"
#include "input_dispatch.h"
#include "tft_isotherms.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#endif

static SimLink rx;
static OwlField source, shown;
static uint8_t body[SIM_SIZE], wire[SIM_WIRE];
static uint32_t seq, now;
static SimView ui;
static OwlInputDispatch input;
static OwlSsd1309 oled;
static SimBus bus;
static uint8_t pixels[OWL_OLED_BYTES], tile[OWL_TFT_TILE_BYTES];
static unsigned max_frame, wire_bytes, tiles;
static FILE *capture;

static double Micros(void)
{
#ifdef _WIN32
    LARGE_INTEGER t, f;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1e6 / f.QuadPart;
#else
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (double)ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
#endif
}

static unsigned Fragment(unsigned version, unsigned off)
{
    unsigned len = SIM_SIZE-off;
    if (len > SIM_CHUNK) len = SIM_CHUNK;
    unsigned n = (unsigned)SimEncode(wire,7,++seq,SIM_FIELD,version,off,body+off,len);
    assert(n && n <= SIM_WIRE && !wire[n-1] && !memchr(wire,0,n-1));
    if (max_frame < n) max_frame = n;
    return n;
}

static void SendField(uint32_t version)
{
    for (unsigned off = 0; off < SIM_SIZE; off += SIM_CHUNK) {
        unsigned n = Fragment(version,off);
        /* Split in the middle of the header, then feed the rest byte by byte. */
        SimReceive(&rx,now,wire,5);
        for (unsigned j = 5; j < n; ++j) SimReceive(&rx,now,wire+j,1);
        wire_bytes += n;
        now += (n * 10000u + 115199u) / 115200u;
    }
}

static void SendView(uint32_t version, SimView v)
{
    uint8_t payload[] = {v.page,v.layer,v.fault};
    size_t n = SimEncode(wire,7,++seq,SIM_UI,version,0,payload,3);
    SimReceive(&rx,now,wire,n);
}

static void InvalidFrames(void)
{
    assert(SimCrc((const uint8_t *)"123456789",9) == 0x29b1);
    rx = (SimLink){.session = 7};
    OwlGenerateField(&source,1);
    SimPack(body,&source,1000,1000);
    now = UINT32_MAX-100;
    unsigned n = Fragment(1,0);
    SimReceive(&rx,now,wire,n);
    SimReceive(&rx,now,wire,n); /* duplicate */
    assert(rx.received == SIM_CHUNK && rx.errors == 1);
    n = Fragment(1,2*SIM_CHUNK);
    SimReceive(&rx,now,wire,n);
    assert(rx.received == SIM_CHUNK && rx.errors == 2);
    now += SIM_TIMEOUT;
    SimReceive(&rx,now,NULL,0);
    assert(!rx.assembling && rx.errors == 3);
    n = Fragment(1,SIM_CHUNK);
    SimReceive(&rx,now,wire,n);
    assert(!rx.assembling && rx.errors == 4);
    n = Fragment(1,0);
    wire[n-2] ^= 0x80;
    SimReceive(&rx,now,wire,n);
    assert(!rx.assembling && rx.errors == 5);
    n = (unsigned)SimEncode(wire,6,++seq,SIM_FIELD,1,0,body,SIM_CHUNK);
    SimReceive(&rx,now,wire,n);
    assert(!rx.assembling && rx.errors == 6);
    uint8_t garbage[200];
    memset(garbage,1,sizeof garbage);
    garbage[199] = 0;
    SimReceive(&rx,now,garbage,sizeof garbage);
    assert(rx.errors == 7 && !rx.dropping);
    /* Well-formed CRC with invalid dimensions, unit, mask, progress or temperature. */
    for (unsigned bad = 0; bad < 6; ++bad) {
        SimPack(body,&source,1000,1000);
        if (bad == 0) body[0]--;
        if (bad == 1) body[2]++;
        if (bad == 2) body[SIM_HEADER+OWL_MASK_BYTES-1] |= 128;
        if (bad == 3) body[16] = body[17] = 255;
        if (bad == 4) body[SIM_HEADER+OWL_MASK_BYTES+2*10+1] = 127;
        if (bad == 5) body[4] = body[5] = 0;
        SendField(bad+2);
        assert(!rx.inbox.seen && !SimBeginFrame(&rx,&shown) && rx.errors == 8+bad);
    }
    SimPack(body,&source,1000,1000);
    n = Fragment(8,0);
    SimReceive(&rx,now,wire,n);
    SendField(9); /* a newer complete snapshot replaces partial assembly */
    assert(rx.inbox.ready && !SimBeginFrame(&rx,&shown));
    SendView(8,ui);
    SendView(9,(SimView){0,5,0});
    assert(!SimBeginFrame(&rx,&shown));
    SendView(9,ui);
    assert(SimBeginFrame(&rx,&shown) && shown.version == 9);
    assert(!memcmp(shown.valid,source.valid,sizeof source.valid));
    assert(!memcmp(shown.centi_c,source.centi_c,sizeof source.centi_c));
    assert(!OwlCellCovered(&shown,0,0) && OwlCellCovered(&shown,9,0));
    /* Two UI packets arrive in a single read halfway through a frame. */
    uint8_t joined[2*SIM_WIRE], first[] = {1,1,0}, last[] = {2,2,1};
    size_t size = SimEncode(joined,7,++seq,SIM_UI,9,0,first,sizeof first);
    size += SimEncode(joined+size,7,++seq,SIM_UI,9,0,last,sizeof last);
    SimReceive(&rx,now,joined,size);
    assert(rx.active.layer == OWL_TFT_HEAT && shown.version == 9);
    assert(SimBeginFrame(&rx,&shown) && rx.active.page == 2 &&
           rx.active.layer == OWL_TFT_DIFF && rx.active.fault);
    assert(!SimBeginFrame(&rx,&shown));
    SendField(9); SendField(8);
    assert(!SimBeginFrame(&rx,&shown) && !rx.inbox.ready && shown.version == 9);
    n = Fragment(10,0);
    SimReceive(&rx,now,wire,n);
    n = Fragment(10,SIM_CHUNK);
    wire[n-2] ^= 0x40;
    SimReceive(&rx,now,wire,n);
    SimReceive(&rx,now+SIM_TIMEOUT,NULL,0);
    assert(!rx.inbox.ready && shown.version == 9 && !rx.assembling);
    puts("Stream: CRC, session, split, missing, duplicate, timeout, overflow, stale and malformed OK");
}

static bool Page(void *ctx, OwlOledRequest page, bool need)
{
    (void)ctx;
    ui.page = (uint8_t)page.page;
    ui.fault = need;
    return true;
}

static bool Layer(void *ctx, OwlMapLayer layer)
{
    (void)ctx;
    ui.layer = (uint8_t)layer;
    return true;
}

static unsigned Press(unsigned mask, unsigned hold)
{
    const OwlInputPorts ports = {.oled=Page,.tft=Layer};
    OwlScanSnapshot scan = {.session=7};
    unsigned triggered = 0;
    for (unsigned i = 0; i < hold+3; ++i) {
        OwlDispatchResult r = OwlDispatchPoll(&input,&ports,now,true,i < hold ? mask : 0,scan);
        if (r == OWL_DISPATCH_DISPLAY) {
            assert(!triggered);
            triggered = 10*i;
        } else assert(r == OWL_DISPATCH_IDLE);
        now += 10;
    }
    return triggered;
}

/* Host-only shared status ribbon, rasterized into the actual tile and page outputs. */
static void Ribbon(uint8_t *out, SimView v, unsigned done, unsigned total)
{
    const char *pages[] = {"T","H","L"};
    const char *layers[] = {"HEAT","LINE","DIFF","CONF","RISK"};
    char label[20];
    snprintf(label,sizeof label,"%s %s %u%% %s",pages[v.page],layers[v.layer],
             100u*done/total,v.fault ? "ERR" : "OK");
    SimLabel(out,0,label);
}

static double oled_us, tft_us, max_tile_us;
static unsigned frames;
static void Draw(unsigned version, unsigned done, bool save)
{
    assert(shown.version == version && shown.done == done && shown.total == 100);
    assert(shown.simulated && rx.active.page == ui.page && rx.active.layer == ui.layer &&
           rx.active.fault == ui.fault);
    static const char *labels[] = {"SIM 23C","SIM 55%","SIM 80LX"};
    double start = Micros();
    memset(pixels,0,sizeof pixels);
    SimLabel(pixels,0,labels[ui.page]);
    Ribbon(pixels+64,ui,done,100);
    for (unsigned x = 0; x < 100; ++x) pixels[6*128+14+x] = x < done ? 0xff : 0x81;
    SimLabel(pixels+3*128,14,ui.fault ? "NEED CAL" : "SCAN");
    assert(!OwlSsd1309Refresh(&oled,pixels) && !memcmp(bus.ram,pixels,sizeof pixels));
    oled_us += Micros()-start;
    if (save && capture) assert(fwrite(bus.ram,1,sizeof pixels,capture) == sizeof pixels);
    uint8_t badge[64] = {0};
    Ribbon(badge,rx.active,shown.done,shown.total);
    assert(!memcmp(badge,bus.ram+64,sizeof badge));
    for (unsigned y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
        start = Micros();
        assert(!OwlRenderLayerRows(&shown,(OwlTftLayer)rx.active.layer,y,8,tile,sizeof tile));
        if (y < 16) {
            for (unsigned row = 0; row < 8; ++row) {
                for (unsigned x = 0; x < 128; ++x) {
                    unsigned p = (row*480+332+x)*2;
                    bool ink = (badge[x/2] >> ((y+row)/2)) & 1;
                    tile[p] = ink ? 255 : 0x10;
                    tile[p+1] = ink ? 255 : 0xa3;
                    assert((tile[p] == 255) == !!(bus.ram[64+x/2] & (1u << ((y+row)/2))));
                }
            }
        }
        double elapsed = Micros()-start;
        tft_us += elapsed;
        if (elapsed > max_tile_us) max_tile_us = elapsed;
        if (save) {
            static uint8_t reference[OWL_TFT_TILE_BYTES]; /* host assertion only */
            assert(!OwlRenderLayerRows(&shown,(OwlTftLayer)rx.active.layer,y,8,
                                       reference,sizeof reference));
            for (unsigned row = 0; row < 8; ++row) {
                unsigned base = row * OWL_TFT_WIDTH * 2;
                unsigned left = y < 16 ? 332 : OWL_TFT_WIDTH;
                assert(!memcmp(tile+base,reference+base,2*left));
                assert(!memcmp(tile+base+920,reference+base+920,40));
            }
        }
        if (save && capture) assert(fwrite(tile,1,sizeof tile,capture) == sizeof tile);
        ++tiles;
    }
    ++frames;
}

int main(int argc, char **argv)
{
    InvalidFrames();
    if (argc > 1) { capture = fopen(argv[1],"wb"); assert(capture); }
    rx = (SimLink){.session=7};
    shown = (OwlField){0};
    now = 0; seq = UINT32_MAX-5; wire_bytes = 0;
    assert(!OwlSsd1309Init(&oled,SimWrite,&bus));
    OwlDispatchInit(&input);
    assert(!Press(0,3));
    unsigned short_ms = 0, long_ms = 0;
    for (unsigned k = 0; k < 6; ++k) {
        assert(!Press(0,4)); /* released samples re-arm input after the simulated transfer */
        unsigned key = k == 1 ? OWL_BUTTON_F1 : k == 4 ? OWL_BUTTON_F1 | OWL_BUTTON_F2 :
                       k == 2 || k == 3 || k == 5 ? OWL_BUTTON_F2 : 0;
        unsigned hold = k == 3 || k == 4 ? 85 : 6;
        unsigned ms = Press(key,hold);
        if (key && hold == 6) { assert(ms == 80); short_ms = ms-60; }
        if (hold == 85) { assert(ms == 820); long_ms = ms; }
        assert(ui.page == (k >= 1 && k <= 3 ? OWL_RH_PAGE : OWL_TEMP_PAGE));
        assert(ui.layer == (k == 2 || k == 3 || k == 5 ? OWL_CONTOURS : OWL_HEAT));
        assert(ui.fault == (k == 3));
        OwlGenerateField(&source,k);
        static const unsigned progress[] = {10,25,45,45,80,100};
        unsigned done = progress[k];
        source.done = done; source.total = 100;
        source.first_ms = now; source.last_ms = now+1;
        SimPack(body,&source,1000,1000);
        SendField(k+1);
        assert(!SimBeginFrame(&rx,&shown));
        SendView(k+1,ui);
        assert(shown.version == k); /* no change before frame boundary */
        assert(SimBeginFrame(&rx,&shown) && !rx.errors);
        for (int i = 0; i < 10; ++i) Draw(k+1,done,i==0);
    }
    assert(tiles == 2400);
    if (capture) assert(!fclose(capture));
    printf("Sync: %u frames, %u tiles, %u FIELD bytes, max packet %u B, "
           "short release %u ms, long hold %u ms (virtual)\n",
           frames,tiles,wire_bytes,max_frame,short_ms,long_ms);
    printf("Host: OLED mean %.2f us, TFT frame mean %.2f us, max tile %.2f us; "
           "RX %zu B, grid %zu B, tile %zu B, input %zu B, OLED cache %zu B\n",
           oled_us/frames,tft_us/frames,max_tile_us,sizeof rx,sizeof shown,
           sizeof tile,sizeof input,sizeof oled);
}
