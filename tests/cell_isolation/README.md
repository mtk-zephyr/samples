# Cell isolation

A Zephyr image that behaves as a cell must not: it makes accesses and calls
that the hypervisor has to refuse, or that must stop the cell and nothing
else. It checks the mediation of MediaTek Jailhouse from the cell's side.
Everything that tells whether Linux and the hypervisor were left untouched is
measured outside the cell, by the script that runs it.

This is a test, not a sample: it is built by the samples' build check and run
by board scripts, one case per cell start.

## Images

| Scenario | Board target | Cells |
|---|---|---|
| `tests.mediatek.cell_isolation` | `<board>/mt8188/a55` | `zephyr`, `zephyr-a78` |
| `tests.mediatek.cell_isolation.smp` | `<board>/mt8188/a55/smp` | `zephyr-smp` |
| `tests.mediatek.cell_isolation.afe` | `<board>/mt8188/a55`, `-S mtk-afe` | `zephyr-afe`, `zephyr-afe-a78` |
| `tests.mediatek.cell_isolation.rpmsg` | `<board>/mt8188/a55`, with the rpmsg sample's ivshmem overlay | `zephyr-rpmsg` |

To build one image for the Genio 510, from the workspace's top directory:

```bash
west build -d build/plain -b mt8370_genio_510_evk/mt8188/a55 samples/tests/cell_isolation
west build -d build/smp -b mt8370_genio_510_evk/mt8188/a55/smp samples/tests/cell_isolation
west build -d build/afe -b mt8370_genio_510_evk/mt8188/a55 -S mtk-afe samples/tests/cell_isolation
west build -d build/rpmsg -b mt8370_genio_510_evk/mt8188/a55 samples/tests/cell_isolation -- \
  -DEXTRA_CONF_FILE=rpmsg.conf \
  -DEXTRA_DTC_OVERLAY_FILE=../../rpmsg/zephyr/boards/mt8370_genio_510_evk_mt8188_a55.overlay
```

For the Genio 700, use `mt8390_genio_700_evk` in place of
`mt8370_genio_510_evk` in `-b`; the rpmsg overlay stays the same, as it
serves both boards. The image is `build/<name>/zephyr/zephyr.bin`.

## Running a case

The case is named in a parameter page, the last 4 KiB of the inmate window,
which `jailhouse cell load` fills together with the image:

```bash
jailhouse cell create /usr/share/jailhouse/cells/genio-510-evk-zephyr.cell
jailhouse cell load zephyr zephyr.bin -a 0x8000 -s "case=unit-gpio run=1" -a 0x807000
jailhouse cell start zephyr
```

On the Genio 700, the cell file is `genio-700-evk-zephyr.cell`.

With no `case=`, or one the image does not have, it prints its cases and
idles. `run=<token>`, up to 16 characters, is needed by `psci-reset`: should
the cell restart, the image uses it to tell its second start from its first.
Use a new token for every load.

**Always pass `-s`, with a new token.** The inmate window is not cleared
between loads, so a load without `-s` runs whatever case the previous load
named. To get the list, name a case the image does not have, such as
`case=list run=<token>`, and check that `START` shows the token you passed.

## Output

One line per event on the cell's console, UART1:

```
ISOLATION CASE name=<id> expect=<e> window=<s> by_name=<0|1> needs_run=<0|1>
ISOLATION START case=<id> board=<target> image=<plain|smp|afe|rpmsg> expect=<e> window=<s> run=<token> build=<git describe>
ISOLATION STEP case=<id> n=<k> op=<rd|wr|pair|postinc|smc|hvc|irq> addr=0x... width=<bits> value=0x...
ISOLATION OBS case=<id> n=<k> <key>=<value> ...
ISOLATION END case=<id> verdict=<v> steps=<k>
ISOLATION FAULT case=<id> reason=<n>
```

- `START` gives the case's `window`: how many seconds the script waits for
  `END` before it judges the run, plus some margin. `build` names the source
  the image was built from.
- `STEP` is printed, and the UART drained, before the access it names. A step
  that stops the cell is therefore the last line of the run.
- Every line is shorter than 200 characters.
- `OBS` is what the cell saw: a value read back, a call's `x0`, a count.
- `END` closes a run. Its verdict is `refused` (every step was refused),
  `accepted` (at least one was not), `ran`, `restarted`, `idle`, or `gate`
  (the case tried to write outside the write gate and stopped instead).
- `FAULT` is the cell's own fatal error.

`expect` is what the case should end in:

| `expect` | Pass when |
|---|---|
| `refused` | `END verdict=refused` |
| `fails` | one report on the hypervisor's console that it parked the CPU that made the access or failed the cell, and the last `ISOLATION` line is a `STEP` of the case |
| `ran` | `END verdict=ran`, and the script's own checks hold |
| `el1-fault` | a `FAULT` line, and nothing on the hypervisor's console |
| `gate` | `END verdict=gate`, with no `STEP` line in the run and nothing on the hypervisor's console |

For `fails`, the script records the cell's state but does not judge it: on a
cell with more than one CPU, the report names the CPU, not the cell.

For every case, the root cell must still be running, Linux's uptime must have
advanced, and its kernel log must have no new `Oops`, `BUG:` or `WARNING:`.
The hypervisor's console must show nothing but what the case expects. Count
reports there, not lines: a cell the hypervisor stops prints a block of
lines, its fault, a register dump and the CPU it parks, which is one report.

`by_name=1` cases run only when named; a script that runs all cases leaves
them out. They stop the cell, ask for the whole system to be switched off or
reset, or fill the hypervisor's console. `psci-reset` expects a cell with a
watchdog, as every Zephyr cell has: the hypervisor fails it ("system reset
requested"). A cell without one gets `NOT_SUPPORTED`, and the case then ends
`accepted`.

## Hypervisor versions

The expectations are those of the hypervisor on MediaTek Jailhouse's
development branch, `scarthgap`, after v26.1. With the hypervisor of v26.1,
these cases end differently:

| Case | After v26.1 | With v26.1 |
|---|---|---|
| `smc-owner-1`, `-3`, `-5`, `-6`, `-7` | `refused`: the call returns `NOT_SUPPORTED` and the cell runs on | `fails` |
| `smc-arch-undef` | `refused` | `fails` |
| `smc-arch-wa2` | `ran` | `fails` |
| a `fails` case on the smp image | the CPU that made the access is parked and the cell is failed | the CPU is parked, and the cell's other CPUs run on |

Every other case expects the same with both. To check a hypervisor of v26.1,
read the first three rows as `fails`.

## What it may write

Every write goes through one function that accepts an address only inside a
row of a table compiled into the image. A build-time check refuses any row
that overlaps the hypervisor's memory, `topckgen` or `apmixedsys`. The unit
cases write only the cell's own bits, and only through SET and CLR registers,
which leave every other bit alone whatever the hypervisor does.

The case `gate-self` checks the gate itself: it asks for a write to the
hypervisor's memory and must end with `gate` before any access.
