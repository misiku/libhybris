/****************************************************************************************
 **
 ** Copyright (C) 2013-2022 Jolla Ltd.
 ** All rights reserved.
 **
 ** This file is part of Wayland enablement for libhybris
 **
 ** You may use this file under the terms of the GNU Lesser General
 ** Public License version 2.1 as published by the Free Software Foundation
 ** and appearing in the file license.lgpl included in the packaging
 ** of this file.
 **
 ** This library is free software; you can redistribute it and/or
 ** modify it under the terms of the GNU Lesser General Public
 ** License version 2.1 as published by the Free Software Foundation
 ** and appearing in the file license.lgpl included in the packaging
 ** of this file.
 **
 ** This library is distributed in the hope that it will be useful,
 ** but WITHOUT ANY WARRANTY; without even the implied warranty of
 ** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
 ** Lesser General Public License for more details.
 **
 ****************************************************************************************/


#include <android-config.h>
#include <hardware/gralloc.h>
#include "wayland_window.h"
#include <wayland-egl-backend.h>
#include <assert.h>
#include <errno.h>
#include <inttypes.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "logging.h"
#include <vulkanhybris.h>

#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=2 || ANDROID_VERSION_MAJOR>=5
extern "C" {
#include <sync/sync.h>
}
#endif

static void
wl_buffer_release(void *data, struct wl_buffer *buffer)
{
    WaylandNativeWindow *win = static_cast<WaylandNativeWindow *>(data);
    win->releaseBuffer(buffer);
}

static struct wl_buffer_listener wl_buffer_listener = {
    wl_buffer_release
};

static void
wayland_frame_callback(void *data, struct wl_callback *callback, uint32_t time)
{
    WaylandNativeWindow *surface = static_cast<WaylandNativeWindow *>(data);
    surface->frame();
    wl_callback_destroy(callback);
}

static const struct wl_callback_listener frame_listener = {
    wayland_frame_callback
};

void WaylandNativeWindow::destroyWlEGLWindow()
{
    wl_egl_window_destroy(m_window);
}

int WaylandNativeWindow::dequeueBuffer(BaseNativeWindowBuffer **buffer, int *fenceFd){
    HYBRIS_TRACE_BEGIN("wayland-platform", "dequeueBuffer", "");

    WaylandNativeWindowBuffer *wnb=NULL;
    TRACE("%p", buffer);

    lock();
    readQueue(false);

    tawc_win_trace("dequeue win=%dx%d fmt=%d usage=0x%llx free=%d bufs=%zu",
                   m_width, m_height, m_format, (unsigned long long)m_usage,
                   m_freeBufs, m_bufList.size());

    HYBRIS_TRACE_BEGIN("wayland-platform", "dequeueBuffer_wait_for_buffer", "");

    HYBRIS_TRACE_COUNTER("wayland-platform", "m_freeBufs", "%i", m_freeBufs);

    while (m_freeBufs==0) {
        HYBRIS_TRACE_COUNTER("wayland-platform", "m_freeBufs", "%i", m_freeBufs);
        readQueue(true);
    }

    std::list<WaylandNativeWindowBuffer *>::iterator it = m_bufList.begin();
    for (; it != m_bufList.end(); ++it)
    {
         if ((*it)->busy)
             continue;
         if ((*it)->youngest == 1)
             continue;
         break;
    }

    if (it==m_bufList.end()) {
        HYBRIS_TRACE_BEGIN("wayland-platform", "dequeueBuffer_worst_case_scenario", "");
        HYBRIS_TRACE_END("wayland-platform", "dequeueBuffer_worst_case_scenario", "");

        it = m_bufList.begin();
        for (; it != m_bufList.end() && (*it)->busy; ++it)
        {}

    }
    if (it==m_bufList.end()) {
        *buffer = 0;
        *fenceFd = -1;
        unlock();
        HYBRIS_TRACE_BEGIN("wayland-platform", "dequeueBuffer_no_free_buffers", "");
        HYBRIS_TRACE_END("wayland-platform", "dequeueBuffer_no_free_buffers", "");
        TRACE("%p: no free buffers", buffer);
        return NO_ERROR;
    }

    wnb = *it;
    assert(wnb!=NULL);
    HYBRIS_TRACE_END("wayland-platform", "dequeueBuffer_wait_for_buffer", "");

    /* If the buffer doesn't match the window anymore, re-allocate */
    if (wnb->width != m_width || wnb->height != m_height
        || wnb->format != m_format || wnb->usage != m_usage)
    {
        TRACE("wnb:%p,win:%p %i,%i %i,%i x%x,x%x x%x,x%" PRIx64,
            wnb,m_window,
            wnb->width,m_width, wnb->height,m_height,
            wnb->format,m_format, wnb->usage, m_usage);
        tawc_win_trace("  realloc %dx%d fmt=%d usage=0x%llx -> %dx%d fmt=%d usage=0x%llx",
                       wnb->width, wnb->height, wnb->format,
                       (unsigned long long)wnb->usage, m_width, m_height,
                       m_format, (unsigned long long)m_usage);
        destroyBuffer(wnb);
        m_bufList.erase(it);
        wnb = addBuffer();
    }

    wnb->busy = 1;
    *buffer = wnb;
    --m_freeBufs;

    tawc_win_trace("dequeue -> buf=%p %dx%d stride=%u fmt=%d usage=0x%llx free=%d",
                   (void *)wnb, wnb->width, wnb->height, wnb->stride,
                   wnb->format, (unsigned long long)wnb->usage, m_freeBufs);

    HYBRIS_TRACE_COUNTER("wayland-platform", "m_freeBufs", "%i", m_freeBufs);
    HYBRIS_TRACE_BEGIN("wayland-platform", "dequeueBuffer_gotBuffer", "-%p", wnb);
    HYBRIS_TRACE_END("wayland-platform", "dequeueBuffer_gotBuffer", "-%p", wnb);
    HYBRIS_TRACE_END("wayland-platform", "dequeueBuffer_wait_for_buffer", "");

    *fenceFd = -1;

    unlock();
    return NO_ERROR;
}

