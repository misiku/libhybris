/*
 * Copyright (c) 2013-2022 Jolla Ltd.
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

#ifndef ANDROID_BUILD
#include <android-config.h>
#include "logging.h"
#else
#define TRACE(message, ...)
#endif

#include "nativewindowbase.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <system/window.h>
#include <system/graphics.h>
#include <hardware/gralloc.h>
#include "support.h"
#include <stdarg.h>

int tawc_win_trace_enabled()
{
	static int enabled = -1;
	if (enabled < 0)
		enabled = getenv("TAWC_VK_TRACE") != NULL;
	return enabled;
}

void tawc_win_trace(const char *fmt, ...)
{
	va_list ap;
	if (!tawc_win_trace_enabled())
		return;
	fprintf(stderr, "TAWC_WIN_TRACE[%lu]: ", (unsigned long)pthread_self());
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	fflush(stderr);
}

#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=2 || ANDROID_VERSION_MAJOR>=5
extern "C" {
#include <sync/sync.h>
}
#endif

#ifdef ANDROID_BUILD
#define HYBRIS_TRACE_BEGIN(...)
#define HYBRIS_TRACE_END(...)
#endif

BaseNativeWindowBuffer::BaseNativeWindowBuffer()
{
	TRACE("%p", this);

	// done in ANativeWindowBuffer::ANativeWindowBuffer
	// common.magic = ANDROID_NATIVE_WINDOW_MAGIC;
	// common.version = sizeof(ANativeWindow);
	// memset(common.reserved, 0, sizeof(window->native.common.reserved));

	ANativeWindowBuffer::common.decRef = _decRef;
	ANativeWindowBuffer::common.incRef = _incRef;
	ANativeWindowBuffer::width = 0;
	ANativeWindowBuffer::height = 0;
	ANativeWindowBuffer::stride = 0;
	ANativeWindowBuffer::format = 0;
	ANativeWindowBuffer::usage = 0;
	ANativeWindowBuffer::handle = 0;
#if ANDROID_VERSION_MAJOR>=8
	ANativeWindowBuffer::layerCount = 1;
#endif

	refcount = 0;
}


BaseNativeWindowBuffer::~BaseNativeWindowBuffer()
{
	TRACE("%p", this);

	ANativeWindowBuffer::common.decRef = NULL;
	ANativeWindowBuffer::common.incRef = NULL;
	refcount = 0;
}


void BaseNativeWindowBuffer::_decRef(struct android_native_base_t* base)
{
	ANativeWindowBuffer* self = container_of(base, ANativeWindowBuffer, common);
	BaseNativeWindowBuffer* bnwb = static_cast<BaseNativeWindowBuffer*>(self) ;

	TRACE("%p refcount = %i",bnwb, bnwb->refcount - 1);

	if (__sync_fetch_and_sub(&bnwb->refcount,1) == 1)
	{
		delete bnwb;
	}
}



void BaseNativeWindowBuffer::_incRef(struct android_native_base_t* base)
{
	ANativeWindowBuffer* self = container_of(base, ANativeWindowBuffer, common);
	BaseNativeWindowBuffer* bnwb= static_cast<BaseNativeWindowBuffer*>(self) ;

	TRACE("%p refcount = %i", bnwb, bnwb->refcount + 1);
	__sync_fetch_and_add(&bnwb->refcount,1);
}

ANativeWindowBuffer* BaseNativeWindowBuffer::getNativeBuffer() const
{
	return static_cast<ANativeWindowBuffer*>(const_cast<BaseNativeWindowBuffer*>(this));
}

/* TAWC: safe stubs for ColorOS/OxygenOS' vendor ANativeWindow extension
 * slots (see the struct comment in android-headers system/window.h).
 * The vendor libvulkan calls these at +192..224 during swapchain setup.
 * The first call (+200) gates the rest; returning non-zero skips its
 * undocumented frame-rate/game tuning. Logged for diagnosis; these run
 * once per swapchain creation, not per frame. */
static int _tawc_vendor_ext0(struct ANativeWindow*, int arg)
{
	fprintf(stderr, "HYBRIS: vendor ANativeWindow ext0(%d)\n", arg);
	return 0;
}

