pkglib_LTLIBRARIES = vulkanplatform_wayland.la

vulkanplatform_wayland_la_SOURCES = vulkanplatform_wayland.cpp wayland_window.cpp $(top_srcdir)/platforms/wayland/wayland_window_common.cpp
vulkanplatform_wayland_la_CXXFLAGS = \
	-I$(top_srcdir)/common \
	-I$(top_srcdir)/platforms/common \
	-I$(top_srcdir)/platforms/wayland \
	-I$(top_srcdir)/include \
	-I$(top_srcdir)/vulkan \
	-I$(top_srcdir)/vulkan/platforms/common \
	-I$(top_builddir)/vulkan/platforms/common \
	$(ANDROID_HEADERS_CFLAGS) \
	$(WAYLAND_CLIENT_CFLAGS) \
	$(WAYLAND_EGL_CFLAGS)

if WANT_DEBUG
vulkanplatform_wayland_la_CXXFLAGS += -I$(top_srcdir)/common
endif

if WANT_TRACE
vulkanplatform_wayland_la_CXXFLAGS += -DDEBUG
endif

if WANT_DEBUG
vulkanplatform_wayland_la_CXXFLAGS += -ggdb -O0
endif

if !WANT_WL_SERVERSIDE_BUFFERS
vulkanplatform_wayland_la_CXXFLAGS += -DHYBRIS_NO_SERVER_SIDE_BUFFERS
endif

# This plugin is tawc's unified Vulkan platform: it also implements the
# XCB/Xlib surfaces (the vendor driver only knows android_surface, so
# both are bridged through the shared X11 ANativeWindow). X11 libs are
# linked unconditionally into this always-loaded plugin; the distro
# base package sets provide them at runtime.
if WANT_X11
vulkanplatform_wayland_la_SOURCES += \
	$(top_srcdir)/platforms/x11/x11_window.cpp \
	$(top_srcdir)/platforms/x11/tawc_dri_probe.cpp \
	$(top_srcdir)/vulkan/platforms/x11/vulkanplatform_x11.cpp
vulkanplatform_wayland_la_CXXFLAGS += \
	-I$(top_srcdir)/platforms/x11 \
	-I$(top_srcdir)/vulkan/platforms/x11 \
	$(XCB_CFLAGS) \
	$(X11_CFLAGS) \
	$(X11_XCB_CFLAGS)
endif

vulkanplatform_wayland_la_LDFLAGS = \
	-avoid-version -module -shared -export-dynamic \
	$(top_builddir)/platforms/common/libhybris-platformcommon.la \
	$(top_builddir)/vulkan/platforms/common/libhybris-vulkanplatformcommon.la \
	$(top_builddir)/gralloc/libgralloc.la \
	$(WAYLAND_CLIENT_LIBS) \
	$(WAYLAND_EGL_LIBS)

if WANT_X11
vulkanplatform_wayland_la_LDFLAGS += \
	$(XCB_LIBS) \
	$(X11_LIBS) \
	$(X11_XCB_LIBS)
endif

if HAS_ANDROID_4_2_0
vulkanplatform_wayland_la_LDFLAGS += $(top_builddir)/libsync/libsync.la
endif

if HAS_ANDROID_5_0_0
vulkanplatform_wayland_la_LDFLAGS += $(top_builddir)/libsync/libsync.la
endif

