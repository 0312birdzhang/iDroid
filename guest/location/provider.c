// SPDX-License-Identifier: GPL-3.0-or-later

// The accessory notifications and selectors come from the ExternalAccessory
// interfaces used by locationd in 24B156. The data is standard NMEA 0183.
#include <stdbool.h>
#include <stddef.h>
#include <stdatomic.h>

typedef void *Object;
typedef void *Selector;
typedef void (*Implementation)(void);
extern Object objc_getClass(const char *name);
extern Object objc_allocateClassPair(Object parent, const char *name, size_t extra);
extern void objc_registerClassPair(Object cls);
extern void objc_disposeClassPair(Object cls);
extern bool class_addMethod(Object cls, Selector sel, Implementation method, const char *encoding);
extern Selector sel_registerName(const char *name);
extern void objc_msgSend(void);
extern Object objc_autoreleasePoolPush(void);
extern void objc_autoreleasePoolPop(Object pool);
extern int objc_sync_enter(Object object);
extern int objc_sync_exit(Object object);
extern Object EAAccessoryKey, EAAccessoryNMEASentenceFromAccessoryKey;
extern Object EAAccessoryDidConnectNotification, EAAccessoryDidDisconnectNotification;
extern Object EAAccessoryDidReceiveNMEASentenceNotification;
extern Object _dispatch_main_q;
extern Object dispatch_get_global_queue(long identifier, unsigned long flags);
extern void dispatch_async_f(Object queue, void *context, void (*callback)(void *));
extern void dispatch_sync_f(Object queue, void *context, void (*callback)(void *));

// Darwin's open, read and poll ABI, used without needing the SDK on Linux.
enum { kCloseOnExec = 0x01000000, kPollIn = 1, kInterrupted = 4 };
struct PollFd { int fd; short events, revents; };
extern int open(const char *path, int flags, ...);
extern long read(int fd, void *buffer, size_t size);
extern int close(int fd);
extern int poll(struct PollFd *fds, unsigned int count, int milliseconds);
extern unsigned int sleep(unsigned int seconds);
extern int *__error(void);
extern int memcmp(const void *first, const void *second, size_t length);

static Object accessory, center, manager, sentences;
static atomic_bool connected;

static Object message(Object object, const char *name) {
    return ((Object (*)(Object, Selector))objc_msgSend)(object, sel_registerName(name));
}

static void set_object(Object object, const char *name, Object value) {
    ((void (*)(Object, Selector, Object))objc_msgSend)(object, sel_registerName(name), value);
}

static Object string(const char *value) {
    return ((Object (*)(Object, Selector, const char *))objc_msgSend)(
        objc_getClass("NSString"), sel_registerName("stringWithUTF8String:"), value);
}

static unsigned long queued(void) {
    return ((unsigned long (*)(Object, Selector))objc_msgSend)(sentences, sel_registerName("count"));
}

static bool yes(Object self, Selector method) {
    (void)self; (void)method;
    return true;
}

static bool no(Object self, Selector method) {
    (void)self; (void)method;
    return false;
}

static bool is_connected(Object self, Selector method) {
    (void)self; (void)method;
    return atomic_load(&connected);
}

static unsigned int connection_id(Object self, Selector method) {
    (void)self; (void)method;
    return 0x49444750;
}

static Object name(Object self, Selector method) {
    (void)self; (void)method;
    return string("iDroid Sailfish GNSS");
}

static Object no_address(Object self, Selector method) {
    (void)self; (void)method;
    return NULL;
}

static void set_delegate(Object self, Selector method, Object delegate) {
    (void)self; (void)method; (void)delegate;
}

static bool no_filter(Object self, Selector method, Object filter) {
    (void)self; (void)method; (void)filter;
    return false;
}

static bool no_ephemeris(Object self, Selector method, Object *url) {
    (void)self; (void)method;
    if (url) *url = NULL;
    return false;
}

// The Sailfish positioning service manages assistance for its own receiver.
static bool no_reference_time(Object self, Selector method, unsigned long long week, double tow) {
    (void)self; (void)method; (void)week; (void)tow;
    return false;
}

static bool no_reference_position(Object self, Selector method, unsigned long long week, double tow,
                                  double latitude, double longitude, unsigned short accuracy) {
    (void)self; (void)method; (void)week; (void)tow;
    (void)latitude; (void)longitude; (void)accuracy;
    return false;
}

static bool ignore_status(Object self, Selector method, bool valid, bool voidFix, bool unknown) {
    (void)self; (void)method; (void)valid; (void)voidFix; (void)unknown;
    return false;
}

static bool has_sentences(Object self, Selector method) {
    (void)method;
    objc_sync_enter(self);
    bool have = queued() != 0;
    objc_sync_exit(self);
    return have;
}

static bool get_sentence(Object self, Selector method, Object *result) {
    (void)method;
    if (!result) return false;
    objc_sync_enter(self);
    Object data = message(message(sentences, "firstObject"), "retain");
    if (data) {
        ((void (*)(Object, Selector, unsigned long))objc_msgSend)(
            sentences, sel_registerName("removeObjectAtIndex:"), 0);
    }
    objc_sync_exit(self);
    *result = message(data, "autorelease");
    return data != NULL;
}

