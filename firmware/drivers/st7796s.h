#ifndef OWL_ST7796S_H
#define OWL_ST7796S_H

#include <stddef.h>
#include <stdint.h>

/* Each write keeps chip select asserted for the entire buffer. data=0 sends
 * a command, data=1 sends parameters or RGB565 pixels. */
typedef int (*OwlTftWrite)(void *ctx, int data, const uint8_t *bytes, size_t length);
typedef int (*OwlTftReset)(void *ctx, int released);
typedef int (*OwlTftDelay)(void *ctx, unsigned int ms);

typedef struct {
    OwlTftWrite write;
    OwlTftReset reset;
    OwlTftDelay delay;
    void *ctx;
    int ready;
} OwlSt7796s;

int OwlSt7796sInit(OwlSt7796s *display, OwlTftWrite write, OwlTftReset reset,
                   OwlTftDelay delay, void *ctx);
int OwlSt7796sRows(OwlSt7796s *display, unsigned int first, unsigned int rows,
                   const uint8_t *rgb565, size_t length);

#endif
