#include "input_task.h"

#define BOTH (OWL_BUTTON_F1 | OWL_BUTTON_F2)
static const uint32_t windows[] = {300, 1800, 7200, 86400};

void OwlInputInit(OwlInputState *s)
{
    *s = (OwlInputState){.inhibited = true};
}

static void ClearF2History(OwlInputState *s)
{
    s->f2_saw_active = false;
    s->f2_saw_uncalibrated = false;
}

static void Inhibit(OwlInputState *s)
{
    ClearF2History(s);
    s->gesture = s->idle_count = 0;
    s->inhibited = true;
    s->f1 = s->f2 = (OwlButtonDebounce){0};
}

static OwlInputAction Select(OwlInputState *s, bool held)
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
        else s->page = (OwlOledPage)((s->page + 1) % OWL_OLED_PAGE_COUNT);
        return OWL_OLED_REQUEST;
    }
    if (!held) {
        s->layer = (OwlMapLayer)((s->layer + 1) % 5);
        return OWL_TFT_REQUEST;
    }
    if (s->f2_saw_active) return OWL_STOP_REQUEST;
    return s->f2_saw_uncalibrated ? OWL_NEED_CALIBRATION : OWL_START_REQUEST;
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
    /* Latch adverse observations even during press/release debounce. A late
     * idle or calibrated snapshot must never turn this hold into a start. */
    if (!s->inhibited && ((mask & OWL_BUTTON_F2) || s->gesture == OWL_BUTTON_F2)) {
        s->f2_saw_active |= active;
        s->f2_saw_uncalibrated |= !calibrated;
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
    /* Discard a bounced candidate, but keep a confirmed press through Select. */
    if (s->gesture != OWL_BUTTON_F2 && !s->f2.candidate && s->f2.count == 3)
        ClearF2History(s);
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
    event.action = Select(s, held);
    event.oled = (OwlOledRequest){s->page, windows[s->window]};
    event.layer = s->layer;
    if (stable || mask) Inhibit(s);
    else {
        ClearF2History(s);
        s->gesture = 0;
    }
    return event;
}
