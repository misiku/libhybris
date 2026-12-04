/*
 * Copyright (c) 2022 Jolla Ltd.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <android-config.h>
#include <assert.h>
#include <algorithm>
#include <map>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

/* WANT_X11 comes from the autotools config; include it before the
 * Vulkan headers so the platform macros below can be selected. */
#include "config.h"

#define VK_USE_PLATFORM_ANDROID_KHR 1
#define VK_USE_PLATFORM_WAYLAND_KHR 1
#ifdef WANT_X11
#define VK_USE_PLATFORM_XCB_KHR 1
#define VK_USE_PLATFORM_XLIB_KHR 1
#endif

#include "ws.h"

extern "C" {
#include <vulkanplatformcommon.h>
};
#include <vulkanhybris.h>

extern "C" {
#include <wayland-client.h>
#include <wayland-egl.h>
}

#include <vulkan/vulkan.h>

#ifdef WANT_X11
extern "C" {
#include <xcb/xcb.h>
#include <X11/Xlib.h>
#include <X11/Xlib-xcb.h>
}
#include "vulkanplatform_x11.h"
#include "x11_window.h"
#endif

#include <hybris/gralloc/gralloc.h>
#include <hybris/common/binding.h>
#include "logging.h"
#include "server_wlegl_buffer.h"
#include "wayland-android-client-protocol.h"
#include "wayland_window.h"

struct WaylandDisplay {
    wl_display *wl_dpy;
    wl_event_queue *queue;
    wl_registry *registry;
    android_wlegl *wlegl;
    WaylandNativeWindow *window;
    wl_display *wl_dpy_wrapper;
};

enum SurfaceKind {
    SK_WAYLAND,
#ifdef WANT_X11
    SK_XCB,
    SK_XLIB,
#endif
};

struct SurfaceEntry {
    enum SurfaceKind kind;
    struct WaylandDisplay *wdpy;              /* SK_WAYLAND */
#ifdef WANT_X11
    struct tawc_vk_x11_surface *x11;          /* SK_XCB / SK_XLIB */
#endif
};

static bool init_done = false;

/* Keep track of active Vulkan window surfaces. */
static std::map<VkSurfaceKHR, struct SurfaceEntry> _surface_map;

static bool surface_has_mapping(VkSurfaceKHR surface)
{
    return _surface_map.find(surface) != _surface_map.end();
}

static void surface_push_mapping(VkSurfaceKHR surface,
                                 const struct SurfaceEntry &entry)
{
    assert(!surface_has_mapping(surface));
    _surface_map[surface] = entry;
}

static bool surface_pop_mapping(VkSurfaceKHR surface,
                                struct SurfaceEntry *out)
{
    std::map<VkSurfaceKHR, struct SurfaceEntry>::iterator it =
        _surface_map.find(surface);
    if (it == _surface_map.end())
        return false;
    *out = it->second;
    _surface_map.erase(it);
    return true;
}

static struct SurfaceEntry *surface_get_mapping(VkSurfaceKHR surface)
{
    std::map<VkSurfaceKHR, struct SurfaceEntry>::iterator it =
        _surface_map.find(surface);
    if (it == _surface_map.end())
        return NULL;
    return &it->second;
}

static VkResult (*_vkCreateAndroidSurfaceKHR)(VkInstance instance, const VkAndroidSurfaceCreateInfoKHR *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkSurfaceKHR *pSurface) = NULL;
static PFN_vkVoidFunction (*_vkDestroySurfaceKHR)(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* pAllocator) = NULL;
static VkResult (*_vkEnumerateInstanceExtensionProperties)(const char *pLayerName, uint32_t *pPropertyCount, VkExtensionProperties *pProperties) = NULL;
static VkResult (*_vkCreateInstance)(const VkInstanceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkInstance *pInstance) = NULL;
static PFN_vkVoidFunction (*_vkGetInstanceProcAddr)(VkInstance instance, const char *pName) = NULL;

extern "C" void waylandws_init_module(struct ws_vulkan_interface *vulkan_iface)
{
    if (init_done) {
        return;
    }
    hybris_gralloc_initialize(0);
    vulkanplatformcommon_init(vulkan_iface);
    init_done = true;
}

