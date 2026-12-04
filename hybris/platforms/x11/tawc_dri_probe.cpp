/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "tawc_dri_probe.h"

#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>

extern "C" {
#include <xcb/xcbext.h>
}

#include "tawc_dri_protocol.h"

/* Defined in x11_window.cpp (hidden; local to this module). */
extern xcb_extension_t tawc_dri_ext;

int tawc_dri_probe(xcb_connection_t *conn, struct tawc_dri_info *out)
{
    if (!conn || !out)
        return 0;

    out->present = 0;
    out->opcode = 0;
    out->server_v03 = 0;

    xcb_query_extension_cookie_t qe_c =
        xcb_query_extension(conn, (uint16_t)strlen(TAWC_DRI_NAME),
                            TAWC_DRI_NAME);
    xcb_query_extension_reply_t *qe =
        xcb_query_extension_reply(conn, qe_c, NULL);
    if (!qe || !qe->present) {
        free(qe);
        return 0;
    }
    out->opcode = qe->major_opcode;
    out->present = 1;
    free(qe);

    tawc_dri_query_version_req vq = {};
    vq.length = sizeof(vq) / 4;
    vq.major_version = TAWC_DRI_MAJOR;
    vq.minor_version = TAWC_DRI_MINOR;
    struct iovec iov[3];
    iov[2].iov_base = &vq;
    iov[2].iov_len  = sizeof(vq);
    xcb_protocol_request_t vq_req = {};
    vq_req.count  = 1;
    vq_req.ext    = &tawc_dri_ext;
    vq_req.opcode = X_TAWCDRI_QueryVersion;
    vq_req.isvoid = 0;
    unsigned int seq = xcb_send_request(conn, XCB_REQUEST_CHECKED,
                                        &iov[2], &vq_req);
    xcb_generic_error_t *err = NULL;
    tawc_dri_query_version_reply *vr =
        (tawc_dri_query_version_reply *)xcb_wait_for_reply(conn, seq, &err);
    if (vr) {
        out->server_v03 =
            vr->major_version == TAWC_DRI_MAJOR && vr->minor_version >= 3;
        free(vr);
    } else {
        free(err);
    }
    return 1;
}

int tawc_x11_get_geometry(xcb_connection_t *conn, xcb_window_t win,
                          unsigned int *width, unsigned int *height)
{
    if (width)  *width  = 1;
    if (height) *height = 1;
    if (!conn || xcb_connection_has_error(conn))
        return 0;

    xcb_get_geometry_reply_t *gg =
        xcb_get_geometry_reply(conn, xcb_get_geometry(conn, win), NULL);
    if (!gg)
        return 0;
    if (width)  *width  = gg->width  ? gg->width  : 1;
    if (height) *height = gg->height ? gg->height : 1;
    free(gg);
    return 1;
}