static bool prepare_accessory(void) {
    if (accessory) return sentences && center && manager;
    Object cls = objc_allocateClassPair(objc_getClass("NSObject"), "IDroidGNSSAccessory", 0);
    if (!cls) return false;
    const struct { const char *name, *type; Implementation function; } methods[] = {
        {"isConnected", "B@:", (Implementation)is_connected},
        {"supportsLocation", "B@:", (Implementation)yes},
        {"supportsCarPlay", "B@:", (Implementation)no},
        {"connectionID", "I@:", (Implementation)connection_id},
        {"manufacturer", "@@:", (Implementation)name},
        {"name", "@@:", (Implementation)name},
        {"modelNumber", "@@:", (Implementation)name},
        {"serialNumber", "@@:", (Implementation)name},
        {"firmwareRevision", "@@:", (Implementation)name},
        {"hardwareRevision", "@@:", (Implementation)name},
        {"ppid", "@@:", (Implementation)name},
        {"macAddress", "@@:", (Implementation)no_address},
        {"setDelegate:", "v@:@", (Implementation)set_delegate},
        {"setNMEASentencesToFilter:", "B@:@", (Implementation)no_filter},
        {"getEphemerisURL:", "B@:^@", (Implementation)no_ephemeris},
        {"sendGpsWeek:gpsTOW:", "B@:Qd", (Implementation)no_reference_time},
        {"sendEphemerisPointDataGpsWeek:gpsTOW:latitude:longitude:accuracy:", "B@:QdddS",
            (Implementation)no_reference_position},
        {"sendGPRMCDataStatusValueA:ValueV:ValueX:", "B@:BBB", (Implementation)ignore_status},
        {"accessoryHasNMEASentencesAvailable", "B@:", (Implementation)has_sentences},
        {"getNMEASentence:", "B@:^@", (Implementation)get_sentence},
    };
    for (size_t n = 0; n < sizeof(methods) / sizeof(methods[0]); ++n) {
        if (!class_addMethod(cls, sel_registerName(methods[n].name), methods[n].function, methods[n].type)) {
            objc_disposeClassPair(cls);
            return false;
        }
    }
    objc_registerClassPair(cls);
    accessory = message(cls, "new");
    sentences = message(objc_getClass("NSMutableArray"), "new");
    center = message(objc_getClass("NSNotificationCenter"), "defaultCenter");
    manager = message(objc_getClass("EAAccessoryManager"), "sharedAccessoryManager");
    return accessory && sentences && center && manager;
}

static void notify_accessory(Object notification, Object key) {
    Object props = ((Object (*)(Object, Selector, Object, Object))objc_msgSend)(
        objc_getClass("NSDictionary"), sel_registerName("dictionaryWithObject:forKey:"), accessory, key);
    ((void (*)(Object, Selector, Object, Object, Object))objc_msgSend)(
        center, sel_registerName("postNotificationName:object:userInfo:"), notification, manager, props);
}

static void receive_sentence(void *data) {
    Object pool = objc_autoreleasePoolPush();
    if (prepare_accessory()) {
        if (!atomic_exchange(&connected, true))
            notify_accessory(EAAccessoryDidConnectNotification, EAAccessoryKey);
        objc_sync_enter(accessory);
        if (queued() < 16) set_object(sentences, "addObject:", string(data));
        objc_sync_exit(accessory);
        notify_accessory(EAAccessoryDidReceiveNMEASentenceNotification, EAAccessoryNMEASentenceFromAccessoryKey);
    }
    objc_autoreleasePoolPop(pool);
}

static void disconnect_accessory(void *unused) {
    (void)unused;
    if (!atomic_exchange(&connected, false)) return;
    Object pool = objc_autoreleasePoolPush();
    objc_sync_enter(accessory);
    message(sentences, "removeAllObjects");
    objc_sync_exit(accessory);
    notify_accessory(EAAccessoryDidDisconnectNotification, EAAccessoryKey);
    objc_autoreleasePoolPop(pool);
}

static bool valid_sentence(const char *line, size_t length) {
    if (length < 12 || line[length - 5] != '*' || line[length - 2] != '\r' ||
        (memcmp(line, "$GPRMC,", 7) && memcmp(line, "$GPGGA,", 7))) return false;
    unsigned char checksum = 0;
    for (size_t n = 1; n < length - 5; ++n) {
        unsigned char ch = line[n];
        if (ch < 32 || ch > 126) return false;
        checksum ^= ch;
    }
    const char hex[] = "0123456789ABCDEF";
    return line[length - 4] == hex[checksum >> 4] && line[length - 3] == hex[checksum & 15];
}

static void stream_positions(int fd) {
    char input[512], line[128];
    size_t used = 0;
    for (;;) {
        struct PollFd socket = {fd, kPollIn, 0};
        int ready = poll(&socket, 1, 8000);
        if (ready < 0 && *__error() == kInterrupted) continue;
        if (ready < 0) return;
        if (ready == 0) {
            dispatch_sync_f(&_dispatch_main_q, NULL, disconnect_accessory);
            used = 0;
            continue;
        }
        long bytes = read(fd, input, sizeof input);
        if (bytes < 0 && *__error() == kInterrupted) continue;
        if (bytes <= 0) return;
        for (long i = 0; i < bytes; ++i) {
            if (used < sizeof(line) - 1) line[used++] = input[i];
            if (input[i] != '\n') continue;
            if (used < sizeof(line) - 1 && valid_sentence(line, used)) {
                line[used] = '\0';
                dispatch_sync_f(&_dispatch_main_q, line, receive_sentence);
            }
            used = 0;
        }
    }
}

static void read_positions(void *unused) {
    (void)unused;
    sleep(3);
    for (;;) {
        int fd = open("/dev/idroid-gps", kCloseOnExec);
        if (fd >= 0) {
            stream_positions(fd);
            close(fd);
            dispatch_sync_f(&_dispatch_main_q, NULL, disconnect_accessory);
        }
        sleep(2);
    }
}

__attribute__((constructor)) static void start_provider(void) {
    dispatch_async_f(dispatch_get_global_queue(0, 0), NULL, read_positions);
}