static int _tawc_vendor_ext1(struct ANativeWindow*)
{
	fprintf(stderr, "HYBRIS: vendor ANativeWindow ext1 -> skip vendor tuning\n");
	return 1;
}

static int _tawc_vendor_ext2(struct ANativeWindow*, int arg)
{
	fprintf(stderr, "HYBRIS: vendor ANativeWindow ext2(%d)\n", arg);
	return 0;
}

static int _tawc_vendor_ext3(struct ANativeWindow*)
{
	fprintf(stderr, "HYBRIS: vendor ANativeWindow ext3\n");
	return 0;
}

static int _tawc_vendor_ext4(struct ANativeWindow*)
{
	fprintf(stderr, "HYBRIS: vendor ANativeWindow ext4\n");
	return 0;
}

BaseNativeWindow::BaseNativeWindow()
{
	TRACE("this=%p or A %p", this, (ANativeWindow*)this);

	ANativeWindow::tawc_vendor_ext0 = &_tawc_vendor_ext0;
	ANativeWindow::tawc_vendor_ext1 = &_tawc_vendor_ext1;
	ANativeWindow::tawc_vendor_ext2 = &_tawc_vendor_ext2;
	ANativeWindow::tawc_vendor_ext3 = &_tawc_vendor_ext3;
	ANativeWindow::tawc_vendor_ext4 = &_tawc_vendor_ext4;
	// done in ANativeWindow
	// common.magic = ANDROID_NATIVE_WINDOW_MAGIC;
	// common.version = sizeof(ANativeWindow);
	// memset(common.reserved, 0, sizeof(window->native.common.reserved));
	ANativeWindow::common.decRef = _decRef;
	ANativeWindow::common.incRef = _incRef;

	const_cast<uint32_t&>(ANativeWindow::flags) = 0;
	const_cast<float&>(ANativeWindow::xdpi) = 0;
	const_cast<float&>(ANativeWindow::ydpi) = 0;
	const_cast<int&>(ANativeWindow::minSwapInterval) = 0;
	const_cast<int&>(ANativeWindow::maxSwapInterval) = 0;

	ANativeWindow::setSwapInterval = _setSwapInterval;

#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=2 || ANDROID_VERSION_MAJOR>=5
	ANativeWindow::lockBuffer_DEPRECATED = &_lockBuffer_DEPRECATED;
	ANativeWindow::dequeueBuffer_DEPRECATED = &_dequeueBuffer_DEPRECATED;
	ANativeWindow::queueBuffer_DEPRECATED = &_queueBuffer_DEPRECATED;
	ANativeWindow::cancelBuffer_DEPRECATED = &_cancelBuffer_DEPRECATED;
	ANativeWindow::queueBuffer = &_queueBuffer;
	ANativeWindow::dequeueBuffer = &_dequeueBuffer;
	ANativeWindow::cancelBuffer = &_cancelBuffer;
#else
	ANativeWindow::lockBuffer = &_lockBuffer_DEPRECATED;
	ANativeWindow::dequeueBuffer = &_dequeueBuffer_DEPRECATED;
	ANativeWindow::queueBuffer = &_queueBuffer_DEPRECATED;
	ANativeWindow::cancelBuffer = &_cancelBuffer_DEPRECATED;
#endif
	ANativeWindow::query = &_query;
	ANativeWindow::perform = &_perform;

	refcount = 0;
}

BaseNativeWindow::~BaseNativeWindow()
{
	TRACE("");
	ANativeWindow::common.decRef = NULL;
	ANativeWindow::common.incRef = NULL;
	refcount = 0;
}

void BaseNativeWindow::_decRef(struct android_native_base_t* base)
{
	ANativeWindow* self = container_of(base, ANativeWindow, common);
	BaseNativeWindow* bnw = static_cast<BaseNativeWindow*>(self);

	TRACE("%p refcount = %i", bnw, bnw->refcount - 1);

	if (__sync_fetch_and_sub(&bnw->refcount,1) == 1)
	{
		delete bnw;
	}
}

