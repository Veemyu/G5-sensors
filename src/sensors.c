/* Where the numbers come from:
 *
 * - The thermal plugin of the system lists every sensor under "IOHWSensors", in
 *   16.16 fixed point and calibrated for these very processors. It measures those
 *   its fan control needs once a second; the others it read once, at startup.
 * - Those others are asked themselves: "force-update" makes a driver measure.
 * - The same request, with a fan's number, makes the fan controller's driver
 *   read that fan's speed. Without it "current-value" is the speed at startup.
 * - A target instead of "force-update" sets the fan. Only tell() does that.
 * - No driver knows the processors' present speed, so it is timed. */
#include "sensors.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>
#include <mach/mach_time.h>
#include <sys/types.h>
#include <sys/sysctl.h>

enum { SLOW = 5 };      /* updates between two readings of the slow sensors */

/* The order in the menu. '?' stands for the processor's letter. */
static const struct {
    sensor_kind kind;
    const char *location, *name, *brief;
} names[] = {
    { TEMPERATURE, "CPU ? AD7417 AD1", "CPU ?", "?" },
    { TEMPERATURE, "CPU ? AD7417 AMB", "CPU ? board", "? board" },
    { TEMPERATURE, "U3 HEATSINK", "Chipset heatsink (U3)", "U3" },
    { TEMPERATURE, "BACKSIDE", "Back of the logic board", "Back" },
    { TEMPERATURE, "MLB MAX6690 AMB", "Logic board", "Board" },
    { TEMPERATURE, "MLB INLET AMB", "Air intake", "Air" },
    { TEMPERATURE, "DRIVE BAY", "Drive bay", "Drives" },
    { FAN, "CPU ? INTAKE", "CPU ? intake", "? in" },
    { FAN, "CPU ? EXHAUST", "CPU ? exhaust", "? out" },
    { FAN, "CPU ? PUMP", "CPU ? pump", "? pump" },
    { FAN, "BACKSIDE", "Back of the logic board", "Back" },
    { FAN, "SLOT", "Card slots", "Slots" },
    { FAN, "DRIVE BAY", "Drive bay", "Drives" },
    { POWER, "CPU ? POWER", "CPU ?", "?" },
    { POWER, "SLOT COMBINED", "Card slots", "Slots" },
    { CURRENT, "CPU ? AD7417 AD4", "CPU ? core", "?" },
    { CURRENT, "CPU ? AD7417 AD2", "CPU ? 12 V supply", "? 12 V" },
    { VOLTAGE, "CPU ? AD7417 AD3", "CPU ? core", "?" }
};

/* The letter '?' stood for, a space if there is none, 0 if it does not match. */
static char matches(const char *pattern, const char *text)
{
    char letter = ' ';
    for (; *pattern && *text; pattern++, text++) {
        if (*pattern == '?')
            letter = *text;
        else if (*pattern != *text)
            return 0;
    }
    return *pattern || *text ? 0 : letter;
}

static void fill(char *out, size_t size, const char *pattern, char letter)
{
    size_t i;
    for (i = 0; i + 1 < size && pattern[i]; i++)
        out[i] = pattern[i] == '?' ? letter : pattern[i];
    out[i] = 0;
}

static CFTypeRef get(CFDictionaryRef d, CFStringRef key, CFTypeID type)
{
    CFTypeRef v = d ? CFDictionaryGetValue(d, key) : NULL;
    return v && CFGetTypeID(v) == type ? v : NULL;
}

static CFArrayRef get_array(CFDictionaryRef d, CFStringRef key)
{
    return (CFArrayRef)get(d, key, CFArrayGetTypeID());
}

/* The dictionary at a place of a list, NULL if there is none. */
static CFDictionaryRef entry(CFArrayRef list, CFIndex i)
{
    CFTypeRef v = list && i < CFArrayGetCount(list) ? CFArrayGetValueAtIndex(list, i) : NULL;
    return v && CFGetTypeID(v) == CFDictionaryGetTypeID() ? (CFDictionaryRef)v : NULL;
}

static CFIndex length(CFArrayRef list)
{
    return list ? CFArrayGetCount(list) : 0;
}

