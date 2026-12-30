#include "input_dispatch.h"

void OwlDispatchInit(OwlInputDispatch *d)
{
    *d = (OwlInputDispatch){0};
    OwlInputInit(&d->keys);
}

static void TrackTarget(OwlInputDispatch *d, unsigned mask, OwlScanSnapshot scan)
{
    if (d->keys.inhibited) return;
    if (!d->tracking && (mask & OWL_BUTTON_F2)) {
        d->first = scan;
        d->tracking = true;
        d->saw_active = d->block_start = false;
    }
    if (!d->tracking) return;
    if (scan.active && !d->saw_active) {
        d->active = scan;
        d->saw_active = true;
    }
    d->block_start |= d->stop_pending || !scan.start_allowed || scan.active ||
                      !scan.calibrated || scan.session != d->first.session ||
                      scan.generation != d->first.generation ||
                      scan.calibration != d->first.calibration;
}

static void KeepDisplay(OwlInputDispatch *d, OwlInputEvent e)
{
    if (e.action == OWL_HOME || e.action == OWL_OLED_REQUEST ||
        e.action == OWL_NEED_CALIBRATION) {
        d->oled = e.oled;
        d->need_calibration = e.action == OWL_NEED_CALIBRATION;
        d->oled_pending = true;
    }
    if (e.action == OWL_HOME || e.action == OWL_TFT_REQUEST) {
        d->layer = e.layer;
        d->tft_pending = true;
    }
}

OwlDispatchResult OwlDispatchPoll(OwlInputDispatch *d, const OwlInputPorts *p,
                                  uint32_t now, bool ok, unsigned mask,
                                  OwlScanSnapshot scan)
{
    TrackTarget(d, mask, scan);
    OwlInputEvent e = OwlInputPoll(&d->keys, now, ok, mask, scan.calibrated, scan.active);
    /* A sub-period poll can latch adverse state without advancing debounce. */
    if (d->keys.inhibited || (d->keys.last_ms == now && !(mask & OWL_BUTTON_F2) &&
                             !d->keys.f2.candidate && d->keys.f2.count == 3 &&
                             !d->keys.f2_saw_active && !d->keys.f2_saw_uncalibrated))
        d->tracking = false;
    KeepDisplay(d, e);

    /* Retain the original target and timestamp across retries. A new gesture
     * for a newer active scan supersedes a stop for a completed generation. */
    if (e.action == OWL_STOP_REQUEST && d->saw_active) {
        if (!d->stop_pending || d->stop.target.session != d->active.session ||
            d->stop.target.generation != d->active.generation)
            d->stop = (OwlControlRequest){d->active, now};
        d->stop_pending = true;
    }
    if (d->stop_pending) {
        if (!p->stop || !p->stop(p->ctx, d->stop)) return OWL_DISPATCH_STOP_PENDING;
        d->stop_pending = false;
        return OWL_DISPATCH_STOP_SENT;
    }
    if (e.action == OWL_START_REQUEST) {
        OwlControlRequest start = {d->first, now};
        if (d->block_start || !p->start || !p->start(p->ctx, start))
            return OWL_DISPATCH_START_REJECTED;
        return OWL_DISPATCH_START_SENT;
    }

    bool pending = d->oled_pending || d->tft_pending;
    if (d->oled_pending && p->oled && p->oled(p->ctx, d->oled, d->need_calibration))
        d->oled_pending = false;
    if (d->tft_pending && p->tft && p->tft(p->ctx, d->layer))
        d->tft_pending = false;
    return pending ? OWL_DISPATCH_DISPLAY : OWL_DISPATCH_IDLE;
}
