// The controllers of a running game: one piece of memory that the app, the games and Wine's controller driver share.
// Gamepad.kt writes to the same places. Buttons, triggers and sticks are kept in the way of XInput.
#pragma once
#include <stdint.h>

#define PADS 4

struct pad {
    volatile int32_t connected;
    volatile uint32_t packet;  // goes up with every change
    volatile uint16_t buttons;
    volatile uint8_t triggers[2];  // left, right
    volatile int16_t sticks[4];    // left x and y, right x and y. Right and up count up.
    volatile uint16_t rumble[2];   // the strong and the weak motor, written by Windows
    uint32_t unused[2];
};

struct pads {
    struct pad pad[PADS];
    volatile uint32_t changes;  // goes up with every change of any controller, and wakes those who wait for one
};
