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
it. Only the minimum speeds use that.

## Minimum fan speeds

The thermal plugin keeps what the system wants for a fan in `IOHWControls`, apart from
what the controller was told, `target-value` in `control-info`. So the system's wish
stays known while a fan turns faster. The program sends the higher one of that wish and
the chosen minimum, never less than the system wants.

The system sends a new target whenever its wish changes, for the processors' fans up to
once a second. The program therefore looks four times a second and raises the target
again if needed. In between a fan hardly slows down.

*Automatic*, quitting and a plain `kill` send the system's own wish. If the program
crashes or is stopped with `kill -9`, a fan stays at its last speed until the system's wish for it changes,
at the latest until a restart.

*Restore Default Fan Curve* and `--default-fans` do the same for every fan, also those
this program did not set, and then compare what the controller was told with what the
system wants.

The plugin also takes a `force-control-target-value`. That would shut out the system's
own control of the fan, heat or not, so it is not used.

## Processor temperatures

A processor's own sensor service holds a bare converter value. The thermal plugin
turns it into a temperature with the calibration stored on each processor board.
Reading the converter value as if it were a temperature gave 7 to 8 degrees too
little on the tested Mac.

The limit comes from the same place. For the tested 1.8 GHz processors the plugin
aims at 63 °C and allows 65.

## Processor clock

| Value | Where it comes from |
|---|---|
| Processor cores | timed: a chain of additions, each of which takes a PowerPC 970 two cycles. Half a millisecond, every 2 seconds |
| Cores to bus | `hw.cpufrequency` divided by `hw.busfrequency`, as the firmware set them |
| Cores to clock chip | rated speed divided by the output of the CY28508 clock chip: its VCO, from the N and M in the firmware's command for full speed, divided by 3 or 2. Only shown if the multiplier comes out as 6 or 8 |
| Processor bus, clock chip | the timed speed divided by these multipliers |

No property shows the present speed: `hw.cpufrequency` and the plugin's *Clock Slew*
stayed the same while the processors went from 1.80 to 1.31 GHz.

- All processors hang on the same clock chip, so there is one speed for all of them.
- The speed is what the processors run at in that half millisecond. With *Automatic*
  in Energy Saver it changes all the time.
- The multipliers are fixed in the hardware. The system slows the clock chip down, and
  the cores and the bus follow.
- The timing is right to about 0.2 %: 1.805 GHz for a rated 1.8.
- The clock chip divides its VCO by 3 or 2, in a register the system does not show.
  The processors multiply by 6 or 8 (Apple's Developer Note), and only one divider
  gives such a multiplier: 1.8 GHz is VCO 676 MHz / 3 x 8; the firmware's entry for
  the 2.0 GHz models only fits VCO 500 MHz / 2 x 8. Whether those Macs really divide
  by 2 is not confirmed: no code in their Boot ROM is known to set it
  ([g5-oc, FINDINGS §15](https://github.com/Veemyu/g5-oc/blob/main/FINDINGS.md#15-boot-rom-analysis-is-there-a-2-path-2026-12-30-read-only)),
  and this program has not run on one.
- *Rated* is what the firmware told the system, so a firmware overclock changes it
  too. At 1.9 GHz the tested Mac showed 1.90 GHz rated and timed, bus 950 MHz, clock
  chip 237 MHz; at 2.0 GHz 2.00 rated and 2.01 timed, bus 1.00 GHz, clock chip 250 MHz
  rated and 251 timed.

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
