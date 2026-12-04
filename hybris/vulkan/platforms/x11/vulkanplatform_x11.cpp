/*
 * SPDX-License-Identifier: Apache-2.0
 */

#include "vulkanplatform_x11.h"

#include <stdlib.h>

#include "x11_window.h"
#include "tawc_dri_probe.h"
#include "logging.h"

struct tawc_vk_x11_surface {
    X11NativeWindow *window;
};

VkResult tawc_vk_x11_create(xcb_connection_t *conn,
                            xcb_window_t win,
                            VkInstance instance,
                            PFN_vkCreateAndroidSurfaceKHR create_android,
                            const VkAllocationCallbacks *allocator,
                            VkSurfaceKHR *out_surface,
                            struct tawc_vk_x11_surface **out_handle)
{
    if (!conn || !create_android || !out_surface || !out_handle)
        return VK_ERROR_INITIALIZATION_FAILED;

    struct tawc_dri_info info;
    if (!tawc_dri_probe(conn, &info)) {
        HYBRIS_ERROR("vulkan-x11: TAWC-DRI extension not advertised by the "
                     "X server; needs a tawc-patched Xwayland");
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    unsigned int w = 1, h = 1;
    tawc_x11_get_geometry(conn, win, &w, &h);

    X11NativeWindow *window = new X11NativeWindow(conn, win, info.opcode,
                                                  w, h, info.server_v03 != 0,
                                                  X11_WINDOW_VULKAN);
    window->common.incRef(&window->common);

    /* The compositor configures a mapped X11 toplevel to the host size,
     * but that configure can land after the client mapped the window and
     * before it creates its swapchain. Waiting for it keeps the first
     * swapchain host-sized: no 500x500 flash on xcb clients, and xlib
     * clients (which stop selecting StructureNotify) follow the resize
     * too. Windows the WM never resizes just pay the timeout once. */
    static const char *config_timeout_env = getenv("TAWC_X11_CONFIG_TIMEOUT_MS");
    int config_timeout_ms = config_timeout_env ? atoi(config_timeout_env) : 750;
    if (config_timeout_ms < 0)
        config_timeout_ms = 0;
    if (config_timeout_ms > 2000)
        config_timeout_ms = 2000;
    window->waitForConfiguredSize(w, h, config_timeout_ms);

    VkAndroidSurfaceCreateInfoKHR create;
    create.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    create.pNext = NULL;
    create.flags = 0;
    create.window = (ANativeWindow *)static_cast<BaseNativeWindow *>(window);

    VkResult result = create_android(instance, &create, allocator, out_surface);
    if (result != VK_SUCCESS) {
        HYBRIS_ERROR("vulkan-x11: vkCreateAndroidSurfaceKHR failed (%d)",
                     (int)result);
        window->common.decRef(&window->common);
        return result;
    }

    struct tawc_vk_x11_surface *surface = new tawc_vk_x11_surface;
    surface->window = window;
    *out_handle = surface;
    return VK_SUCCESS;
}

void tawc_vk_x11_destroy(struct tawc_vk_x11_surface *surface)
{
    if (!surface)
        return;
    surface->window->common.decRef(&surface->window->common);
    delete surface;
}

void tawc_vk_x11_query_size(struct tawc_vk_x11_surface *surface,
                            uint32_t *width, uint32_t *height)
{
    unsigned int w = 1, h = 1;
    if (surface && surface->window)
        surface->window->queryWindowSize(&w, &h);
    if (width)  *width  = w;
    if (height) *height = h;
}

void tawc_vk_x11_set_buffers_dimensions(struct tawc_vk_x11_surface *surface,
                                        uint32_t width, uint32_t height)
{
    if (!surface || !surface->window)
        return;
    ANativeWindow *window = static_cast<ANativeWindow *>(surface->window);
    window->perform(window, NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS,
                    (int)width, (int)height);
}