/* Some numbers are kept as four bytes, highest first. */
static int get_number(CFDictionaryRef d, CFStringRef key, double *out)
{
    CFNumberRef n = (CFNumberRef)get(d, key, CFNumberGetTypeID());
    CFDataRef bytes = (CFDataRef)get(d, key, CFDataGetTypeID());

    if (n)
        return CFNumberGetValue(n, kCFNumberDoubleType, out);
    if (bytes && CFDataGetLength(bytes) == 4) {
        const UInt8 *b = CFDataGetBytePtr(bytes);
        *out = b[0] * 16777216.0 + b[1] * 65536.0 + b[2] * 256.0 + b[3];
        return 1;
    }
    return 0;
}

static int get_text(CFDictionaryRef d, CFStringRef key, char *out, CFIndex size)
{
    CFStringRef s = (CFStringRef)get(d, key, CFStringGetTypeID());
    return s && CFStringGetCString(s, out, size, kCFStringEncodingUTF8);
}

static CFTypeRef property(unsigned service, CFStringRef name, CFTypeID type)
{
    CFTypeRef v = service ? IORegistryEntryCreateCFProperty(service, name, NULL, 0) : NULL;
    if (v && CFGetTypeID(v) != type) {
        CFRelease(v);
        v = NULL;
    }
    return v;
}

static void put_number(CFMutableDictionaryRef d, CFStringRef key, long value)
{
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberLongType, &value);
    if (n) {
        CFDictionarySetValue(d, key, n);
        CFRelease(n);
    }
}

