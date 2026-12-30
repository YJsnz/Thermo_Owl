#ifndef OWL_PANEL_DHT11_H
#define OWL_PANEL_DHT11_H

#include "panel.h"
#include "dht11.h"

/* Supplied by the board owner when building with --dht11-hal. */
bool OwlPanelDht11Platform(OwlDht11Hal *hal, uint32_t *boot);

/* Optional integration with #38. Only the sampling owner calls this.
 * Returns true for one settled slot (including a failed measurement).
 * NOT_READY consumes no slot. The caller owns the missing-slot deadline. */
bool OwlPanelReadDht11(OwlPanel *panel, OwlDht11 *device, uint32_t slot_ms);

#endif
