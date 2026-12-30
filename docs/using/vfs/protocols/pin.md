<!-- @copyright Copyright (c) contributors to Project Ocre,
which has been established as Project Ocre a Series of LF Projects, LLC

SPDX-License-Identifier: Apache-2.0 -->

# pin

A directory that is a pin of the board, for a LED, a button or a relay. This page is for anyone who writes a container that uses a pin, or a driver that serves one.

**Experimental:** the files can still change in a later version of Ocre.

```dockerfile
LABEL org.project-ocre.need.led="/dev/led=pin,out,optional,about=Shows that the program works"
LABEL org.project-ocre.need.button="/dev/button=pin,edge"
```

## Words

| Word | The program |
|---|---|
| None | Only reads the level, in `value`. It does not matter if the pin is an input or an output |
| `in` | Reads the level of an input |
| `out` | Changes the level |
| `edge` | Waits for a change of an input, in the file `edge`. It includes `in` |

`in` and `out` cannot be used together. `out` and `edge` are not possible with any driver.

## Which driver fits

The driver is [`gpio`](../drivers/gpio.md). The user chooses the pin, and also if it is active when it is low:

| Option `-D` | Serves |
|---|---|
| `/dev/led=gpio,name=led0,out` | `pin` and `pin,out` |
| `/dev/button=gpio,name=sw0` | `pin` and `pin,in` |
| `/dev/button=gpio,name=sw0,edge=both`, or `rising`, or `falling` | `pin`, `pin,in` and `pin,edge` |

The need does not say which edge. A program that needs a certain one says it in `about`.

### Without a pin

A pin is a directory, and the driver [`null`](../drivers/null.md) is one file. So `-D /dev/led=null` does not fit. To run the program on a computer without a LED, switch the need off, and give the file in the directory:

<!-- not run: it only shows the options -->

```sh
ocre run --no-need led -D /dev/led/value=null my-image
```

If the need is optional, the program should also work when `open()` fails.

## What the program can rely on

| File | What it is |
|---|---|
| `value` | The level: `0` or `1`, and the end of the line. `1` means active: the LED is on, or the button is pressed. With `out`, write `0`, `1` or `toggle` |
| `edge` | Only with `edge`. A read waits for the next change, and returns the level after it |

[Functions](../drivers/gpio.md#functions) and [Errors](../drivers/gpio.md#errors) in the page of the driver are the specification of these files. There can be more files later, so ignore the ones that you do not know.