/* Makes a driver measure; `fan` is the fan's number, below 0 for a sensor. */
static void measure(unsigned service, long fan)
{
    CFMutableDictionaryRef request = CFDictionaryCreateMutable(NULL, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    if (!request)
        return;
    CFDictionarySetValue(request, CFSTR("force-update"), kCFBooleanTrue);
    if (fan >= 0)
        put_number(request, CFSTR("control-id"), fan);
    IORegistryEntrySetCFProperties(service, request);
    CFRelease(request);
}

/* Sets a fan, in the controller's unit: rpm, or 255ths of full power. */
static int tell(unsigned fcu, long fan, long target)
{
    CFMutableDictionaryRef request = CFDictionaryCreateMutable(NULL, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int ok;

    if (!request)
        return 0;
    put_number(request, CFSTR("control-id"), fan);
    put_number(request, CFSTR("target-value"), target);
    ok = IORegistryEntrySetCFProperties(fcu, request) == KERN_SUCCESS;
    CFRelease(request);
    return ok;
}

/* The target a list of controls names for a fan, below 0 if it has none. */
static double target_in(CFArrayRef list, long fan)
{
    CFIndex i;
    double id, value;

    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        if (get_number(d, CFSTR("control-id"), &id) && (long)id == fan &&
                get_number(d, CFSTR("target-value"), &value))
            return value;
    }
    return -1;
}

/* The processor's speed in MHz, 0 if it cannot be told. An addition that needs the
 * one before it takes a PowerPC 970 two cycles. An interruption only makes a run
 * slower, so the fastest of a few is right. All of it takes half a millisecond. */
static double core_speed(void)
{
    double best = 0;
#if defined(__ppc__) || defined(__ppc64__)
    enum { RUNS = 8, TURNS = 3500, CYCLES = 16 * 2 };
    mach_timebase_info_data_t base;
    int subtype = 0, i;
    size_t size = sizeof subtype;

    if (sysctlbyname("hw.cpusubtype", &subtype, &size, NULL, 0) || subtype != 100 ||
            mach_timebase_info(&base) != KERN_SUCCESS)
        return 0;
    for (i = 0; i < RUNS; i++) {
        unsigned long x = 1, turns = TURNS;
        uint64_t from = mach_absolute_time(), to;
        double speed;
#define FOUR "add %0,%0,%0\n\tadd %0,%0,%0\n\tadd %0,%0,%0\n\tadd %0,%0,%0\n\t"
        __asm__ volatile("mtctr %1\n1:\t" FOUR FOUR FOUR FOUR "bdnz 1b"
                         : "+r" (x) : "r" (turns) : "ctr");
#undef FOUR
        to = mach_absolute_time();
        speed = (double)TURNS * CYCLES * 1000 / ((double)(to - from) * base.numer / base.denom);
        if (speed > best)
            best = speed;
    }
#endif
    return best;
}

static sensor *find(sensors *s, long id, int fan)
{
    int i;
    for (i = 0; i < s->count; i++)
        if (s->list[i].id == id && (s->list[i].kind == FAN) == fan)
            return &s->list[i];
    return NULL;
}

static sensor *add(sensors *s, sensor_kind kind, CFDictionaryRef d, long id)
{
    char location[40];
    sensor *n;
    size_t i;

    if (s->count == SENSORS_MAX || !get_text(d, CFSTR("location"), location, sizeof location))
        return NULL;
    n = &s->list[s->count++];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->id = id;
    n->target = -1;
    n->scale = 1 / 65536.0;
    n->rank = 1000 + s->count;
    snprintf(n->key, sizeof n->key, "%d %s", (int)kind, location);
    snprintf(n->name, sizeof n->name, "%s", location);
    snprintf(n->brief, sizeof n->brief, "%s", location);
    for (i = 0; i < sizeof names / sizeof *names; i++) {
        char letter = names[i].kind == kind ? matches(names[i].location, location) : 0;
        if (letter) {
            fill(n->name, sizeof n->name, names[i].name, letter);
            fill(n->brief, sizeof n->brief, names[i].brief, letter);
            /* Both processors' readings of a sort stand together. */
            n->rank = (int)i * 8 + (letter == ' ' ? 0 : letter - 'A');
            break;
        }
    }
    return n;
}

static void set(sensor *n, double value)
{
    n->now = value;
    if (!n->known || value < n->low)
        n->low = value;
    if (!n->known || value > n->high)
        n->high = value;
    n->known = 1;
}

/* Is the sensor one that the system's own fan control reads all the time? If
 * so, *limit is the highest value it allows, where it names one. */
static int watched(CFDictionaryRef profile, long id, double *limit)
{
    CFArrayRef loops = get_array(profile, CFSTR("CtrlLoopArray"));
    CFIndex i, j;
    int found = 0;

    for (i = 0; i < length(loops); i++) {
        CFDictionaryRef loop = entry(loops, i);
        CFArrayRef ids = get_array(loop, CFSTR("SensorIDArray"));
        for (j = 0; j < length(ids); j++) {
            CFTypeRef v = CFArrayGetValueAtIndex(ids, j);
            long other = -1;
            if (CFGetTypeID(v) != CFNumberGetTypeID() ||
                    !CFNumberGetValue((CFNumberRef)v, kCFNumberLongType, &other) || other != id)
                continue;
            found = 1;
            if (j == 0 && get_number(entry(get_array(loop, CFSTR("MetaStateArray")), 0),
                                     CFSTR("input-max"), limit))
                *limit /= 65536;
        }
    }
    return found;
}

/* The factor of a reading that is a bare converter value, 0 if none is given. */
static double factor(CFDictionaryRef profile, long id)
{
    CFArrayRef list = get_array(profile, CFSTR("SensorArray"));
    CFIndex i;
    double number, scale;

    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        if (get_number(d, CFSTR("sensor-id"), &number) && (long)number == id &&
                get_number(d, CFSTR("scaling-factor"), &scale))
            return scale / 65536;
    }
    return 0;
}

static void add_sensors(sensors *s)
{
    static const char *const types[] = { "temperature", "", "power", "current", "voltage" };
    CFArrayRef list = property(s->plugin, CFSTR("IOHWSensors"), CFArrayGetTypeID());
    CFDictionaryRef profile = property(s->plugin, CFSTR("IOPlatformThermalProfile"),
                                       CFDictionaryGetTypeID());
    io_iterator_t services = 0;
    io_service_t service;
    CFIndex i;

    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        char type[24];
        double id;
        int kind;
        if (!get_number(d, CFSTR("sensor-id"), &id) || !get_text(d, CFSTR("type"), type, sizeof type))
            continue;
        for (kind = 0; kind <= VOLTAGE; kind++) {
            if (kind != FAN && !strcmp(type, types[kind])) {
                sensor *n = add(s, (sensor_kind)kind, d, (long)id);
                if (n && !watched(profile, n->id, &n->limit))
                    n->scale = 0;               /* until its own driver is found */
            }
        }
    }
    if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceMatching("IOHWSensor"),
                                     &services) == KERN_SUCCESS) {
        while ((service = IOIteratorNext(services))) {
            CFMutableDictionaryRef d = NULL;
            sensor *n = NULL;
            char type[24] = "";
            double id;
            if (IORegistryEntryCreateCFProperties(service, &d, NULL, 0) == KERN_SUCCESS && d) {
                if (get_number(d, CFSTR("sensor-id"), &id))
                    n = find(s, (long)id, 0);
                get_text(d, CFSTR("type"), type, sizeof type);
                CFRelease(d);
            }
            if (n && n->scale == 0) {
                n->scale = n->kind == TEMPERATURE && !strcmp(type, "temperature")
                    ? 1 / 65536.0 : factor(profile, n->id);
                if (n->scale != 0) {
                    n->service = service;
                    continue;                   /* kept, so not released */
                }
            }
            IOObjectRelease(service);
        }
        IOObjectRelease(services);
    }
    /* What nobody measures and nobody can ask for would only show old values:
     * a virtual sensor, or the single voltages of the card slots. */
    for (i = 0; i < s->count; ) {
        if (s->list[i].scale == 0)
            s->list[i] = s->list[--s->count];
        else
            i++;
    }
    if (list)
        CFRelease(list);
    if (profile)
        CFRelease(profile);
}

