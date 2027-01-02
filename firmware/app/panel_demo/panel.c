#include "panel.h"
#include <stdio.h>
#include <string.h>

static const unsigned window_sec[] = {300, 1800, 7200, 86400};
static const char *const window_name[] = {"5M", "30M", "2H", "24H"};
static const int floor_value[] = {2000, 30, 0};
static const int span[] = {1000, 60, 1000};

static void AddBand(OwlPanel *p, OwlPlot *plot, unsigned k, unsigned col, bool first)
{
    OwlBand *b = &plot->channel[k][col];
    if (first) *b = (OwlBand){0};
    if (!p->valid[k]) {
        b->gap = true;
        return;
    }
    int v = (p->values[k] - floor_value[k]) * 30 / span[k] + 1;
    if (v < 1) v = 1;
    if (v > 31) v = 31;
    if (!b->low || b->low > v) b->low = (uint8_t)v;
    if (b->high < v) b->high = (uint8_t)v;
}

static void Record(OwlPanel *p)
{
    for (unsigned w = 0; w < 4; ++w) {
        OwlPlot *plot = &p->plots[w];
        unsigned per_column = window_sec[w] / (OWL_COLUMNS * (OWL_PERIOD_MS / 1000));
        if (plot->samples == per_column) {
            plot->head = (plot->head + 1) % OWL_COLUMNS;
            plot->samples = 0;
        }
        for (unsigned k = 0; k < (p->simulated ? 3u : 2u); ++k)
            AddBand(p, plot, k, plot->head, !plot->samples);
        ++plot->samples;
    }
}

/* Light has its own 1 s slots. Advance over missed slots in at most 100
 * column clears per window, regardless of the length of the pause. */
void OwlPanelRecordLight(OwlPanel *p, OwlSignalResult result, uint32_t skipped)
{
    if (!p || p->simulated) return;
    p->light = result;
    p->valid[OWL_LUX_PAGE] = result.accepted && OwlSampleUsable(&result.sample) &&
        result.sample.kind == OWL_LIGHT && result.sample.unit == OWL_LUX &&
        result.sample.boot_id == p->handoff.detector.boot_id &&
        result.sample.value >= 0 && result.sample.value <= 65535;
    if (p->valid[OWL_LUX_PAGE]) p->values[OWL_LUX_PAGE] = result.sample.value;
    for (unsigned w = 0; w < 4; ++w) {
        OwlPlot *plot = &p->plots[w];
        unsigned per = window_sec[w] / OWL_COLUMNS;
        uint64_t total = (uint64_t)plot->light_samples + skipped;
        uint32_t advance = (uint32_t)(total / per);
        if (skipped && plot->light_samples < per)
            plot->channel[OWL_LUX_PAGE][plot->light_head].gap = true;
        for (unsigned i = 1; i <= advance && i <= OWL_COLUMNS; ++i)
            plot->channel[OWL_LUX_PAGE][(plot->light_head+i)%OWL_COLUMNS] = (OwlBand){.gap=true};
        plot->light_head = (plot->light_head + advance) % OWL_COLUMNS;
        plot->light_samples = (unsigned)(total % per);
        AddBand(p, plot, OWL_LUX_PAGE, plot->light_head, !plot->light_samples);
        ++plot->light_samples;
    }
    if (p->view.page == OWL_LUX_PAGE) p->dirty = true;
}

static void Generate(OwlPanel *p, uint32_t slot)
{
    unsigned phase = slot % 40u;
    int wave = (int)(slot % 20u);
    if (wave > 10) wave = 20 - wave;
    p->values[0] = (phase >= 10 && phase < 26 ? 2700 : 2400) + (slot & 1 ? 5 : -5);
    p->values[1] = 42 + 2 * wave;
    p->values[2] = 180 + 65 * wave;
}

bool OwlPanelInitSensor(OwlPanel *p, uint32_t boot)
{
    if (!p) return false;
    memset(p, 0, sizeof(*p));
    p->view.window_seconds = 300;
    p->dirty = true;
    const OwlCusumConfig config = {{OWL_AIR_TEMP,-4000,8000,6000},8,9000,9000,10,0.5,5};
    OwlKalmanTempConfig k;
    OwlKalmanTempConfigDefault(&k);
    return OwlAirInit(&p->handoff, &config, boot) && OwlKalmanTempInit(&p->filter, &k) == 0;
}

bool OwlPanelInit(OwlPanel *p)
{
    if (!OwlPanelInitSensor(p, 1)) return false;
    p->simulated = p->valid[1] = p->valid[2] = true;
    /* Seed only simulated charts. Never prime the detector or the filter. */
    for (unsigned i = 21; i < 120; ++i) {
        Generate(p, i);
        p->valid[0] = i % 40 != 18 && i % 40 != 21;
        Record(p);
    }
    p->valid[0] = false;
    return true;
}

