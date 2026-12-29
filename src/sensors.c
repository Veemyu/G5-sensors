/* Where the numbers come from:
 *
 * - The thermal plugin of the system lists every sensor under "IOHWSensors", in
 *   16.16 fixed point and calibrated for these very processors. It measures those
 *   its fan control needs once a second; the others it read once, at startup.
 * - Those others are asked themselves: "force-update" makes a driver measure.
 * - The same request, with a fan's number, makes the fan controller's driver
 *   read that fan's speed. Without it "current-value" is the speed at startup.
 *   It must never be sent together with a target: that would set the fan. */
#include "sensors.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <string.h>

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

/* Makes a driver measure; `fan` is the fan's number, below 0 for a sensor. */
static void measure(unsigned service, long fan)
{
    CFMutableDictionaryRef request = CFDictionaryCreateMutable(NULL, 0,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    if (!request)
        return;
    CFDictionarySetValue(request, CFSTR("force-update"), kCFBooleanTrue);
    if (fan >= 0) {
        CFNumberRef id = CFNumberCreate(NULL, kCFNumberLongType, &fan);
        if (id) {
            CFDictionarySetValue(request, CFSTR("control-id"), id);
            CFRelease(id);
        }
    }
    IORegistryEntrySetCFProperties(service, request);
    CFRelease(request);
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
    static const char *const types[KINDS] = { "temperature", "", "power", "current", "voltage" };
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
        for (kind = 0; kind < KINDS; kind++) {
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

int sensors_open(sensors *s)
{
    int i, j;

    memset(s, 0, sizeof *s);
    s->plugin = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("IOPlatformPlugin"));
    s->fcu = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("AppleFCU"));
    add_sensors(s);
    add_fans(s);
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
    double id, value;

    for (k = 0; k < s->count; k++) {
        sensor *n = &s->list[k];
        if (n->kind == FAN) {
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
    default:          snprintf(out, size, "%.2f V", value); break;
    }
    return out;
}
