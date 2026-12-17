# training_monitor

Live terminal charts for training logs. Each numeric field gets its own chart, and each chart scales to that field's own min and max, so a loss near `0.6` and a learning rate near `2e-4` both use the full height.

```
2026-12-03 12:23:39.992 epoch 1 step 1470 loss 0.675612 lr 0.0002463955 grad_norm 0.184274
```

Only lines that begin with a timestamp are read. Every numeric field on the line gets its own chart, except `epoch` and `step`, which are shown as text in the top header. The x axis counts accepted lines, starting at 1.

A field that already has a chart and is missing from a later line keeps that chart. The stroke breaks across the gap and the title reads `off` until the field returns.

![Screenshot](./Monitor-Screen.png)


## Build

```bash
./build.sh
```

The binary is `build/training_monitor`.

## Run

```bash
train 2>/dev/null | build/training_monitor
tail -f train.log | build/training_monitor
build/training_monitor --demo
```

`q` quits. `f` cycles between fitting the whole run and following the last 100, 1000, or 10000 samples, which keep their own scale. `--once` reads the log to EOF and prints a single frame.

The screen uses color and braille, so a UTF-8 terminal is required.