bool OwlPanelFeed(OwlPanel *p, OwlSample temp, OwlSample rh, uint32_t now)
{
    if (!p || temp.boot_id != rh.boot_id || temp.seq != rh.seq ||
        temp.t_mono_ms != rh.t_mono_ms) return false;
    OwlAirResult r = OwlAirStep(&p->handoff, temp, now);
    if (r.action == OWL_AIR_SKIP) return false;
    p->air = r.signal;
    p->valid[0] = false;
    if (r.action == OWL_AIR_MEASURE) {
        OwlKalmanStepResult step;
        if (!OwlKalmanTempUpdate(&p->filter, temp.t_mono_ms, r.temp_c,
                                 r.signal.change != OWL_NO_CHANGE, &step)) {
            /* Keep raw in air.sample. The chart uses only a bounded estimate. */
            double t = step.est_temp_c * 100;
            if (t >= -4000 && t <= 8000) {
                p->values[0] = (int)(t + (t < 0 ? -0.5 : 0.5));
                p->valid[0] = true;
            }
        }
    } else {
        OwlKalmanTempStepMissing(&p->filter, temp.t_mono_ms);
    }
    const OwlSamplePolicy policy = {OWL_HUMIDITY, 0, 100, 6000};
    rh = OwlValidate(rh, &policy, p->handoff.detector.boot_id, now);
    p->valid[1] = OwlSampleUsable(&rh);
    if (p->valid[1]) p->values[1] = rh.value;
    Record(p);
    p->dirty = true;
    return true;
}

bool OwlPanelMissing(OwlPanel *p, uint32_t slot, uint32_t now)
{
    if (!p) return false;
    uint32_t boot = p->handoff.detector.boot_id;
    if (!OwlAirSettleMissing(&p->handoff, boot, slot, now)) return false;
    OwlKalmanTempStepMissing(&p->filter, slot);
    p->air = (OwlSignalResult){.sample = {.boot_id = boot, .t_mono_ms = slot,
        .kind = OWL_AIR_TEMP, .unit = OWL_CENTI_C, .flags = OWL_INVALID | OWL_TIMEOUT}};
    p->valid[0] = false;
    p->valid[1] = p->simulated;
    Record(p);
    p->dirty = true;
    return true;
}

void OwlPanelSample(OwlPanel *p, uint32_t now)
{
    if (!p || !p->simulated) return;
    uint32_t phase = p->seq % 40;
    Generate(p, p->seq);
    OwlSample raw = {1, p->seq++, now, OWL_AIR_TEMP, p->values[0], OWL_CENTI_C, 0};
    OwlSample rh = {1, raw.seq, now, OWL_HUMIDITY, p->values[1], OWL_PERCENT_RH, 0};
    if (phase == 18) raw.flags = OWL_CHECKSUM;
    if (phase == 21) {
        raw.t_mono_ms -= 7000;
        OwlAirResult late = OwlAirStep(&p->handoff, raw, now);
        if (OwlPanelMissing(p, now, now)) {
            p->air = late.signal;
        }
        return;
    }
    OwlPanelFeed(p, raw, rh, now);
}

void OwlPanelEvent(OwlPanel *p, OwlInputEvent e)
{
    if (e.action == OWL_OLED_REQUEST || e.action == OWL_HOME ||
        e.action == OWL_NEED_CALIBRATION) p->view = e.oled;
    else if (e.action != OWL_TFT_REQUEST) return;
    if (e.action == OWL_TFT_REQUEST || e.action == OWL_HOME) p->layer = e.layer;
    p->notice = e.action;
    p->notice_ms = e.time_ms;
    p->dirty = true;
}

bool OwlPanelNeedsRefresh(OwlPanel *p, uint32_t now)
{
    uint32_t age = now - p->notice_ms;
    if (p->notice && age <= INT32_MAX && age >= 2000) {
        p->notice = OWL_INPUT_NONE;
        p->dirty = true;
    }
    return p->dirty;
}

