# training_monitor

Live terminal charts for training logs. Each numeric field gets its own chart, and each chart scales to that field's own min and max, so a loss near `0.6` and a learning rate near `2e-4` both use the full height.

```
2026-12-03 12:23:39.992 step 1470 loss 0.675612 lr 0.0002463955 grad_norm 0.184274
```

`step` is the shared x axis, and it is also drawn. Every other number on the line gets its own chart. A timestamp is optional when the rest of the line is only `name value` pairs. Other log lines are skipped.

`recon` may be missing on some lines. Its chart stays up, breaks across the steps that omit it, and reads `off` until the field comes back.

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

`q` quits. `f` switches between the whole run and a recent window that keeps its own scale. `--once` reads the log to EOF and prints a single frame.

The screen uses color and braille, so a UTF-8 terminal is required.
