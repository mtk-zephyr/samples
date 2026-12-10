# Board setup

## How Zephyr runs on a Genio EVK

Zephyr is not the only thing on the board. Linux boots first and runs the
**Jailhouse** hypervisor; Zephyr runs as an *inmate* on one core, with a slice
of memory and a short list of devices handed to it. Everything else — storage,
networking, the other cores — stays with Linux.

This has consequences worth knowing before you debug anything:

- **A device Zephyr has not been granted does not fault politely.** Depending on
  the device, an access is either silently discarded or stops the inmate dead.
  If a driver initialises cleanly and then does nothing, suspect the grant
  before you suspect the driver.
- **The image is loaded, not flashed.** `jailhouse cell load` copies it into the
  granted window at `0x8000` and `cell start` releases the core. Nothing
  persists across a board reboot.
- **A cell can be restarted repeatedly** without rebooting Linux, which makes
  the edit-build-run loop fast.

`tools/genio-inmate.sh` does the bring-up, picking the cells from the board's
hostname. Run it on the board:

```bash
adb shell 'sh /root/genio-inmate.sh /root/zephyr.bin'
```

Its second argument picks a different inmate cell. The cell decides which cores
Zephyr gets and what it may use. mtk-jailhouse `v26.1` has nine Zephyr cells
per board, `genio-<board>-evk-<name>.cell`, each named after its file without
the board prefix. Every one grants UART1 (the console), GPIO 38 and 40 on the
40-pin header with their EINTs, and a watchdog of its own; some grant more:

| Cell name | Genio 510 | Genio 700 | Also grants |
|---|---|---|---|
| `zephyr` (default) | CPU 3, Cortex-A55 | CPU 3, Cortex-A55 | |
| `zephyr-a78` | CPU 5, Cortex-A78 | CPU 7, Cortex-A78 | |
| `zephyr-smp` | CPU 2 and 3, Cortex-A55 | CPU 2 and 3, Cortex-A55 | |
| `zephyr-a78-smp` | CPU 4 and 5, Cortex-A78 | CPU 6 and 7, Cortex-A78 | |
| `zephyr-afe` | CPU 3, Cortex-A55 | CPU 3, Cortex-A55 | the AFE with the clocks it programs and its DMA memory, all shared with Linux, the eTDM pins, the audio SiP call, and the audio reset through its watchdog |
| `zephyr-afe-a78` | CPU 5, Cortex-A78 | CPU 7, Cortex-A78 | the AFE with the clocks it programs and its DMA memory, all shared with Linux, the eTDM pins, the audio SiP call, and the audio reset through its watchdog |
| `zephyr-afe-smp` | CPU 2 and 3, Cortex-A55 | CPU 2 and 3, Cortex-A55 | the AFE with the clocks it programs and its DMA memory, all shared with Linux, the eTDM pins, the audio SiP call, and the audio reset through its watchdog |
| `zephyr-afe-a78-smp` | CPU 4 and 5, Cortex-A78 | CPU 6 and 7, Cortex-A78 | the AFE with the clocks it programs and its DMA memory, all shared with Linux, the eTDM pins, the audio SiP call, and the audio reset through its watchdog |
| `zephyr-rpmsg` | CPU 3, Cortex-A55 | CPU 3, Cortex-A55 | an ivshmem device, the shared memory for `rpmsg` |

```bash
adb shell 'sh /root/genio-inmate.sh /root/zephyr.bin genio-510-evk-zephyr-a78.cell'
```

The same image runs on either core; the A78 cells differ from the A55 ones
only in the CPUs they grant. An image for a `-a78-smp` cell is the `smp`
variant with an overlay that enables the cpu nodes of the two A78s (MPIDR
`0x600` and `0x700` on both boards) instead of CPU 2 and 3. The overlay is
[`overlays/a78-smp.overlay`](../overlays/a78-smp.overlay):

```bash
west build -b mt8370_genio_510_evk/mt8188/a55/smp samples/system/memory_window \
  -- -DEXTRA_DTC_OVERLAY_FILE=$PWD/samples/overlays/a78-smp.overlay
adb shell 'sh /root/genio-inmate.sh /root/zephyr.bin genio-510-evk-zephyr-a78-smp.cell'
```

The audio samples need one of the AFE cells instead (see
[`audio/README.md`](../audio/README.md)).

Whichever core Zephyr gets, its clock stays with Linux. Linux's cpufreq, and
its thermal throttling, set one frequency for the whole A55 cluster and one for
the two A78 cores, from the load Linux sees, so Zephyr runs at whatever
frequency Linux picks for its cluster. Under the default `schedutil` governor
with Linux idle, that can be the lowest one: on a Genio 510, processing on
CPU 3 took about 35% longer than under `performance`. For timing-sensitive
samples, set the governor first:

```bash
adb shell 'for p in /sys/devices/system/cpu/cpufreq/policy*; do echo performance > $p/scaling_governor; done'
```

