/* Virtual milliseconds, one packet in flight, no actual control messages. */
#include "display_wire.h"
#include "simulated_field.h"
#include "input_dispatch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static OwlWireTx tx;
static OwlWireLink rx;
static OwlWireView view;
static OwlField source, shown;
static uint8_t packet[OWL_WIRE_MAX];
static unsigned used, now, due, layer_ms, stop_ms;
static bool priority;

static size_t Write(void *ctx, const uint8_t *data, size_t n)
{
    (void)ctx;
    assert(!used && !priority && n && n <= 120);
    memcpy(packet, data, n);
    used = (unsigned)n;
    due = now + (used*10000u + 115199u)/115200u;
    return n;
}

static bool Layer(void *ctx, OwlMapLayer layer)
{
    (void)ctx;
    view.layer = (uint8_t)layer;
    layer_ms = now;
    return OwlWireSetView(&tx, view);
}

static bool Stop(void *ctx, OwlControlRequest request)
{
    (void)ctx;
    assert(!stop_ms && request.target.session == 7 && request.target.generation == 2);
    stop_ms = now;
    priority = true;
    return true;
}

int main(void)
{
    tx.session = rx.session = 7;
    tx.sequence = UINT32_MAX-5;
    OwlInputDispatch input;
    OwlDispatchInit(&input);
    const OwlInputPorts ports = {.stop=Stop, .tft=Layer};
    const OwlScanSnapshot scan = {.session=7, .generation=2, .active=true};
    unsigned produced = 0, frames = 0, previous = 0, displayed = 0, serviced = 0;
    for (now=0; now<3600; ++now) {
        if (now<3000 && now%50 == 0) {
            OwlGenerateField(&source, ++produced);
            assert(OwlWireQueue(&tx, &source, 900, 600, view));
            assert(!OwlWireQueue(&tx, &source, 900, 600, view));
        }
        if (!(now%10)) {
            unsigned mask = ((now>=200 && now<300) || (now>=900 && now<1800)) ? OWL_BUTTON_F2 : 0;
            OwlDispatchResult r = OwlDispatchPoll(&input, &ports, now, true, mask, scan);
            assert(r != OWL_DISPATCH_START_SENT);
        }
        if (used && now>=due) {
            OwlWireReceive(&rx, now, packet, used);
            used = 0;
        }
        if (now%200 == 0 && OwlWireBeginFrame(&rx, &shown)) {
            assert(shown.version > previous);
            OwlField expected;
            OwlGenerateField(&expected, shown.version);
            assert(!memcmp(expected.centi_c, shown.centi_c, sizeof shown.centi_c));
            assert(!memcmp(expected.valid, shown.valid, sizeof shown.valid));
            previous = shown.version;
            if (now<3000) ++frames;
            if (!displayed && rx.active.layer == OWL_CONTOURS) displayed = now;
        }
        if (priority && !used) {
            assert(!OwlWireWrite(&tx, true, true, Write, NULL));
            serviced = now;
            priority = false;
        } else {
            OwlWireWrite(&tx, !used, priority, Write, NULL);
        }
    }
    printf("Load: %u offered, %u frames while busy, final v%u, layer=%u->%u, "
           "STOP arbitration=%u->%u (virtual ms), errors=%u\n",
           produced, frames, previous, layer_ms, displayed, stop_ms, serviced, rx.errors);
    if (frames < 10 || previous != produced || !displayed || displayed-layer_ms > 400) return 1;
    assert(layer_ms && stop_ms && serviced >= stop_ms && serviced-stop_ms <= 11);
    assert(!rx.errors && !tx.queued && !used);
    return 0;
}