void BaseNativeWindow::_incRef(struct android_native_base_t* base)
{
	ANativeWindow* self = container_of(base, ANativeWindow, common);
	BaseNativeWindow* bnw = static_cast<BaseNativeWindow*>(self);

	TRACE("%p refcount = %i", bnw, bnw->refcount + 1);


	__sync_fetch_and_add(&bnw->refcount,1);
}

int BaseNativeWindow::_setSwapInterval(struct ANativeWindow* window, int interval)
{
	return static_cast<BaseNativeWindow*>(window)->setSwapInterval(interval);
}

int BaseNativeWindow::_dequeueBuffer_DEPRECATED(ANativeWindow* window, ANativeWindowBuffer** buffer)
{
	BaseNativeWindowBuffer* temp = static_cast<BaseNativeWindowBuffer*>(*buffer);
	int fenceFd = -1;
	int ret = static_cast<BaseNativeWindow*>(window)->dequeueBuffer(&temp, &fenceFd);

	*buffer = static_cast<ANativeWindowBuffer*>(temp);

#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=2 || ANDROID_VERSION_MAJOR>=5
	if (fenceFd >= 0)
	{
		sync_wait(fenceFd, -1);
		close(fenceFd);
	}
#endif

	return ret;
}

int BaseNativeWindow::_dequeueBuffer(struct ANativeWindow *window, ANativeWindowBuffer **buffer, int *fenceFd)
{
	BaseNativeWindowBuffer *nativeBuffer = static_cast<BaseNativeWindowBuffer*>(*buffer);
	int ret = static_cast<BaseNativeWindow*>(window)->dequeueBuffer(&nativeBuffer, fenceFd);
	*buffer = static_cast<ANativeWindowBuffer*>(nativeBuffer);
	return ret;
}

int BaseNativeWindow::_queueBuffer_DEPRECATED(struct ANativeWindow* window, ANativeWindowBuffer* buffer)
{
	BaseNativeWindow *nativeWindow = static_cast<BaseNativeWindow*>(window);
	BaseNativeWindowBuffer *nativeBuffer = static_cast<BaseNativeWindowBuffer*>(buffer);

	return nativeWindow->queueBuffer(nativeBuffer, -1);
}

int BaseNativeWindow::_queueBuffer(struct ANativeWindow *window, ANativeWindowBuffer *buffer, int fenceFd)
{
	BaseNativeWindow *nativeWindow = static_cast<BaseNativeWindow*>(window);
	BaseNativeWindowBuffer *nativeBuffer = static_cast<BaseNativeWindowBuffer*>(buffer);

	return nativeWindow->queueBuffer(nativeBuffer, fenceFd);
}

int BaseNativeWindow::_cancelBuffer_DEPRECATED(struct ANativeWindow* window, ANativeWindowBuffer* buffer)
{
	BaseNativeWindow *nativeWindow = static_cast<BaseNativeWindow*>(window);
	BaseNativeWindowBuffer *nativeBuffer = static_cast<BaseNativeWindowBuffer*>(buffer);

	return nativeWindow->cancelBuffer(nativeBuffer, -1);
}

int BaseNativeWindow::_cancelBuffer(struct ANativeWindow *window, ANativeWindowBuffer *buffer, int fenceFd)
{
	BaseNativeWindow *nativeWindow = static_cast<BaseNativeWindow*>(window);
	BaseNativeWindowBuffer *nativeBuffer = static_cast<BaseNativeWindowBuffer*>(buffer);

	return nativeWindow->cancelBuffer(nativeBuffer, fenceFd);
}

int BaseNativeWindow::_lockBuffer_DEPRECATED(struct ANativeWindow* window, ANativeWindowBuffer* buffer)
{
	return static_cast<BaseNativeWindow*>(window)->lockBuffer(static_cast<BaseNativeWindowBuffer*>(buffer));
}