static void registry_handle_global(void *data, wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    WaylandDisplay *dpy = (WaylandDisplay *)data;

    if (strcmp(interface, "android_wlegl") == 0) {
        dpy->wlegl = static_cast<struct android_wlegl *>(wl_registry_bind(registry, name, &android_wlegl_interface, std::min(2u, version)));
    }
}

static const wl_registry_listener registry_listener = {
    registry_handle_global
};

static void callback_done(void *data, wl_callback *cb, uint32_t d)
{
    WaylandDisplay *dpy = (WaylandDisplay *)data;

    wl_callback_destroy(cb);
    if (!dpy->wlegl) {
        fprintf(stderr, "Fatal: the server doesn't advertise the android_wlegl global!");
        abort();
    }
}

static const wl_callback_listener callback_listener = {
    callback_done
};

/* Wait until the registry roundtrip has delivered the android_wlegl
 * global. wl_display_dispatch_queue returns the number of events it
 * dispatched, so a positive return is normal progress, not completion:
 * stopping at the first non-zero dispatch can leave wlegl NULL if the
 * globals arrive in several batches, and the window then crashes on its
 * first present in wlbuffer_from_native_handle. */
static bool wait_for_wlegl(WaylandDisplay *wdpy)
{
    int ret;
    do {
        ret = wl_display_dispatch_queue(wdpy->wl_dpy, wdpy->queue);
    } while (ret >= 0 && !wdpy->wlegl);
    return wdpy->wlegl != NULL;
}

void freeWaylandDisplay(WaylandDisplay *wdpy)
{
    // We still have the sync callback on flight, wait for it to arrive
    (void)wait_for_wlegl(wdpy);
    if (wdpy->wlegl)
        android_wlegl_destroy(wdpy->wlegl);
    wl_registry_destroy(wdpy->registry);
    wl_proxy_wrapper_destroy(wdpy->wl_dpy_wrapper);
    wl_event_queue_destroy(wdpy->queue);
    delete wdpy;
}

