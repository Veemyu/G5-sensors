# Where the values come from

Reading the I/O Registry is not enough. Some of its numbers are live, some are as
old as the last start:

| Value | In the registry | What this program does |
|---|---|---|
| Processor temperature, voltage, current, power | live, once a second: the system's fan control needs them | reads the thermal plugin's list `IOHWSensors`, 16.16 fixed point |
| Chipset heatsink, drive bay, power of the card slots | live, for the same reason | the same |
| Fan speeds | `current-value` is the speed at startup, for good; `target-value` is what the system asks for | asks the fan controller's driver to measure |
| Board and intake temperatures, 12 V currents | measured once at startup | asks each sensor's driver to measure |

Fans are read every 2 seconds, the sensors that have to be asked every 10.

## Asking a driver to measure

`IORegistryEntrySetCFProperties` with a dictionary that holds `force-update`:

- on an `IOHWSensor` it renews that sensor's `current-value`,
- on `AppleFCU`, together with a fan's `control-id`, it reads that fan's speed over
  I2C and stores it in `control-info`.

One fan takes 4.5 ms, a sensor 4 to 11.

**Careful if you change this:** the same call on `AppleFCU` with a `target-value` and
without `force-update` *sets the fan*, and no administrator rights are needed for
it. This program never sends a target.

## Processor temperatures

A processor's own sensor service holds a bare converter value. The thermal plugin
turns it into a temperature with the calibration stored on each processor board.
Reading the converter value as if it were a temperature gave 7 to 8 degrees too
little on the tested Mac.

The limit comes from the same place. For the tested 1.8 GHz processors the plugin
aims at 63 °C and allows 65.

## What to know about single values

- **A fan at 0 rpm** does not turn, is not connected, or has no speed signal. The
  controller cannot tell these apart. On the tested Mac the fan of the card slots is
  not connected and reads 0.
- **Fans asked for in percent** (card slots, back of the logic board) get a share of
  full power; the others get a speed.
- **CPU board** is the converter chip's own temperature. It hardly moved when the
  processor got 10 degrees warmer, so do not rely on it.
- **The power supply's fan** is set by the system, but nothing measures it. It is not
  shown.
- **Graphics card.** The tested GeForce FX 5200 Ultra has no sensor the system lists.
- **Power of a processor** is its core voltage times its core current, as the plugin
  calculates it.

## Memory

The menu's lines change only while the menu is open. Closed, the program's memory
did not grow in 750 updates; open, Tiger's menus take a third of a kilobyte per
update.