const char *BaseNativeWindow::_native_window_operation(int what)
{
	switch (what) {
		case NATIVE_WINDOW_SET_USAGE: return "NATIVE_WINDOW_SET_USAGE";
		case NATIVE_WINDOW_CONNECT: return "NATIVE_WINDOW_CONNECT";
		case NATIVE_WINDOW_DISCONNECT: return "NATIVE_WINDOW_DISCONNECT";
		case NATIVE_WINDOW_SET_CROP: return "NATIVE_WINDOW_SET_CROP";
		case NATIVE_WINDOW_SET_BUFFER_COUNT: return "NATIVE_WINDOW_SET_BUFFER_COUNT";
		case NATIVE_WINDOW_SET_BUFFERS_GEOMETRY: return "NATIVE_WINDOW_SET_BUFFERS_GEOMETRY";
		case NATIVE_WINDOW_SET_BUFFERS_TRANSFORM: return "NATIVE_WINDOW_SET_BUFFERS_TRANSFORM";
		case NATIVE_WINDOW_SET_BUFFERS_TIMESTAMP: return "NATIVE_WINDOW_SET_BUFFERS_TIMESTAMP";
		case NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS: return "NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS";
		case NATIVE_WINDOW_SET_BUFFERS_FORMAT: return "NATIVE_WINDOW_SET_BUFFERS_FORMAT";
		case NATIVE_WINDOW_SET_SCALING_MODE: return "NATIVE_WINDOW_SET_SCALING_MODE";
		case NATIVE_WINDOW_LOCK: return "NATIVE_WINDOW_LOCK";
		case NATIVE_WINDOW_UNLOCK_AND_POST: return "NATIVE_WINDOW_UNLOCK_AND_POST";
		case NATIVE_WINDOW_API_CONNECT: return "NATIVE_WINDOW_API_CONNECT";
		case NATIVE_WINDOW_API_DISCONNECT: return "NATIVE_WINDOW_API_DISCONNECT";
#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=1
		case NATIVE_WINDOW_SET_BUFFERS_USER_DIMENSIONS: return "NATIVE_WINDOW_SET_BUFFERS_USER_DIMENSIONS";
		case NATIVE_WINDOW_SET_POST_TRANSFORM_CROP: return "NATIVE_WINDOW_SET_POST_TRANSFORM_CROP";
#endif
#if ANDROID_VERSION_MAJOR>=9
		case NATIVE_WINDOW_SET_USAGE64: return "NATIVE_WINDOW_SET_USAGE64";
		case NATIVE_WINDOW_GET_CONSUMER_USAGE64: return "NATIVE_WINDOW_GET_CONSUMER_USAGE64";
#endif
		default: return "NATIVE_UNKNOWN_OPERATION";
	}
}
const char *BaseNativeWindow::_native_query_operation(int what)
{
	switch (what) {
		case NATIVE_WINDOW_WIDTH: return "NATIVE_WINDOW_WIDTH";
		case NATIVE_WINDOW_HEIGHT: return "NATIVE_WINDOW_HEIGHT";
		case NATIVE_WINDOW_FORMAT: return "NATIVE_WINDOW_FORMAT";
		case NATIVE_WINDOW_MIN_UNDEQUEUED_BUFFERS: return "NATIVE_WINDOW_MIN_UNDEQUEUED_BUFFERS";
		case NATIVE_WINDOW_QUEUES_TO_WINDOW_COMPOSER: return "NATIVE_WINDOW_QUEUES_TO_WINDOW_COMPOSER";
		case NATIVE_WINDOW_CONCRETE_TYPE: return "NATIVE_WINDOW_CONCRETE_TYPE";
		case NATIVE_WINDOW_DEFAULT_WIDTH: return "NATIVE_WINDOW_DEFAULT_WIDTH";
		case NATIVE_WINDOW_DEFAULT_HEIGHT: return "NATIVE_WINDOW_DEFAULT_HEIGHT";
		case NATIVE_WINDOW_TRANSFORM_HINT: return "NATIVE_WINDOW_TRANSFORM_HINT";
#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=1 || ANDROID_VERSION_MAJOR>=5
		case NATIVE_WINDOW_CONSUMER_RUNNING_BEHIND: return "NATIVE_WINDOW_CONSUMER_RUNNING_BEHIND";
#endif
#if ANDROID_VERSION_MAJOR>=6
		case NATIVE_WINDOW_DEFAULT_DATASPACE: return "NATIVE_WINDOW_DEFAULT_DATASPACE";
		case NATIVE_WINDOW_CONSUMER_USAGE_BITS: return "NATIVE_WINDOW_CONSUMER_USAGE_BITS";
#endif
#if ANDROID_VERSION_MAJOR>=8
                case NATIVE_WINDOW_IS_VALID: return "NATIVE_WINDOW_IS_VALID";
                case NATIVE_WINDOW_BUFFER_AGE: return "NATIVE_WINDOW_BUFFER_AGE";
#endif
#if ANDROID_VERSION_MAJOR>=9
                case NATIVE_WINDOW_MAX_BUFFER_COUNT: return "NATIVE_WINDOW_MAX_BUFFER_COUNT";
#endif
		default: return "NATIVE_UNKNOWN_QUERY";
	}
}