static VkResult waylandws_vkEnumerateInstanceExtensionProperties(const char* pLayerName, uint32_t* pPropertyCount, VkExtensionProperties* pProperties)
{
    VkResult res;

    if (_vkEnumerateInstanceExtensionProperties == NULL) {
        _vkEnumerateInstanceExtensionProperties = (VkResult (*)(const char*, uint32_t*, VkExtensionProperties*))
            (*_vkGetInstanceProcAddr)(NULL, "vkEnumerateInstanceExtensionProperties");
    }

    /* Layers are not translated. */
    if (pLayerName != NULL)
        return (*_vkEnumerateInstanceExtensionProperties)(pLayerName, pPropertyCount, pProperties);

    uint32_t vendor_count = 0;
    res = (*_vkEnumerateInstanceExtensionProperties)(NULL, &vendor_count, NULL);
    if (res != VK_SUCCESS)
        return res;

    std::vector<VkExtensionProperties> vendor(vendor_count);
    if (vendor_count > 0) {
        uint32_t n = vendor_count;
        res = (*_vkEnumerateInstanceExtensionProperties)(NULL, &n, vendor.data());
        if (res != VK_SUCCESS && res != VK_INCOMPLETE)
            return res;
        vendor.resize(n);
    }

    /* The vendor only knows VK_KHR_android_surface. Rename it to wayland
     * and append the X11 surface extensions this platform implements. */
    std::vector<VkExtensionProperties> list;
    list.reserve(vendor.size() + 3);
    bool have_wayland = false;
#ifdef WANT_X11
    bool have_xcb = false;
    bool have_xlib = false;
#endif
    for (size_t i = 0; i < vendor.size(); i++) {
        VkExtensionProperties e = vendor[i];
        if (strcmp(e.extensionName, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME) == 0) {
            memset(e.extensionName, 0, sizeof(e.extensionName));
            strncpy(e.extensionName, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME,
                    VK_MAX_EXTENSION_NAME_SIZE - 1);
        }
        if (strcmp(e.extensionName, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME) == 0) {
            have_wayland = true;
        }
#ifdef WANT_X11
        else if (strcmp(e.extensionName, VK_KHR_XCB_SURFACE_EXTENSION_NAME) == 0) {
            have_xcb = true;
        } else if (strcmp(e.extensionName, VK_KHR_XLIB_SURFACE_EXTENSION_NAME) == 0) {
            have_xlib = true;
        }
#endif
        list.push_back(e);
    }
    auto append = [&list](const char *name) {
        VkExtensionProperties e;
        memset(&e, 0, sizeof(e));
        strncpy(e.extensionName, name, VK_MAX_EXTENSION_NAME_SIZE - 1);
        e.specVersion = 6;
        list.push_back(e);
    };
    if (!have_wayland)
        append(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
#ifdef WANT_X11
    if (!have_xcb)
        append(VK_KHR_XCB_SURFACE_EXTENSION_NAME);
    if (!have_xlib)
        append(VK_KHR_XLIB_SURFACE_EXTENSION_NAME);
#endif

    if (pProperties == NULL) {
        *pPropertyCount = (uint32_t)list.size();
        return VK_SUCCESS;
    }

    uint32_t capacity = *pPropertyCount;
    uint32_t written = std::min(capacity, (uint32_t)list.size());
    if (written > 0)
        memcpy(pProperties, list.data(), written * sizeof(VkExtensionProperties));
    *pPropertyCount = written;
    return written < (uint32_t)list.size() ? VK_INCOMPLETE : VK_SUCCESS;
}

VkResult waylandws_vkCreateInstance(const VkInstanceCreateInfo *pCreateInfo, const VkAllocationCallbacks *pAllocator, VkInstance *pInstance)
{
    VkInstanceCreateInfo createInfo = *pCreateInfo;
    VkResult result;

    if (_vkCreateInstance == NULL) {
        _vkCreateInstance = (VkResult (*)(const VkInstanceCreateInfo *, const VkAllocationCallbacks *, VkInstance *))
            (*_vkGetInstanceProcAddr)(NULL, "vkCreateInstance");
    }

    /* The vendor instance only knows VK_KHR_android_surface: drop every
     * platform surface extension the app enabled and add android once. */
    std::vector<const char *> enabled;
    enabled.reserve(pCreateInfo->enabledExtensionCount + 1);
    bool want_android = false;
    for (uint32_t i = 0; i < pCreateInfo->enabledExtensionCount; i++) {
        const char *name = pCreateInfo->ppEnabledExtensionNames[i];
        if (strcmp(name, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME) == 0 ||
            strcmp(name, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME) == 0) {
            want_android = true;
            continue;
        }
#ifdef WANT_X11
        if (strcmp(name, VK_KHR_XCB_SURFACE_EXTENSION_NAME) == 0 ||
            strcmp(name, VK_KHR_XLIB_SURFACE_EXTENSION_NAME) == 0) {
            want_android = true;
            continue;
        }
#endif
        enabled.push_back(name);
    }
    if (want_android)
        enabled.push_back(VK_KHR_ANDROID_SURFACE_EXTENSION_NAME);
    createInfo.enabledExtensionCount = (uint32_t)enabled.size();
    createInfo.ppEnabledExtensionNames =
        enabled.empty() ? NULL : enabled.data();

    result = (*_vkCreateInstance)(&createInfo, pAllocator, pInstance);
    return result;
}

static VkResult waylandws_vkCreateWaylandSurfaceKHR(VkInstance instance,
        const VkWaylandSurfaceCreateInfoKHR* pCreateInfo,
        const VkAllocationCallbacks* pAllocator,
        VkSurfaceKHR* pSurface)
{
    VkAndroidSurfaceCreateInfoKHR createInfo;
    VkResult result;
    WaylandDisplay *wdpy = new WaylandDisplay;
    WaylandNativeWindow *win;
    struct wl_egl_window *window;

    HYBRIS_TRACE_BEGIN("hybris-vulkan", "vkCreateWaylandSurfaceKHR", "");

    if (_vkCreateAndroidSurfaceKHR == NULL) {
        _vkCreateAndroidSurfaceKHR = (VkResult (*)(VkInstance, const VkAndroidSurfaceCreateInfoKHR *, const VkAllocationCallbacks *, VkSurfaceKHR *))
            (*_vkGetInstanceProcAddr)(instance, "vkCreateAndroidSurfaceKHR");
    }

    wdpy->wl_dpy = pCreateInfo->display;
    wdpy->wlegl = NULL;
    wdpy->queue = wl_display_create_queue(wdpy->wl_dpy);
    wdpy->wl_dpy_wrapper = (struct wl_display *) wl_proxy_create_wrapper(wdpy->wl_dpy);
    wl_proxy_set_queue((struct wl_proxy *) wdpy->wl_dpy_wrapper, wdpy->queue);
    wdpy->registry = wl_display_get_registry(wdpy->wl_dpy_wrapper);
    wl_registry_add_listener(wdpy->registry, &registry_listener, wdpy);

    wl_callback *cb = wl_display_sync(wdpy->wl_dpy_wrapper);
    wl_callback_add_listener(cb, &callback_listener, wdpy);

    if (!wait_for_wlegl(wdpy)) {
        fprintf(stderr, "Fatal: failed to bind the android_wlegl global!\n");
        wl_registry_destroy(wdpy->registry);
        wl_proxy_wrapper_destroy(wdpy->wl_dpy_wrapper);
        wl_event_queue_destroy(wdpy->queue);
        delete wdpy;
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    window = wl_egl_window_create(pCreateInfo->surface, 1, 1);

    HYBRIS_TRACE_BEGIN("native-vulkan", "vkCreateWaylandSurfaceKHR", "");

    win = new WaylandNativeWindow((struct wl_egl_window *)window, wdpy->wl_dpy, wdpy->wlegl);
    win->common.incRef(&win->common);
    createInfo.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
    createInfo.pNext = NULL;
    createInfo.flags = 0;
    createInfo.window = win;

    result = (*_vkCreateAndroidSurfaceKHR)(instance, &createInfo, pAllocator, pSurface);

    HYBRIS_TRACE_END("native-vulkan", "vkCreateWaylandSurfaceKHR", "");

    if (result == VK_SUCCESS) {
        wdpy->window = win;
        struct SurfaceEntry entry = {};
        entry.kind = SK_WAYLAND;
        entry.wdpy = wdpy;
        surface_push_mapping(*pSurface, entry);
    } else {
        HYBRIS_ERROR("vkCreateAndroidSurfaceKHR failed");
        win->common.decRef(&win->common);
        freeWaylandDisplay(wdpy);
    }

    HYBRIS_TRACE_END("hybris-vulkan", "vkCreateWaylandSurfaceKHR", "");
    return result;
}

static VkBool32 waylandws_vkGetPhysicalDeviceWaylandPresentationSupportKHR(VkPhysicalDevice physicalDevice, uint32_t queueFamilyIndex, struct wl_display* display)
{
    return VK_TRUE;
}

#ifdef WANT_X11
static VkResult waylandws_vkCreateXcbSurfaceKHR(VkInstance instance,
        const void* pCreateInfo, const VkAllocationCallbacks* pAllocator,
        VkSurfaceKHR* pSurface)
{
    const VkXcbSurfaceCreateInfoKHR *ci =
        (const VkXcbSurfaceCreateInfoKHR *)pCreateInfo;
    if (!ci || !pSurface || !ci->connection)
        return VK_ERROR_INITIALIZATION_FAILED;

    if (_vkCreateAndroidSurfaceKHR == NULL) {
        _vkCreateAndroidSurfaceKHR = (VkResult (*)(VkInstance, const VkAndroidSurfaceCreateInfoKHR *, const VkAllocationCallbacks *, VkSurfaceKHR *))
            (*_vkGetInstanceProcAddr)(instance, "vkCreateAndroidSurfaceKHR");
    }
    if (!_vkCreateAndroidSurfaceKHR)
        return VK_ERROR_INITIALIZATION_FAILED;

    struct tawc_vk_x11_surface *x11 = NULL;
    VkResult result = tawc_vk_x11_create(ci->connection, ci->window, instance,
                                         _vkCreateAndroidSurfaceKHR, pAllocator,
                                         pSurface, &x11);
    if (result == VK_SUCCESS) {
        struct SurfaceEntry entry = {};
        entry.kind = SK_XCB;
        entry.x11 = x11;
        surface_push_mapping(*pSurface, entry);
    }
    return result;
}

static VkResult waylandws_vkCreateXlibSurfaceKHR(VkInstance instance,
        const void* pCreateInfo, const VkAllocationCallbacks* pAllocator,
        VkSurfaceKHR* pSurface)
{
    const VkXlibSurfaceCreateInfoKHR *ci =
        (const VkXlibSurfaceCreateInfoKHR *)pCreateInfo;
    if (!ci || !pSurface || !ci->dpy)
        return VK_ERROR_INITIALIZATION_FAILED;

    /* Push buffered Xlib requests (XMapWindow, ...) out before the plugin
     * reads geometry and waits for the compositor's configure. */
    XFlush(ci->dpy);
    xcb_connection_t *conn = XGetXCBConnection(ci->dpy);
    if (!conn) {
        HYBRIS_ERROR("vulkan-x11: XGetXCBConnection failed");
        return VK_ERROR_INITIALIZATION_FAILED;
    }

    if (_vkCreateAndroidSurfaceKHR == NULL) {
        _vkCreateAndroidSurfaceKHR = (VkResult (*)(VkInstance, const VkAndroidSurfaceCreateInfoKHR *, const VkAllocationCallbacks *, VkSurfaceKHR *))
            (*_vkGetInstanceProcAddr)(instance, "vkCreateAndroidSurfaceKHR");
    }
    if (!_vkCreateAndroidSurfaceKHR)
        return VK_ERROR_INITIALIZATION_FAILED;

    struct tawc_vk_x11_surface *x11 = NULL;
    VkResult result = tawc_vk_x11_create(conn, (xcb_window_t)ci->window,
                                         instance, _vkCreateAndroidSurfaceKHR,
                                         pAllocator, pSurface, &x11);
    if (result == VK_SUCCESS) {
        struct SurfaceEntry entry = {};
        entry.kind = SK_XLIB;
        entry.x11 = x11;
        surface_push_mapping(*pSurface, entry);
    }
    return result;
}

static VkBool32 waylandws_vkGetPhysicalDeviceXcbPresentationSupportKHR(VkPhysicalDevice physicalDevice, uint32_t queueFamilyIndex, void* connection, uint32_t visual_id)
{
    (void)physicalDevice; (void)queueFamilyIndex; (void)connection; (void)visual_id;
    return VK_TRUE;
}

static VkBool32 waylandws_vkGetPhysicalDeviceXlibPresentationSupportKHR(VkPhysicalDevice physicalDevice, uint32_t queueFamilyIndex, void* dpy, unsigned long visualID)
{
    (void)physicalDevice; (void)queueFamilyIndex; (void)dpy; (void)visualID;
    return VK_TRUE;
}
#endif /* WANT_X11 */

static void waylandws_vkDestroySurfaceKHR(VkInstance instance, VkSurfaceKHR surface, const VkAllocationCallbacks* pAllocator)
{
    if (_vkDestroySurfaceKHR == NULL) {
        if (_vkGetInstanceProcAddr)
            _vkDestroySurfaceKHR = (PFN_vkVoidFunction (*)(VkInstance, VkSurfaceKHR, const VkAllocationCallbacks *))
                (*_vkGetInstanceProcAddr)(instance, "vkDestroySurfaceKHR");
    }

    struct SurfaceEntry entry;
    if (!surface_pop_mapping(surface, &entry)) {
        /* Not one of ours (e.g. an android surface created directly);
         * forward instead of leaking. */
        if (_vkDestroySurfaceKHR)
            _vkDestroySurfaceKHR(instance, surface, pAllocator);
        return;
    }

    if (entry.kind == SK_WAYLAND) {
        WaylandNativeWindow *window = entry.wdpy->window;
        window->destroyWlEGLWindow();
        window->common.decRef(&window->common);
        if (_vkDestroySurfaceKHR)
            _vkDestroySurfaceKHR(instance, surface, pAllocator);
        freeWaylandDisplay(entry.wdpy);
    }
#ifdef WANT_X11
    else {
        tawc_vk_x11_destroy(entry.x11);
        if (_vkDestroySurfaceKHR)
            _vkDestroySurfaceKHR(instance, surface, pAllocator);
    }
#endif
}

extern "C" void waylandws_vkSetInstanceProcAddrFunc(PFN_vkVoidFunction addr)
{
    if (_vkGetInstanceProcAddr == NULL)
        _vkGetInstanceProcAddr = (PFN_vkVoidFunction (*)(VkInstance, const char*))addr;
}

static void waylandws_patchSurfaceCapabilities(VkSurfaceKHR surface, VkSurfaceCapabilitiesKHR* pSurfaceCapabilities)
{
    struct SurfaceEntry *entry = surface_get_mapping(surface);
#ifdef WANT_X11
    if (entry && (entry->kind == SK_XCB || entry->kind == SK_XLIB)) {
        /* X11 owns the window size: report the real geometry so the
         * client builds a matching swapchain. */
        uint32_t w = 1, h = 1;
        tawc_vk_x11_query_size(entry->x11, &w, &h);
        pSurfaceCapabilities->currentExtent.width = w;
        pSurfaceCapabilities->currentExtent.height = h;
        if (pSurfaceCapabilities->minImageExtent.width > w)
            pSurfaceCapabilities->minImageExtent.width = w;
        if (pSurfaceCapabilities->minImageExtent.height > h)
            pSurfaceCapabilities->minImageExtent.height = h;
        if (pSurfaceCapabilities->maxImageExtent.width < w)
            pSurfaceCapabilities->maxImageExtent.width = w;
        if (pSurfaceCapabilities->maxImageExtent.height < h)
            pSurfaceCapabilities->maxImageExtent.height = h;
        return;
    }
#else
    (void)entry;
#endif

    // Vulkan spec for Wayland: currentExtent should be undefined (0xFFFFFFFF),
    // letting the app choose its own size via vkCreateSwapchainKHR.
    // prepareSwapchain will resize the WaylandNativeWindow to match.
    pSurfaceCapabilities->currentExtent.width = 0xFFFFFFFF;
    pSurfaceCapabilities->currentExtent.height = 0xFFFFFFFF;

    if (pSurfaceCapabilities->maxImageExtent.width < 16384)
        pSurfaceCapabilities->maxImageExtent.width = 16384;
    if (pSurfaceCapabilities->maxImageExtent.height < 16384)
        pSurfaceCapabilities->maxImageExtent.height = 16384;
}

static void waylandws_prepareSwapchain(const VkSwapchainCreateInfoKHR* pCreateInfo)
{
    struct SurfaceEntry *entry = surface_get_mapping(pCreateInfo->surface);
    if (!entry)
        return;

    unsigned int width = pCreateInfo->imageExtent.width;
    unsigned int height = pCreateInfo->imageExtent.height;

    if (entry->kind == SK_WAYLAND) {
        if (entry->wdpy && width > 0 && height > 0)
            entry->wdpy->window->resize(width, height);
        return;
    }
#ifdef WANT_X11
    if (entry->x11 && width > 0 && height > 0)
        tawc_vk_x11_set_buffers_dimensions(entry->x11, width, height);
#endif
}

struct ws_module ws_module_info = {
    waylandws_init_module,

    waylandws_vkEnumerateInstanceExtensionProperties,
    waylandws_vkCreateInstance,
    waylandws_vkCreateWaylandSurfaceKHR,
    waylandws_vkGetPhysicalDeviceWaylandPresentationSupportKHR,
    waylandws_vkDestroySurfaceKHR,
    waylandws_patchSurfaceCapabilities,
    waylandws_prepareSwapchain,
    waylandws_vkSetInstanceProcAddrFunc,
#ifdef WANT_X11
    waylandws_vkCreateXcbSurfaceKHR,
    waylandws_vkGetPhysicalDeviceXcbPresentationSupportKHR,
    waylandws_vkCreateXlibSurfaceKHR,
    waylandws_vkGetPhysicalDeviceXlibPresentationSupportKHR,
#endif
};