static void add_fans(sensors *s)
{
    CFArrayRef list = property(s->fcu, CFSTR("control-info"), CFArrayGetTypeID());
    CFIndex i;

    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        char type[24];
        double id;
        if (get_number(d, CFSTR("control-id"), &id) && get_text(d, CFSTR("type"), type, sizeof type)) {
            sensor *n = add(s, FAN, d, (long)id);
            if (n)
                n->percent = !strcmp(type, "fan-pwm");
        }
    }
    if (list)
        CFRelease(list);
}

static double system_speed(const char *name)
{
    unsigned char raw[8];
    size_t size = sizeof raw;

    if (sysctlbyname(name, raw, &size, NULL, 0))
        return 0;
    if (size == 4)
        return *(unsigned int *)(void *)raw / 1e6;
    return size == 8 ? *(uint64_t *)(void *)raw / 1e6 : 0;
}

/* The clock chip's VCO at full speed, in MHz; 0 if unknown. The firmware's command
 * for full speed ends with the chip's N and M, and its data sheet says: crystal *
 * 26.823 * N / M. */
static double clock_vco(void)
{
    io_iterator_t chips = 0;
    io_service_t chip;
    double speed = 0;

    if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceNameMatching("i2c-hwclock"),
                                     &chips) != KERN_SUCCESS)
        return 0;
    while ((chip = IOIteratorNext(chips))) {
        CFDataRef model = property(chip, CFSTR("compatible"), CFDataGetTypeID());
        CFDataRef command = property(chip, CFSTR("platform-do-set-frequency-high"), CFDataGetTypeID());
        CFIndex size = command ? CFDataGetLength(command) : 0;
        if (model && CFDataGetLength(model) >= 8 && size >= 2 &&
                !memcmp(CFDataGetBytePtr(model), "cy28508", 8)) {
            const UInt8 *end = CFDataGetBytePtr(command) + size;
            if (end[-1])
                speed = 14.31818 * 26.823 * end[-2] / end[-1];
        }
        if (model)
            CFRelease(model);
        if (command)
            CFRelease(command);
        IOObjectRelease(chip);
    }
    IOObjectRelease(chips);
    return speed;
}

static void add_clock(sensors *s, sensor_kind kind, long id, const char *name, const char *brief,
                      double rated)
{
    sensor *n;

    if (s->count == SENSORS_MAX)
        return;
    n = &s->list[s->count++];
    memset(n, 0, sizeof *n);
    n->kind = kind;
    n->id = id;                 /* below 0, no driver has such a number */
    n->rank = (int)-id;
    n->target = rated;
    snprintf(n->key, sizeof n->key, "%d %s", (int)kind, name);
    snprintf(n->name, sizeof n->name, "%s", name);
    snprintf(n->brief, sizeof n->brief, "%s", brief);
}

enum { CORE = -1, BUS = -2, REFERENCE = -3 };

