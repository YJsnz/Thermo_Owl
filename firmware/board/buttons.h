#ifndef THERMO_BOARD_BUTTONS_H
#define THERMO_BOARD_BUTTONS_H

/* Return 0 on success. Read values use 1 for pressed and 0 for released. */
int OwlButtonsInit(void);
/* Only after the application has initialized GPIO (for example via OLED). */
int OwlButtonsConfigure(void);
int OwlButtonsRead(unsigned int *pressed_mask);

#define OWL_BUTTON_F1 1u
#define OWL_BUTTON_F2 2u

#endif
