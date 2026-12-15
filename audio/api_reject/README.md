# Argument rejection

Walks the guards on `mt8188_afe_configure()` and `mt8188_afe_set_buf()` and
checks each one returns what it promises: out-of-range and undriven memory
interfaces, a null configuration, zero and oversized channel counts, a word size
the block cannot carry, a rate with no timing value, and buffers that are zero
sized, mis-sized, unaligned, or run past the end of the address space.

These are worth holding still because of what sits behind them. Several eTDM
register fields are written as a count less one, so a zero channel count
underflows into an all-ones field and the block accepts it — leaving a stream
running at a width nothing asked for. The buffer registers steer a bus master
with no address translation in front of it, so a zero size puts the end below
the base and an unaligned address puts the wrap point mid-sample. The hardware
reports none of it.

Streams are started for a moment on DL11 and DL8, on buffers of zeros and
with no route, so no wires are needed.

## Run it

```bash
west build -b mt8370_genio_510_evk/mt8188/a55 -S mtk-afe samples/audio/api_reject
adb push build/zephyr/zephyr.bin /root/zephyr.bin
adb shell 'echo on > /sys/devices/platform/soc/10b10000.afe/power/control'
adb shell 'sh /root/genio-inmate.sh /root/zephyr.bin genio-510-evk-zephyr-afe.cell'
```

See [the group README](../README.md) for why each of those steps is needed.

## Expected

```
  configure()
    valid, as a control                ok    got 0        wanted 0
    memory interface out of range      ok    got -EINVAL  wanted -EINVAL
    memory interface not driven        ok    got -ENOTSUP wanted -ENOTSUP
    ...
  set_buf()
    valid, as a control                ok    got 0        wanted 0
    zero size                          ok    got -EINVAL  wanted -EINVAL
    ...

PASS -- 53 of 53 checks
```

The two checks on blocks, "size not a whole number of blocks" and "base not at
a block", hold for a driver that takes whole 64-byte blocks only. The audio
engine moves memory in 64-byte blocks and finishes the block that holds the
buffer's end before it wraps. The driver of MediaTek Zephyr `v26.1` takes any
multiple of 16 bytes, so with it they fail.

Ten checks in all hold only for a driver after `v26.1`: the two on blocks;
the two rates in the timing table that the driver does not run, 12000 Hz and
7350 Hz, and 32000 Hz at 16 channels, which it now refuses with `-ENOTSUP`;
`configure()` and `set_buf()` on a running interface, which it now refuses
with `-EBUSY`; two calls that would put a second stream on an eTDM port,
`configure()` of DL8 while DL11 runs at 32 channels and a start of DL11 while
DL8 runs, which it now refuses with `-EBUSY`; and a start after a
`configure()` that failed part-way, which it now refuses with `-EPERM`. With
the driver of `v26.1` those ten fail, and the run ends
`FAIL -- 43 of 53 checks`.

Each function is also called once with **valid** arguments. That matters: a
guard that has started rejecting everything would otherwise read as a clean
pass.

Safe to run immediately after a sample that stopped its streams: the streams
it starts are its own, on DL11 and DL8, and it stops them before it ends.
