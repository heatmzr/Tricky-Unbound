/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 heatmzr */
/*
 * lightcaps.h -- one "Controller lights" setting for every device, offering
 * only what the devices connected now can show.
 *
 * The setting: 0 off, 1 the rider's colour, 2 the colour and the boost meter
 * (OT_PAD_LIGHTS). Each device says what its lights can do; the menu offers
 * the choices at least one of them has, and each device shows the nearest
 * thing it can. The player's choice is kept as chosen: plugging in a simpler
 * controller never changes the saved value.
 */
#ifndef OT_LIGHTCAPS_H
#define OT_LIGHTCAPS_H

#define LIGHTCAP_COLOUR 1u  /* any colour: a DualSense's or DualShock 4's light bar, a handheld's stick rings */
#define LIGHTCAP_ROW    2u  /* a row of player lights: a DualSense */
#define LIGHTCAP_ZONES  4u  /* several lamps with a colour each: a handheld's stick rings */

/* What a device shows when the setting is want. */
static inline int light_effective(int want, unsigned caps)
{
    if (want >= 2 && (caps & (LIGHTCAP_ROW | LIGHTCAP_ZONES))) return 2;
    return want >= 1 && (caps & LIGHTCAP_COLOUR) ? 1 : 0;
}

/* Is this choice worth offering, with these devices connected? caps[] has
 * one entry per device. No device with lights: only "off", and the menu
 * leaves the setting out. */
static inline int light_offered(int choice, const unsigned *caps, int n)
{
    int i;
    if (choice == 0) return 1;
    for (i = 0; i < n; i++) if (light_effective(choice, caps[i]) == choice) return 1;
    return 0;
}

/* The choice the menu shows as picked: the saved one, or the nearest offered. */
static inline int light_shown(int want, const unsigned *caps, int n)
{
    while (want > 0 && !light_offered(want, caps, n)) want--;
    return want < 0 ? 0 : want;
}

#endif