/* All processors hang on one clock, so there is one speed for all of them. */
static void add_clocks(sensors *s)
{
    double core = system_speed("hw.cpufrequency"), bus = system_speed("hw.busfrequency");
    double vco = clock_vco(), ratio, multiplier;
    int divider;

    if (core <= 0 || core_speed() <= 0)
        return;
    add_clock(s, SPEED, CORE, "Processor cores", "Core", core);
    if (bus > 0) {
        s->ratio = core / bus;
        add_clock(s, SPEED, BUS, "Processor bus", "Bus", bus);
        add_clock(s, MULTIPLIER, BUS, "Cores to bus", "Bus", -1);
    }
    /* The chip divides its VCO by 3 or 2, a register that cannot be read from here.
     * The processors multiply the result by 6 or 8 (Apple's Developer Note), so the
     * divider is the one that gives such a multiplier: 1.8 GHz is VCO 676 / 3 x 8;
     * the firmware's entry for 2.0 GHz only fits VCO 500 / 2 x 8 (not seen on one). */
    for (divider = 3; vco > 0 && divider >= 2 && !s->reference; divider--) {
        ratio = core * divider / vco;
        multiplier = (double)(long)(ratio + 0.5);
        if ((multiplier == 6 || multiplier == 8) && ratio > multiplier * 0.99 &&
                ratio < multiplier * 1.01) {
            s->reference = multiplier;
            add_clock(s, SPEED, REFERENCE, "Clock chip", "Clock", core / multiplier);
            add_clock(s, MULTIPLIER, REFERENCE, "Cores to clock chip", "Clock", -1);
        }
    }
}

int sensors_open(sensors *s)
{
    int i, j;

    memset(s, 0, sizeof *s);
    s->plugin = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOPlatformPlugin"));
    s->fcu = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleFCU"));
    add_sensors(s);
    add_fans(s);
    add_clocks(s);
    for (i = 1; i < s->count; i++) {
        sensor n = s->list[i];
        for (j = i; j > 0 && (s->list[j - 1].kind > n.kind ||
                (s->list[j - 1].kind == n.kind && s->list[j - 1].rank > n.rank)); j--)
            s->list[j] = s->list[j - 1];
        s->list[j] = n;
    }
    return s->count;
}

void sensors_update(sensors *s)
{
    CFArrayRef list;
    CFIndex i;
    int k;
    double id, value, core = core_speed();     /* before the rest wakes the processor up */

    for (k = 0; k < s->count; k++) {
        sensor *n = &s->list[k];
        if (n->kind == SPEED || n->kind == MULTIPLIER) {
            double by = n->id == BUS ? s->ratio : n->id == REFERENCE ? s->reference : 1;
            if (core > 0)
                set(n, n->kind == SPEED ? core / by : by);
        } else if (n->kind == FAN) {
            measure(s->fcu, n->id);
        } else if (n->service && s->updates % SLOW == 0) {
            CFNumberRef raw;
            measure(n->service, -1);
            raw = property(n->service, CFSTR("current-value"), CFNumberGetTypeID());
            if (raw) {
                if (CFNumberGetValue(raw, kCFNumberDoubleType, &value))
                    set(n, value * n->scale);
                CFRelease(raw);
            }
        }
    }
    list = property(s->fcu, CFSTR("control-info"), CFArrayGetTypeID());
    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        sensor *n = get_number(d, CFSTR("control-id"), &id) ? find(s, (long)id, 1) : NULL;
        if (n && get_number(d, CFSTR("current-value"), &value))
            set(n, value);
        if (n && get_number(d, CFSTR("target-value"), &value))
            n->target = n->percent ? value * 100 / 255 : value;
    }
    if (list)
        CFRelease(list);
    list = property(s->plugin, CFSTR("IOHWSensors"), CFArrayGetTypeID());
    for (i = 0; i < length(list); i++) {
        CFDictionaryRef d = entry(list, i);
        sensor *n = get_number(d, CFSTR("sensor-id"), &id) ? find(s, (long)id, 0) : NULL;
        if (n && !n->service && get_number(d, CFSTR("current-value"), &value))
            set(n, value * n->scale);
    }
    if (list)
        CFRelease(list);
    s->updates++;
}

/* The system's own wish for a fan is kept by the plugin, apart from what the
 * controller was told. The higher one of it and the user's minimum counts, so
 * the system can always cool more. */