static long elapsedMs(const struct timespec &t0)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t0.tv_sec) * 1000 +
           (now.tv_nsec - t0.tv_nsec) / 1000000;
}

/* Wait for the callback requested by the previous present, but never
 * longer than timeout_ms. A compositor may legally withhold frame
 * callbacks (it stops ticking while the host is not visible), and an
 * unbounded dispatch here blocks the client inside present. On timeout
 * the callback is dropped and presenting continues: wl_buffer.release,
 * not this callback, is what frees the buffer.
 *
 * Called with the window mutex held; other readQueue callers take the
 * same mutex, so this thread is the only one dispatching wl_queue. */
int WaylandNativeWindow::waitForFrameCallback(int timeout_ms)
{
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (;;) {
        if (readQueue(false) < 0)
            return -1;
        if (!this->frame_callback)
            return 0;

        long elapsed = elapsedMs(t0);
        if (elapsed >= timeout_ms) {
            HYBRIS_WARN("wayland-platform: no frame callback within %d ms; "
                        "presenting without pacing", timeout_ms);
            wl_callback_destroy(this->frame_callback);
            this->frame_callback = NULL;
            return 0;
        }

        if (wl_display_prepare_read_queue(m_display, wl_queue) != 0) {
            /* Another thread owns the display read. Let it make progress;
             * its read wakes on whatever the compositor sends next. */
            if (wl_display_dispatch_queue_pending(m_display, wl_queue) < 0)
                return -1;
            struct timespec pause = { 0, 1000000 };
            nanosleep(&pause, NULL);
            continue;
        }
        wl_display_flush(m_display);
        struct pollfd pfd;
        pfd.fd = wl_display_get_fd(m_display);
        pfd.events = POLLIN;
        pfd.revents = 0;
        long slice = timeout_ms - elapsed;
        if (slice > 20)
            slice = 20;
        int pr = poll(&pfd, 1, (int)slice);
        if (pr > 0) {
            if (wl_display_read_events(m_display) < 0)
                return -1;
            if (wl_display_dispatch_queue_pending(m_display, wl_queue) < 0)
                return -1;
        } else {
            wl_display_cancel_read(m_display);
            if (pr < 0 && errno != EINTR)
                return -1;
        }
    }
}

