#include "panel_dht11.h"

bool OwlPanelReadDht11(OwlPanel *p, OwlDht11 *dev, uint32_t slot)
{
    if (!p || !dev || p->simulated || dev->boot_id != p->handoff.detector.boot_id)
        return false;
    OwlSample temp = {0}, rh = {0};
    OwlDht11Reading reading = {0};
    OwlDht11Status status = OwlDht11Read(dev, slot, &temp, &rh, &reading);
    if (status == OWL_DHT11_NOT_READY) return false;
    if (status != OWL_DHT11_OK) {
        temp.flags |= OWL_INVALID;
        rh.flags |= OWL_INVALID;
    } else if (!reading.temp_centi_c && !reading.rh_deci_percent) {
        /* #38 can decode a malformed pulse train as an all-zero frame.
         * Quarantine this ambiguous pair, not a legitimate 0 C at normal RH. */
        temp.flags |= OWL_INVALID | OWL_SUSPECT;
        rh.flags |= OWL_INVALID | OWL_SUSPECT;
    }
    return OwlPanelFeed(p, temp, rh, slot);
}