static long wanted(CFArrayRef system, const sensor *n)
{
    double own = target_in(system, n->id), minimum = n->minimum;

    if (own < 0)
        return -1;
    if (n->percent) {
        own = (long)(own * 255 / 100);
        minimum = (long)(minimum * 255 / 100);
    }
    return (long)(own > minimum ? own : minimum);
}

int sensors_minimum(sensors *s, sensor *n, double minimum)
{
    CFArrayRef system;
    long target;
    int ok;

    if (n->kind != FAN)
        return 0;
    system = property(s->plugin, CFSTR("IOHWControls"), CFArrayGetTypeID());
    n->minimum = minimum > 0 ? minimum : 0;
    target = wanted(system, n);
    ok = target >= 0 && tell(s->fcu, n->id, target);
    if (!ok)
        n->minimum = 0;
    if (system)
        CFRelease(system);
    return ok;
}

int sensors_default_fans(sensors *s)
{
    int i, attempt, failed = 0;

    for (i = 0; i < s->count; i++)
        s->list[i].minimum = 0;
    /* The system may change its mind between sending and looking: so three times. */
    for (attempt = 0; attempt < 3; attempt++) {
        CFArrayRef system = property(s->plugin, CFSTR("IOHWControls"), CFArrayGetTypeID());
        CFArrayRef told;
        for (i = 0; i < s->count; i++) {
            const sensor *n = &s->list[i];
            long target = n->kind == FAN ? wanted(system, n) : -1;
            if (target >= 0)
                tell(s->fcu, n->id, target);
        }
        if (system)
            CFRelease(system);
        system = property(s->plugin, CFSTR("IOHWControls"), CFArrayGetTypeID());
        told = property(s->fcu, CFSTR("control-info"), CFArrayGetTypeID());
        for (i = failed = 0; i < s->count; i++) {
            const sensor *n = &s->list[i];
            long target = n->kind == FAN ? wanted(system, n) : -1;
            if (n->kind == FAN && (target < 0 || (long)target_in(told, n->id) != target))
                failed++;
        }
        if (system)
            CFRelease(system);
        if (told)
            CFRelease(told);
        if (!failed)
            break;
    }
    return failed;
}

void sensors_hold(sensors *s)
{
    CFArrayRef system, told;
    int i, any = 0;

    for (i = 0; i < s->count; i++)
        any |= s->list[i].minimum > 0;
    if (!any)
        return;
    system = property(s->plugin, CFSTR("IOHWControls"), CFArrayGetTypeID());
    told = property(s->fcu, CFSTR("control-info"), CFArrayGetTypeID());
    for (i = 0; i < s->count; i++) {
        const sensor *n = &s->list[i];
        long target = n->minimum > 0 ? wanted(system, n) : -1;
        if (target >= 0 && (long)target_in(told, n->id) != target)
            tell(s->fcu, n->id, target);
    }
    if (system)
        CFRelease(system);
    if (told)
        CFRelease(told);
}

void sensors_restart(sensors *s)
{
    int i;
    for (i = 0; i < s->count; i++)
        s->list[i].low = s->list[i].high = s->list[i].now;
}

void sensors_close(sensors *s)
{
    int i;
    for (i = 0; i < s->count; i++)
        if (s->list[i].minimum > 0)
            sensors_minimum(s, &s->list[i], 0);
    for (i = 0; i < s->count; i++)
        if (s->list[i].service)
            IOObjectRelease(s->list[i].service);
    if (s->plugin)
        IOObjectRelease(s->plugin);
    if (s->fcu)
        IOObjectRelease(s->fcu);
    memset(s, 0, sizeof *s);
}

const char *sensors_format(sensor_kind kind, double value, char *out, unsigned long size)
{
    switch (kind) {
    case TEMPERATURE: snprintf(out, size, "%.1f \xc2\xb0" "C", value); break;
    case FAN:         snprintf(out, size, "%.0f rpm", value); break;
    case POWER:       snprintf(out, size, "%.1f W", value); break;
    case CURRENT:     snprintf(out, size, "%.1f A", value); break;
    case SPEED:
        if (value >= 1000)
            snprintf(out, size, "%.2f GHz", value / 1000);
        else
            snprintf(out, size, "%.0f MHz", value);
        break;
    case MULTIPLIER:  snprintf(out, size, "%g\xc3\x97", value); break;
    default:          snprintf(out, size, "%.2f V", value); break;
    }
    return out;
}
