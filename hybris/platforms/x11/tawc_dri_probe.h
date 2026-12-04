/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * Shared TAWC-DRI probing/geometry helpers for the X11 platform code.
 * Compiled into both eglplatform_x11.so and the Vulkan platform plugin
 * (the same way platforms/wayland/wayland_window_common.cpp is shared).
 */

#ifndef LIBHYBRIS_TAWC_DRI_PROBE_H
#define LIBHYBRIS_TAWC_DRI_PROBE_H

#include <stdint.h>

extern "C" {
#include <xcb/xcb.h>
}

struct tawc_dri_info {
    int present;      /* extension advertised */
    uint8_t opcode;   /* major opcode */
    int server_v03;   /* speaks TAWC-DRI >= 0.3 (serial + events) */
};

/* QueryExtension + QueryVersion on `conn`. Returns non-zero if the
 * extension is present (out->present set); out->server_v03 is 0 if the
 * version probe failed. */
int tawc_dri_probe(xcb_connection_t *conn, struct tawc_dri_info *out);

/* Current window size; falls back to 1x1 on failure. */
int tawc_x11_get_geometry(xcb_connection_t *conn, xcb_window_t win,
                          unsigned int *width, unsigned int *height);

#endif
