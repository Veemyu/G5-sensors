/* The temperatures, fans, currents, voltages and powers a Power Mac G5 measures,
 * see docs/readings.md. For Macs whose fans hang on Apple's fan controller (FCU):
 * PowerMac7,2 (tested) and probably 7,3 and the Xserve G5.
 *
 * Only reads. The drivers are asked to measure, never to change anything. */
#ifndef SENSORS_H
#define SENSORS_H

enum { SENSORS_MAX = 64 };

typedef enum { TEMPERATURE, FAN, POWER, CURRENT, VOLTAGE, KINDS } sensor_kind;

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
    double target;     /* fans: what the system asks for, below 0 if unknown */
    int percent;       /* the target is a share of full power, not a speed */
    unsigned service;  /* must be asked to measure, else 0 */
    double scale;      /* from the driver's number to a value */
} sensor;

typedef struct {
    sensor list[SENSORS_MAX];
    int count;
    unsigned plugin, fcu;
    unsigned long updates;
} sensors;

/* How many were found; 0 on a Mac without these drivers. */
int sensors_open(sensors *s);

/* Measures. Fans and processors every time, the slow rest every fifth time. */
void sensors_update(sensors *s);

/* Lowest and highest start again. */
void sensors_restart(sensors *s);

void sensors_close(sensors *s);

/* "54.2 °C", "1013 rpm"; UTF-8. Returns out. */
const char *sensors_format(sensor_kind kind, double value, char *out, unsigned long size);

#endif