The SMP cells are for images built for the two-core variant, for example
`mt8370_genio_510_evk/mt8188/a55/smp`: the cell starts CPU 2, and Zephyr starts
CPU 3 itself. A single-core image runs in them too, on CPU 2 only. These two
SMP cells, with two Cortex-A55 cores each, come with
[MediaTek Jailhouse](https://github.com/mtk-jailhouse/jailhouse) `v26.1`, whose
hypervisor includes the commit "arm-common: gic-v3: Emulate the pending state
of SGIs": without it an SMP image can deadlock at start-up.

The reverse does not work: **an `smp` image needs an SMP cell**, and a cell with
too few cores fails in one of two ways, neither of which says what is wrong.
Measured on a Genio 700 with the `smp` image:

- In `-zephyr-a78`, which has CPU 7 only: **nothing on the console**, and
  `jailhouse cell list` says `running`.
- In `-zephyr`, which has CPU 3 only: the boot banner, then
  `Failed to boot secondary CPU core 1`, then a kernel panic. The cell still
  says `running`.

To check what state things are in:

```bash
adb shell 'jailhouse cell list'
```

`running` means the core is executing. `failed` usually means the image does not
fit the window the cell grants — see `system/memory_window`.

## Connectors

Three micro-USB sockets carry UART trace, each through its own USB-to-UART
bridge:

| Connector | UART | Whose |
|---|---|---|
| CN3200 | UART0 | Linux console |
| CN3201 | UART1 | **Zephyr's console** |
| CN3202 | UART2 | spare |

All of them enumerate as `/dev/ttyUSB*`. If you have more than one attached,
use `/dev/serial/by-id/` — the adapters have distinct serial numbers, and
guessing wrong looks exactly like a board that never booted.

Console settings: **115200 8N1**, no flow control.

## GPIO wiring

The inmate is granted exactly two pins of GPIO bank 1: **GPIO 38** (bank pin 6)
and **GPIO 40** (bank pin 8).

The board devicetree leaves every GPIO bank **disabled**, because which pins an
inmate gets is a property of the cell it runs under rather than of the board. An
application that wants them says so itself, in a devicetree overlay that enables
bank 1, selects the GPIO function for the two pins, and reserves the rest of the
bank so the driver refuses them. Copy
[`gpio/loopback/boards/`](../gpio/loopback/boards) — `gpio/loopback` checks that
refusal, so the overlay is proven rather than assumed.

Both come out on the 40-pin Raspberry Pi HAT header:

| SoC GPIO | Bank pin | Header pin |
|---|---|---|
| GPIO 38 | 6 | 22 |
| GPIO 40 | 8 | 18 |

**Use a wire, not a jumper block.** Header pins 18 and 22 are both on the
even-numbered row with **pin 20, a ground pin, between them**. A two-position
jumper cannot bridge them, and one fitted across 18-20 or 20-22 ties a usable
pin to ground.

## Audio (eTDM) wiring

The eTDM ports reach these pins:

| Port | Signals | Pins |
|---|---|---|
| eTDM_IN1 | MCK, BCK, LRCK, DI | 125, 126, 127, 128 |
| eTDM_IN2 | MCK, BCK, WS, D0 | 107, 108, 109, 110 |
| eTDM_OUT1 | MCK, BCK, WS, D0 | 4, 5, 6, 11 |
| eTDM_OUT2 | MCK, BCK, WS, D0 | 114, 115, 116, 117 |

A loopback joins an output port to an input port with wires — for example
eTDM_OUT1 to eTDM_IN1: pin 5 to 126, pin 6 to 127, pin 11 to 128.

Three things about audio that are not guessable:

- **The Audio Front End is off by default** and is enabled with the `mtk-afe`
  snippet: `west build -b <board> -S mtk-afe <app>`. The default image is
  deliberately left alone, because the ordinary cell grants none of the
  registers the AFE driver touches.
- **An AFE image needs a cell that grants the AFE.** Under the ordinary cell the
  inmate is stopped on its first register access.
- **The `audio` power domain is off on a stock boot**, and neither the cell nor
  the Zephyr driver can raise it. Ask Linux to hold it up first:

  ```bash
  adb shell 'echo on > /sys/devices/platform/soc/10b10000.afe/power/control'
  ```

  Without this every register write is silently dropped while every driver call
  still returns success — the driver looks fine and no audio moves.

## When there is no output at all

Silence is ambiguous: it is both a real failure signature and what a dead serial
capture looks like. Before concluding anything:

```bash
fuser /dev/ttyUSB0                 # is anything holding the port?
adb shell 'jailhouse cell list'    # running, or failed?
```

- `failed` — the image likely does not fit the granted window.
- `running` with no output — the console never came up: pin control, the
  infra-ao clock gate, or the UART driver. **Check the image against the cell
  first**: an `smp` image in a single-core cell can be silent in exactly this
  way (see above), and no driver is at fault.
- Nothing holding the port, or two things holding it — fix that first and
  re-run. Two readers each get a fraction of the bytes, which is
  indistinguishable from a dead console.
