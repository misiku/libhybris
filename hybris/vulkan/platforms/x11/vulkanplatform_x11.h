/*
 * SPDX-License-Identifier: Apache-2.0
 *
 * X11 (XCB/Xlib) surface glue for the tawc Vulkan platform. Compiled
 * into the default vulkanplatform_wayland.so; the vendor driver still
 * sees a VK_KHR_android_surface, backed by an X11NativeWindow that
 * ships AHBs through TAWC-DRI to the tawc-patched Xwayland.
 */

#ifndef LIBHYBRIS_VULKANPLATFORM_X11_H
#define LIBHYBRIS_VULKANPLATFORM_X11_H

#include <stdint.h>

extern "C" {
#define VK_USE_PLATFORM_ANDROID_KHR 1
#include <vulkan/vulkan.h>
#include <xcb/xcb.h>
}

struct tawc_vk_x11_surface;

/* Create an X11-backed Android/Vulkan surface. `create_android` is the
 * vendor driver's vkCreateAndroidSurfaceKHR. */
VkResult tawc_vk_x11_create(xcb_connection_t *conn,
                            xcb_window_t win,
                            VkInstance instance,
                            PFN_vkCreateAndroidSurfaceKHR create_android,
                            const VkAllocationCallbacks *allocator,
                            VkSurfaceKHR *out_surface,
                            struct tawc_vk_x11_surface **out_handle);

void tawc_vk_x11_destroy(struct tawc_vk_x11_surface *surface);

/* Current X-window size (for surface capabilities). */
void tawc_vk_x11_query_size(struct tawc_vk_x11_surface *surface,
                            uint32_t *width, uint32_t *height);

/* Align the buffer pool with the swapchain extent the driver is about
 * to create. Does not touch the X window. */
void tawc_vk_x11_set_buffers_dimensions(struct tawc_vk_x11_surface *surface,
                                        uint32_t width, uint32_t height);

#endif
