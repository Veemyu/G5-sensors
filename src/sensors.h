/* The temperatures, fans, currents, voltages and powers a Power Mac G5 measures,
 * see docs/readings.md. For Macs whose fans hang on Apple's fan controller (FCU):
 * PowerMac7,2 (tested) and probably 7,3 and the Xserve G5.
 *
 * Only reads, with one exception: sensors_minimum() can make a fan turn faster
 * than the system asks for, never slower. */
#ifndef SENSORS_H
#define SENSORS_H

enum { SENSORS_MAX = 64 };

/* New kinds go to the end: the numbers are in the saved keys. */
typedef enum { TEMPERATURE, FAN, POWER, CURRENT, VOLTAGE, SPEED, MULTIPLIER, KINDS } sensor_kind;

typedef struct {
    char key[48];      /* the driver's name, the same in every run */
    char name[48];     /* for people */
    char brief[16];    /* for the menu bar */
    sensor_kind kind;
    long id;           /* the driver's number */
    int rank;          /* place within its kind */
    int known;         /* measured at least once */
    double now, low, high;
    double limit;      /* the highest Apple allows, 0 if unknown */
    double target;     /* fans: what the controller was told, speeds: the rated one;
                        * below 0 if unknown */
    double minimum;    /* fans: the user's lowest speed, in the target's unit, 0 if none */
    int percent;       /* the target is a share of full power, not a speed */
    unsigned service;  /* must be asked to measure, else 0 */
    double scale;      /* from the driver's number to a value */
} sensor;

typedef struct {
    sensor list[SENSORS_MAX];
    int count;
    unsigned plugin, fcu;
    unsigned long updates;
    double ratio;      /* core speed to bus speed, 0 if unknown */
    double reference;  /* core speed to the clock chip's output, 0 if unknown */
} sensors;

/* How many were found; 0 on a Mac without these drivers. */
int sensors_open(sensors *s);

/* Measures. Fans and processors every time, the slow rest every fifth time. */
void sensors_update(sensors *s);

/* Lets a fan turn at least this fast, in rpm or percent as n->percent says; 0
 * gives it back to the system. Returns 0 if this Mac does not allow it. */
int sensors_minimum(sensors *s, sensor *n, double minimum);

/* Gives every fan back to the system's own fan curve, whoever set it, and looks
 * whether the controller took it. Returns how many fans it failed for. */
int sensors_default_fans(sensors *s);

/* The system sets its fans again and again, so this must be called a few times a
 * second while there is a minimum. Does nothing if there is none. */
void sensors_hold(sensors *s);

/* Lowest and highest start again. */
void sensors_restart(sensors *s);

void sensors_close(sensors *s);

/* "54.2 °C", "1013 rpm", speeds are in MHz; UTF-8. Returns out. */
const char *sensors_format(sensor_kind kind, double value, char *out, unsigned long size);

#endif