int BaseNativeWindow::_query(const struct ANativeWindow* window, int what, int* value)
{
	TRACE("window:%p %i %s %p", window, what, _native_query_operation(what), value);
	const BaseNativeWindow* self=static_cast<const BaseNativeWindow*>(window);
	if (tawc_win_trace_enabled())
		tawc_win_trace("query %s(%d) win=%p w=%u h=%u fmt=%d usage=0x%llx",
			_native_query_operation(what), what, window,
			self->width(), self->height(), self->format(),
			(unsigned long long)self->getUsage());
	switch (what) {
		case NATIVE_WINDOW_WIDTH:
			*value = self->width();
			return NO_ERROR;
		case NATIVE_WINDOW_HEIGHT:
			*value = self->height();
			return NO_ERROR;
		case NATIVE_WINDOW_FORMAT:
			*value = self->format();
			return NO_ERROR;
		case NATIVE_WINDOW_CONCRETE_TYPE:
			*value = self->type();
			return NO_ERROR;
		case NATIVE_WINDOW_QUEUES_TO_WINDOW_COMPOSER:
			*value = self->queueLength();
			return NO_ERROR;
		case NATIVE_WINDOW_DEFAULT_WIDTH:
			*value = self->defaultWidth();
			return NO_ERROR;
		case NATIVE_WINDOW_DEFAULT_HEIGHT:
			*value = self->defaultHeight();
			return NO_ERROR;
		case NATIVE_WINDOW_TRANSFORM_HINT:
			*value = self->transformHint();
			return NO_ERROR;
		case NATIVE_WINDOW_MIN_UNDEQUEUED_BUFFERS:
			*value = 1;
			return NO_ERROR;
#if ANDROID_VERSION_MAJOR>=6
		case NATIVE_WINDOW_DEFAULT_DATASPACE:
			*value = HAL_DATASPACE_UNKNOWN;
			return NO_ERROR;
		case NATIVE_WINDOW_CONSUMER_USAGE_BITS:
			*value = self->getUsage();
			return NO_ERROR;
#endif
#if ANDROID_VERSION_MAJOR>=8
		case NATIVE_WINDOW_IS_VALID:
			// sure :)
			*value = 1;
			return NO_ERROR;
		case NATIVE_WINDOW_BUFFER_AGE:
			// 0 means "content is undefined"; clients must redraw the
			// whole surface. Returning the hardcoded 2 we had before
			// caused Firefox/WebRender partial-present to layer damage
			// on top of stale pool-slot content, producing a visible
			// A-B-A flicker when the client cycled slots faster than
			// the contents actually changed.
			*value = 0;
			return NO_ERROR;
#endif
#if ANDROID_VERSION_MAJOR>=9
		case NATIVE_WINDOW_MAX_BUFFER_COUNT:
			// The default maximum count of BufferQueue items.
			// See android::BufferQueueDefs::NUM_BUFFER_SLOTS.
			*value = 64;
			return NO_ERROR;
#endif
	}
	TRACE("NativeWindow error: unknown window attribute! %i", what);
	*value = 0;
	return BAD_VALUE;
}