/* 5x7 upper-case glyphs, drawn directly into SSD1309 page memory. */
static const uint8_t glyph[][7] = {
    {14,17,19,21,25,17,14},{4,12,4,4,4,4,14},{14,17,1,2,4,8,31},
    {30,1,1,14,1,1,30},{2,6,10,18,31,2,2},{31,16,16,30,1,1,30},
    {14,16,16,30,17,17,14},{31,1,2,4,8,8,8},{14,17,17,14,17,17,14},
    {14,17,17,15,1,1,14},
    {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
    {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
    {14,17,16,23,17,17,14},{17,17,17,31,17,17,17},{14,4,4,4,4,4,14},
    {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
    {17,27,21,21,17,17,17},{17,25,25,21,19,19,17},{14,17,17,17,17,17,14},
    {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
    {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
    {17,17,17,17,17,10,4},{17,17,17,21,21,21,10},{17,17,10,4,10,17,17},
    {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},
    {0,0,0,31,0,0,0},{0,0,0,0,0,6,6},{25,26,2,4,8,11,19}
};

static void Dot(uint8_t *f, unsigned x, unsigned y)
{
    if (x < 128 && y < 64) f[y / 8 * 128 + x] |= (uint8_t)(1u << (y % 8));
}

static void Label(uint8_t *f, unsigned x, unsigned y, const char *s)
{
    static const char chars[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ-.%";
    for (; *s; ++s, x += 6) {
        const char *g = strchr(chars, *s);
        if (!g) continue;
        for (unsigned r = 0; r < 7; ++r)
            for (unsigned c = 0; c < 5; ++c)
                if (glyph[g - chars][r] & (16u >> c)) Dot(f, x+c, y+r);
    }
}

void OwlPanelRender(const OwlPanel *p, uint32_t now, uint8_t *f)
{
    static const char *const pages[] = {"TEMP","RH","LIGHT"};
    static const char *const upper[] = {"30","90","1000"};
    static const char *const lower[] = {"20","30","0"};
    static const char *const layers[] = {"HEAT","LINES","DIFF","CONF","RISK"};
    memset(f, 0, OWL_SSD1309_BYTES);
    unsigned w = 0;
    while (w < 3 && window_sec[w] != p->view.window_seconds) ++w;
    unsigned k = p->view.page;
    if (k > OWL_LUX_PAGE || (unsigned)p->layer > OWL_RISK) return;
    char value[20];
    if (k == OWL_TEMP_PAGE) {
        int v = p->values[0];
        int t = ((v < 0 ? -v : v) + 5) / 10;
        if (!p->valid[0]) strcpy(value, "--.- C");
        else snprintf(value, sizeof value, "%s%d.%d C", v < 0 && t ? "-" : "", t/10, t%10);
    } else if (!p->valid[k]) {
        strcpy(value, "--");
    } else {
        snprintf(value, sizeof value, "%d %s", p->values[k], k == OWL_RH_PAGE ? "%" : "LX");
    }
    Label(f, 0, 1, p->simulated ? "SIM" : (k == OWL_LUX_PAGE ? "LUX" : "DHT"));
    Label(f, 25, 1, pages[k]);
    Label(f, k == OWL_LUX_PAGE ? 58 : 62, 1, value);
    Label(f, 108, 1, window_name[w]);
    for (unsigned x = 0; x < 128; ++x) Dot(f, x, 10);
    Label(f, 0, 14, upper[k]);
    Label(f, 0, 41, lower[k]);
    for (unsigned y = 15; y <= 49; ++y) Dot(f, 25, y);
    for (unsigned x = 25; x <= 126; ++x) Dot(f, x, 49);
    const OwlPlot *plot = &p->plots[w];
    unsigned head = k == OWL_LUX_PAGE && !p->simulated ? plot->light_head : plot->head;
    unsigned prev = 0;
    for (unsigned x = 0; x < OWL_COLUMNS; ++x) {
        const OwlBand *b = &plot->channel[k][(head + x + 1) % OWL_COLUMNS];
        if (!b->low) { prev = 0; continue; }
        unsigned low = b->low, high = b->high;
        if (prev && !b->gap) {
            if (prev < low) low = prev;
            if (prev > high) high = prev;
        }
        if (!b->gap) {
            for (unsigned h = low; h <= high; ++h) Dot(f, 27+x, 47-h);
        } else {
            Dot(f, 27+x, 47-low);
            Dot(f, 27+x, 47-high);
        }
        prev = b->gap ? 0 : (b->low + b->high) / 2;
    }
    const char *status = "TEMP OK";
    if (p->filter.disconnected) status = "OFFLINE";
    else if (p->air.sample.flags & OWL_INVALID) status = "TEMP INVALID";
    else if (p->air.sample.flags & OWL_STALE) status = "TEMP STALE";
    else if (!p->valid[0]) status = "NO DATA";
    else if (p->air.change == OWL_RISE) status = k == OWL_TEMP_PAGE ? "CUSUM UP" : "TEMP UP";
    else if (p->air.change == OWL_FALL) status = k == OWL_TEMP_PAGE ? "CUSUM DOWN" : "TEMP DOWN";
    else if (p->handoff.detector.count < p->handoff.detector.config.warmup) status = "WARMUP";
    if (k == OWL_LUX_PAGE && !p->simulated) {
        uint32_t flags = p->light.sample.flags;
        if (flags & OWL_STALE) status = "LUX STALE";
        else if (flags & OWL_OCCLUDED) status = "OCCLUDED";
        else if (flags & OWL_SATURATED) status = "SATURATED";
        else if (flags & OWL_IO_ERROR) status = "LUX IO";
        else if (!p->valid[k]) status = "NO DATA";
        else if (p->light.change == OWL_RISE) status = "LUX UP";
        else if (p->light.change == OWL_FALL) status = "LUX DOWN";
        else status = "LUX OK";
    }
    if (now - p->notice_ms < 2000) {
        if (p->notice == OWL_NEED_CALIBRATION) status = "NEED CAL";
        if (p->notice == OWL_HOME) status = "HOME";
        if (p->notice == OWL_TFT_REQUEST) status = "TFT REQ";
    }
    Label(f, 0, 56, status);
    Label(f, 78, 56, "F2");
    Label(f, 96, 56, layers[p->layer]);
}
