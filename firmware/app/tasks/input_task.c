#include "input_task.h"

#define BOTH (OWL_BUTTON_F1 | OWL_BUTTON_F2)
static const uint32_t windows[] = {300, 1800, 7200, 86400};

void OwlInputInit(OwlInputState *s)
{
    *s = (OwlInputState){.inhibited = true};
}

static void Inhibit(OwlInputState *s)
{
    s->gesture = s->idle_count = 0;
    s->inhibited = true;
    s->f1 = s->f2 = (OwlButtonDebounce){0};
}

static OwlInputAction Select(OwlInputState *s, bool held, bool calibrated, bool active)
{
    if (s->gesture == BOTH) {
        if (!held) return OWL_INPUT_NONE;
        s->page = OWL_TEMP_PAGE;
        s->layer = OWL_HEAT;
        s->window = 0;
        return OWL_HOME;
    }
    if (s->gesture == OWL_BUTTON_F1) {
        if (held) s->window = (s->window + 1) % (sizeof windows / sizeof windows[0]);
        else s->page = (OwlOledPage)((s->page + 1) % 3);
        return OWL_OLED_REQUEST;
    }
    if (!held) {
        s->layer = (OwlMapLayer)((s->layer + 1) % 5);
        return OWL_TFT_REQUEST;
    }
    if (active) return OWL_STOP_REQUEST;
    return calibrated ? OWL_START_REQUEST : OWL_NEED_CALIBRATION;
}

OwlInputEvent OwlInputPoll(OwlInputState *s, uint32_t now, bool read_ok,
                           unsigned int mask, bool calibrated, bool active)
{
    OwlInputEvent event = {.time_ms = now};
    uint32_t interval = now - s->last_ms;
    if (!read_ok || (mask & ~BOTH) || (s->sampled && interval > 3 * OWL_INPUT_POLL_MS)) {
        Inhibit(s);
        s->sampled = false;
        return event;
    }
    if (s->sampled && interval < OWL_INPUT_POLL_MS) return event;
    s->sampled = true;
    s->last_ms = now;
    if (s->inhibited) {
        if (mask) s->idle_count = 0;
        else if (++s->idle_count == 3) s->inhibited = false;
        return event;
    }
    OwlButtonUpdate(&s->f1, !!(mask & OWL_BUTTON_F1));
    OwlButtonUpdate(&s->f2, !!(mask & OWL_BUTTON_F2));
    unsigned int stable = (s->f1.stable ? OWL_BUTTON_F1 : 0) |
                          (s->f2.stable ? OWL_BUTTON_F2 : 0);
    if (stable && (!s->gesture || (stable == BOTH && s->gesture != BOTH))) {
        s->gesture = stable;
        s->started_ms = now;
    }
    if (!s->gesture) return event;
    bool held = now - s->started_ms >= OWL_LONG_MS;
    /* A second key still debouncing must not let a single-key start escape. */
    if (stable == s->gesture && (!held || stable != mask)) return event;
    if (stable != s->gesture && stable != 0 && s->gesture != BOTH) {
        Inhibit(s);
        return event;
    }
    event.action = Select(s, held, calibrated, active);
    event.oled = (OwlOledRequest){s->page, windows[s->window]};
    event.layer = s->layer;
    if (stable || mask) Inhibit(s);
    else s->gesture = 0;
    return event;
}
