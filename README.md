# G5 Sensors

Every temperature, fan, power, current and voltage a Power Mac G5 measures, and the
speed its processors really run at, in the menu bar of Mac OS X 10.4 Tiger. Native PowerPC, C99 and Cocoa, no dependencies.

```
                                                    A 59°  B 55°

  Temperatures                 now    lowest   highest
✓ CPU A                    59.2 °C   59.0 °C   59.2 °C
✓ CPU B                    55.0 °C   55.0 °C   55.1 °C
  Chipset heatsink (U3)    52.6 °C   52.5 °C   52.6 °C
  Air intake               23.4 °C   23.0 °C   23.4 °C
  ...
  Fans                         now    lowest   highest  asked for
  CPU A intake             920 rpm   920 rpm   948 rpm    903 rpm
  CPU B intake             847 rpm   847 rpm   892 rpm    821 rpm
  Back of the logic board  902 rpm   899 rpm   905 rpm       20 %
  ...
```

The menu, with both processors busy; power, currents, voltages, the processor clock
and its multipliers follow below.

- **Real fan speeds.** The I/O Registry shows a fan's speed at startup, or the speed
  the system asks for. This program has the fan controller measure.
- **Calibrated processor temperatures**, the same ones the system controls its fans
  by.
- **Real processor speed.** Mac OS X only knows the speed the firmware gave it. This
  program times the processor, so you see it step down when idle: 1.80 GHz to 1.31 on
  the tested Mac. With it come the speed of the bus and of the clock chip, and the
  multipliers.
- **Minimum fan speeds.** *Fan Speeds* in the menu lets each fan turn at least as fast
  as you choose. The system can still go higher, never lower, so this cannot make
  the Mac hotter. *Automatic* and quitting give the fan back.
- **Restore Default Fan Curve** in the menu gives every fan back to the system at once,
  also one that another program set, and checks that it worked.
- Lowest and highest value of everything since the start.
- A click on a line puts its value into the menu bar, or takes it out. It
  remembers which.
- A processor's temperature turns red at the limit Apple set for it.
- It needs no administrator rights, and changes nothing until you choose a minimum.

## Which Macs

| Mac | State |
|---|---|
| PowerMac7,2 (2003), 10.4.11 | tested, with two 1.8 GHz processors, also overclocked to 1.9, 2.0 and 2.05 GHz ([g5-oc](https://github.com/Veemyu/g5-oc)) |
| PowerMac7,2 with 2.0 GHz processors | may work; the clock chip is taken to divide by 2 there, not tested |
| PowerMac7,3 and Xserve G5 | same fan controller, may work, not tested |
| Later G5s, iMac G5 | another fan controller, fans will be missing |

## Building

On the G5, with Xcode 2.5:

```bash
./build.sh ~/Desktop
```

That makes `G5 Sensors.app` on the desktop. To start it with the Mac, add it in
System Preferences, Accounts, Login Items.

## In a terminal

All values once:

```bash
"G5 Sensors.app/Contents/MacOS/G5 Sensors" --print
```

All fans back to the system's own control. Quit the program first, or it sets its
minimums again:

```bash
"G5 Sensors.app/Contents/MacOS/G5 Sensors" --default-fans
```

A line of values every 10 seconds, separated by tabs, for a spreadsheet:

```bash
"G5 Sensors.app/Contents/MacOS/G5 Sensors" --log 10
```

## More

[docs/readings.md](docs/readings.md): where each value comes from, and which ones
to be careful with.

## License

[MIT](LICENSE). Not affiliated with Apple. Without any warranty: it uses the same
drivers that control the cooling, so use it at your own risk.
