// SPDX-License-Identifier: GPL-3.0-or-later

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>

// AOSP libs/nativewindow's system API and NDK media/NdkImageReader.h.
// This library is loaded only into the Android gpu-host process.
typedef struct AImageReader AImageReader;
typedef struct ANativeWindow ANativeWindow;
typedef int (*Perform)(ANativeWindow*, int, va_list);
typedef int (*Interceptor)(ANativeWindow*, Perform, void*, int, va_list);
extern void* dlsym(void* handle, const char* name);

static int image_reader_timing(ANativeWindow* window, Perform perform, void* data,
                               int operation, va_list args) {
    (void)data;
    enum { get_refresh_cycle_duration = 23 };
    if (operation != get_refresh_cycle_duration) return perform(window, operation, args);

    va_list copy;
    va_copy(copy, args);
    int64_t* duration = va_arg(copy, int64_t*);
    va_end(copy);
    const int result = perform(window, operation, args);

    // Surface's display timing IPC fails without Android's compositor.
    // This offscreen window has no physical refresh cycle. Give Vulkan
    // a nominal period for that query while Wayland paces visible frames.
    if (result == -EBADMSG && duration) {
        *duration = 16666667;
        return 0;
    }
    return result;
}

__attribute__((visibility("default")))
int AImageReader_getWindow(AImageReader* reader, ANativeWindow** window) {
    int (*get_window)(AImageReader*, ANativeWindow**) =
        dlsym((void*)-1, "AImageReader_getWindow");  // RTLD_NEXT on Android arm64.
    if (!get_window) return -ENOSYS;
    const int result = get_window(reader, window);
    if (result == 0 && window && *window) {
        int (*intercept)(ANativeWindow*, Interceptor, void*) =
            dlsym(0, "ANativeWindow_setPerformInterceptor");  // RTLD_DEFAULT.
        if (intercept) intercept(*window, image_reader_timing, 0);
    }
    return result;
}
