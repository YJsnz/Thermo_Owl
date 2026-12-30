#include <assert.h>
#include <stdio.h>
#include "input_dispatch.h"

static OwlInputDispatch d;
static OwlScanSnapshot scan = {42, 8, 5, false, true, true};
static uint32_t now = UINT32_MAX - 99;
static unsigned oled_calls, tft_calls, starts, stops;
static bool full = true, blocked = true, deny, prompt;
static bool owner_known;
static unsigned discarded;
static OwlControlRequest request;
static OwlOledRequest page;
static OwlMapLayer layer;

static bool Stop(void *ctx, OwlControlRequest r)
{
    assert(ctx == &d && r.target.active);
    request = r;
    ++stops;
    if (owner_known && (r.target.session != scan.session ||
                        r.target.generation != scan.generation || !scan.active)) {
        ++discarded;
        return true;
    }
    return !blocked;
}

static bool Start(void *ctx, OwlControlRequest r)
{
    assert(ctx == &d && !r.target.active && r.target.calibrated && r.target.start_allowed);
    ++starts;
    return !deny;
}

static bool Oled(void *ctx, OwlOledRequest req, bool need)
{
    assert(ctx == &d);
    ++oled_calls;
    page = req;
    prompt = need;
    return !full;
}

static bool Tft(void *ctx, OwlMapLayer l)
{
    assert(ctx == &d);
    ++tft_calls;
    layer = l;
    return !full;
}

static const OwlInputPorts ports = {&d, Stop, Start, Oled, Tft};
static OwlDispatchResult Run(unsigned mask, unsigned n)
{
    OwlDispatchResult result = OWL_DISPATCH_IDLE;
    while (n--) {
        result = OwlDispatchPoll(&d, &ports, now, true, mask, scan);
        now += 10;
    }
    return result;
}

int main(void)
{
    OwlDispatchInit(&d);
    Run(0, 3);
    Run(OWL_BUTTON_F1, 5); Run(0, 3);
    assert(d.oled_pending && page.page == OWL_RH_PAGE);
    Run(OWL_BUTTON_F2, 5); Run(0, 3);
    assert(d.tft_pending && layer == OWL_CONTOURS);

    scan.active = true;
    Run(OWL_BUTTON_F2, 60);
    scan.active = false;
    scan.generation++;
    Run(OWL_BUTTON_F2, 22);
    unsigned before = oled_calls + tft_calls;
    assert(Run(OWL_BUTTON_F2, 1) == OWL_DISPATCH_STOP_PENDING);
    assert(request.target.generation == 8 && stops == 1 && !starts);
    uint32_t first = request.time_ms;
    assert(Run(OWL_BUTTON_F2, 2) == OWL_DISPATCH_STOP_PENDING);
    blocked = false;
    assert(Run(OWL_BUTTON_F2, 1) == OWL_DISPATCH_STOP_SENT);
    assert(stops == 4 && first == request.time_ms && request.target.generation == 8);
    assert(before == oled_calls + tft_calls);
    Run(OWL_BUTTON_F2, 100);
    assert(!starts && stops == 4);
    Run(0, 3);
    Run(OWL_BUTTON_F1 | OWL_BUTTON_F2, 83);
    full = false;
    Run(0, 3);
    assert(!d.oled_pending && !d.tft_pending && layer == OWL_HEAT);
    assert(page.page == OWL_TEMP_PAGE && page.window_seconds == 300 && !prompt);

    for (int i = 0; i < 4; ++i) {
        Run(OWL_BUTTON_F2, 40);
        if (i == 0) scan.session++;
        if (i == 1) scan.calibration++;
        if (i == 2) scan.generation++;
        if (i == 3) scan.start_allowed = false;
        Run(OWL_BUTTON_F2, 1);
        scan.start_allowed = true;
        assert(Run(OWL_BUTTON_F2, 42) == OWL_DISPATCH_START_REJECTED);
        Run(0, 3);
    }
    assert(!starts);
    scan.calibrated = false;
    Run(OWL_BUTTON_F2, 83); Run(0, 3);
    assert(prompt && !starts);
    scan.calibrated = true;
    deny = true;
    assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_START_REJECTED);
    deny = false;
    Run(OWL_BUTTON_F2, 100); Run(0, 3);
    assert(starts == 1);
    assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_START_SENT);
    assert(starts == 2);
    Run(0, 3);
    scan.active = true;
    assert(OwlDispatchPoll(&d, &ports, now - 5, true, OWL_BUTTON_F2, scan)
           == OWL_DISPATCH_IDLE);
    scan.active = false;
    scan.generation++;
    assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_STOP_SENT);
    assert(request.target.generation == scan.generation - 1);

    Run(0, 3);
    scan.active = blocked = true;
    assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_STOP_PENDING);
    scan.active = false;
    Run(0, 3);
    Run(OWL_BUTTON_F2, 40);
    blocked = false;
    assert(Run(OWL_BUTTON_F2, 1) == OWL_DISPATCH_STOP_SENT);
    assert(Run(OWL_BUTTON_F2, 42) == OWL_DISPATCH_START_REJECTED);
    assert(starts == 2);
    for (unsigned i = 0; i < 3; ++i) {
        Run(0, 3);
        scan.active = blocked = full = true;
        owner_known = false;
        Run(OWL_BUTTON_F1, 5); Run(0, 3);
        assert(d.oled_pending);
        assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_STOP_PENDING);
        OwlControlRequest original = request;
        if (i == 0) scan.session++;
        if (i == 1) scan.generation++;
        if (i == 2) scan.active = false;
        full = false;
        assert(Run(OWL_BUTTON_F2, 2) == OWL_DISPATCH_STOP_PENDING);
        assert(d.oled_pending && discarded == i);
        owner_known = true;
        assert(Run(OWL_BUTTON_F2, 1) == OWL_DISPATCH_STOP_SENT);
        assert(!d.stop_pending && discarded == i + 1 && request.time_ms == original.time_ms);
        assert(request.target.session == original.target.session &&
               request.target.generation == original.target.generation);
        assert(Run(OWL_BUTTON_F2, 1) == OWL_DISPATCH_DISPLAY);
        Run(OWL_BUTTON_F2, 100);
        assert(!d.oled_pending && discarded == i + 1 && starts == 2);
    }
    Run(0, 3);
    assert(Run(OWL_BUTTON_F2, 83) == OWL_DISPATCH_START_SENT && starts == 3);
    puts("Dispatch: full displays, STOP retry and obsolete ACK, guarded START and HOME OK");
}