int BaseNativeWindow::_perform(struct ANativeWindow* window, int operation, ... )
{
	BaseNativeWindow* self = static_cast<BaseNativeWindow*>(window);
	va_list args;
	va_start(args, operation);

	// FIXME
	TRACE("operation = %s (%i)", _native_window_operation(operation), operation);
	if (tawc_win_trace_enabled())
		tawc_win_trace("perform %s(%d) win=%p",
			_native_window_operation(operation), operation, window);
	switch(operation) {
	case NATIVE_WINDOW_SET_USAGE                 : //  0,
	{
		uint64_t usage = va_arg(args, uint32_t);
		va_end(args);
		int rc = self->setUsage(usage);
		tawc_win_trace("  SET_USAGE usage=0x%llx -> %d",
			(unsigned long long)usage, rc);
		return rc;
	}
	case NATIVE_WINDOW_CONNECT                   : //  1,   /* deprecated */
		TRACE("connect");
		break;
	case NATIVE_WINDOW_DISCONNECT                : //  2,   /* deprecated */
		TRACE("disconnect");
		break;
	case NATIVE_WINDOW_SET_CROP                  : //  3,   /* private */
		TRACE("set crop");
		break;
	case NATIVE_WINDOW_SET_BUFFER_COUNT          : //  4,
	{
		int cnt = va_arg(args, int);
		TRACE("set buffer count %i", cnt);
		va_end(args);
		int rc = self->setBufferCount(cnt);
		tawc_win_trace("  SET_BUFFER_COUNT cnt=%d -> %d", cnt, rc);
		return rc;
		break;
	}
	case NATIVE_WINDOW_SET_BUFFERS_GEOMETRY      : //  5,   /* deprecated */
		TRACE("set buffers geometry");
		break;
	case NATIVE_WINDOW_SET_BUFFERS_TRANSFORM     : //  6,
		TRACE("set buffers transform");
		break;
	case NATIVE_WINDOW_SET_BUFFERS_TIMESTAMP     : //  7,
		TRACE("set buffers timestamp");
		break;
	case NATIVE_WINDOW_SET_BUFFERS_DIMENSIONS    : //  8,
	{
		int width  = va_arg(args, int);
		int height = va_arg(args, int);
		va_end(args);
		int rc = self->setBuffersDimensions(width, height);
		tawc_win_trace("  SET_BUFFERS_DIMENSIONS %dx%d -> %d", width, height, rc);
		return rc;
	}
	case NATIVE_WINDOW_SET_BUFFERS_FORMAT        : //  9,
	{
		int format = va_arg(args, int);
		va_end(args);
		int rc = self->setBuffersFormat(format);
		tawc_win_trace("  SET_BUFFERS_FORMAT fmt=%d -> %d", format, rc);
		return rc;
	}
	case NATIVE_WINDOW_SET_SCALING_MODE          : // 10,   /* private */
		TRACE("set scaling mode");
		break;
	case NATIVE_WINDOW_LOCK                      : // 11,   /* private */
		TRACE("window lock");
		break;
	case NATIVE_WINDOW_UNLOCK_AND_POST           : // 12,   /* private */
		TRACE("unlock and post");
		break;
	case NATIVE_WINDOW_API_CONNECT               : // 13,   /* private */
		TRACE("api connect");
		break;
	case NATIVE_WINDOW_API_DISCONNECT            : // 14,   /* private */
		TRACE("api disconnect");
		break;
#if ANDROID_VERSION_MAJOR>=4 && ANDROID_VERSION_MINOR>=1 || ANDROID_VERSION_MAJOR>=5
	case NATIVE_WINDOW_SET_BUFFERS_USER_DIMENSIONS : // 15, /* private */
		TRACE("set buffers user dimensions");
		break;
	case NATIVE_WINDOW_SET_POST_TRANSFORM_CROP   : // 16,
		TRACE("set post transform crop");
		break;
#endif
#if ANDROID_VERSION_MAJOR>=9
	case NATIVE_WINDOW_SET_USAGE64               : // 30,
	{
		TRACE("set usage 64");
		uint64_t usage = va_arg(args, uint64_t);
		va_end(args);
		int rc = self->setUsage(usage);
		tawc_win_trace("  SET_USAGE64 usage=0x%llx -> %d",
			(unsigned long long)usage, rc);
		return rc;
		break;
	}
	case NATIVE_WINDOW_GET_CONSUMER_USAGE64      : // 31,
	{
		TRACE("get consumer usage 64");
		uint64_t* usage = va_arg(args, uint64_t*);
		*usage = self->getUsage();
		break;
	}
#endif

	}
	va_end(args);
	return NO_ERROR;
}