void WaylandNativeWindow::presentBuffer(WaylandNativeWindowBuffer *wnb)
{
    int ret = 0;
    if (!m_window) {
        return;
    }

    ret = readQueue(false);
    if (this->frame_callback) {
        static const char *frame_timeout_env =
            getenv("HYBRIS_WAYLAND_FRAME_TIMEOUT_MS");
        int frame_timeout_ms = frame_timeout_env ? atoi(frame_timeout_env) : 150;
        if (frame_timeout_ms < 0)
            frame_timeout_ms = 0;
        if (frame_timeout_ms > 2000)
            frame_timeout_ms = 2000;
        ret = waitForFrameCallback(frame_timeout_ms);
    }
    if (ret < 0) {
        HYBRIS_TRACE_END("wayland-platform", "queueBuffer_wait_for_frame_callback", "");
        return;
    }

    if (m_swap_interval > 0) {
        this->frame_callback = wl_surface_frame(wl_surface_wrapper);
        wl_callback_add_listener(this->frame_callback, &frame_listener, this);
    }

    if (wnb) {
        assert(wnb->busy == 1);

        if (!wnb->wlbuffer) {
            wnb->init(m_android_wlegl, m_display, wl_queue);
            TRACE("%p add listener with %p inside", wnb, wnb->wlbuffer);
            wl_buffer_add_listener(wnb->wlbuffer, &wl_buffer_listener, this);
        }

        wl_surface_attach(wl_surface_wrapper, wnb->wlbuffer, 0, 0);

        m_window->attached_width = wnb->width;
        m_window->attached_height = wnb->height;

        fronted.push_back(wnb);
    }

    // If the compositor doesn't support damage_buffer, we deliberately
    // ignore the damage region and post maximum damage, due to
    // https://bugs.freedesktop.org/78190
    if (wl_proxy_get_version((struct wl_proxy *) wl_surface_wrapper) >=
        WL_SURFACE_DAMAGE_BUFFER_SINCE_VERSION) {
        if (m_damage_n_rects > 0 && m_window->attached_height > 0) {
            for (size_t i = 0; i < m_damage_n_rects; i++) {
                const android_native_rect_t *rect = &m_damage_rects[i];
                wl_surface_damage_buffer(wl_surface_wrapper,
                                         rect->left, m_window->attached_height - rect->top - rect->bottom,
                                         rect->right, rect->bottom);
            }
        } else if (wnb) {
            wl_surface_damage_buffer(wl_surface_wrapper, 0, 0, INT32_MAX, INT32_MAX);
        }
    } else if (wnb) {
        wl_surface_damage(wl_surface_wrapper, 0, 0, INT32_MAX, INT32_MAX);
    }

    wl_surface_commit(wl_surface_wrapper);

    // If we're not waiting for a frame callback then we'll at least throttle
    // to a sync callback so that we always give a chance for the compositor to
    // handle the commit and send a release event before checking for a free buffer.
    if (this->frame_callback == NULL) {
        this->frame_callback = wl_display_sync(wl_dpy_wrapper);
        wl_callback_add_listener(this->frame_callback, &frame_listener, this);
    }

    wl_display_flush(m_display);

    // TODO damage areas
    m_damage_rects = NULL;
    m_damage_n_rects = 0;
}

static int debugenvchecked = 0;

int WaylandNativeWindow::queueBuffer(BaseNativeWindowBuffer* buffer, int fenceFd)
{
    WaylandNativeWindowBuffer *wnb = (WaylandNativeWindowBuffer*) buffer;

    HYBRIS_TRACE_BEGIN("wayland-platform", "queueBuffer", "-%p", wnb);
    lock();

    tawc_win_trace("queue buf=%p %dx%d stride=%u fmt=%d usage=0x%llx busy=%d fence=%d",
                   (void *)wnb, wnb->width, wnb->height, wnb->stride,
                   wnb->format, (unsigned long long)wnb->usage, wnb->busy,
                   fenceFd);

    if (debugenvchecked == 0)
    {
        if (getenv("HYBRIS_WAYLAND_DUMP_BUFFERS") != NULL)
            debugenvchecked = 2;
        else
            debugenvchecked = 1;
    }
    if (debugenvchecked == 2)
    {
        HYBRIS_TRACE_BEGIN("wayland-platform", "queueBuffer_dumping_buffer", "-%p", wnb);
        hybris_dump_buffer_to_file(wnb->getNativeBuffer());
        HYBRIS_TRACE_END("wayland-platform", "queueBuffer_dumping_buffer", "-%p", wnb);

    }

#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=2 || ANDROID_VERSION_MAJOR>=5
    HYBRIS_TRACE_BEGIN("wayland-platform", "queueBuffer_waiting_for_fence", "-%p", wnb);
    if (fenceFd >= 0)
    {
        sync_wait(fenceFd, -1);
        close(fenceFd);
    }
    HYBRIS_TRACE_END("wayland-platform", "queueBuffer_waiting_for_fence", "-%p", wnb);
#endif

    // Fence wait must precede attach+commit. The Wayland compositor sees the
    // buffer the instant we commit; it has no linux_drm_syncobj or equivalent
    // to wait on per-commit fences. If we committed while the GPU was still
    // writing, the compositor would composite whatever partial/empty content
    // was in the buffer at that moment.
    presentBuffer(wnb);

    HYBRIS_TRACE_COUNTER("wayland-platform", "fronted.size", "%lu", fronted.size());
    HYBRIS_TRACE_END("wayland-platform", "queueBuffer", "-%p", wnb);
    unlock();

    return NO_ERROR;
}

// vim: noai:ts=4:sw=4:ss=4:expandtab
