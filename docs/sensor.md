# Sensor Acquisition and Digital Filtering

## Wiring and board setup

Disconnect USB before wiring the lab kit's 10 kΩ potentiometer.

| Potentiometer terminal | NUCLEO-L552ZE-Q header |
| --- | --- |
| Outer terminal | `3V3` (CN8 pin 7) |
| Wiper | `A0 / PA3` (CN9 pin 1) |
| Other outer terminal | `GND` (CN8 pin 11 or 13) |

Reconnect the board through its ST-LINK USB port. In Keil, select **Options for Target → Debug → ST-Link Debugger**, with **SWD** as the communication port. Under **Utilities → Settings → Flash Download**, use the STM32L5x 512 KB internal flash algorithm at `0x08000000`. Build, download, and start a debug session. Add `sensor_reading` to Watch and run the target. Pause execution to read a snapshot if live Watch updates are disabled.

## Firmware and interfaces

ADC1 samples the potentiometer on channel 8 in 12-bit, right-aligned, single-ended mode. Each software trigger starts one conversion. The sample time is 640.5 ADC cycles. The software calibrates the ADC at startup and starts conversions 100 ms apart using unsigned `HAL_GetTick()` subtraction. The ADC ISR transfers a raw code and completion time to the main loop. The main loop takes a short interrupt-protected snapshot, restores the previous interrupt mask, and performs filtering and scaling outside the critical section.

The 4-point FIR stores a rolling sum. Each sample replaces the oldest value, then the code computes `sum >> 2`. The first complete window arrives approximately 300 ms after the first trigger. Following a step input, four consecutive new samples fully replace the old window. At a nominal 3.3 V reference, one 12-bit input count corresponds to roughly 0.806 mV. The firmware rounds the filtered voltage to the nearest millivolt, then maps 0 mV to 0 ppm, 1000 mV to 150 ppm, and 2300 mV to 350 ppm. The second segment extends to the top of the input range. This is a mapping for the lab emulator.

`app_loop()` takes one `Sensor_GetReading()` snapshot per iteration. `sample_ms` identifies the conversion start, `raw_adc` and `filtered_adc` are codes on the 0–4095 scale, and `gas_millippm` is ppm multiplied by 1000. The FSM uses that precision in its threshold comparisons. The existing UART interface receives whole ppm. The `valid` flag is false during filter warm-up and after an ADC error or a conversion timeout of 10 ms. ADC faults latch until board reset.

`main.c` calls `app_init()` after ADC initialization and calls `app_loop()` from its `USER CODE` section. The application calls `Sensor_Init()` once and `Sensor_Update()` on each iteration. If CubeMX regenerates the Keil project, confirm `Src/sensor.c` is still listed in the target. The ADC completion and error callbacks in `sensor.c` own ADC1 events. If more ADC peripherals are added, dispatch them from these shared HAL callbacks by handle.

## Independent host tests

From the repository root, run `python test/sensor/run.py` in an x64 Native Tools Command Prompt for Visual Studio with 64-bit Python 3. On Linux, use `python3 test/sensor/run.py` with a C11 compiler (`cc`). Only the Python standard library is required.

The runner compiles `Src/sensor.c` with the HAL stubs in `test/sensor/` in a temporary directory. Each scenario starts a fresh process to reset static state. Keep the test header out of the Keil include path.

The seven scenarios cover normal sampling and scaling, calibration failure, conversion start failure, missing completion, completion exactly at 10 ms, the ADC error callback and tick wrap. The first also checks filter warm-up, interrupt mask restoration, a one-sample spike, both voltage breakpoints, the full-scale input and a timeout after a valid reading. A successful run ends with `7 sensor scenarios passed.` These tests simulate ADC events. Use the bench checks below for wiring and physical measurements.

## Bench checks and report evidence

| Check | Expected result |
| --- | --- |
| Rotate the potentiometer through its travel | Raw ADC approaches 0 and 4095 at the two ends |
| Compare `sample_ms` across successive updates | About 100 ms per sample |
| Apply a step and log raw and filtered codes | Filtered code moves across four samples |
| Set the wiper near 1.00 V and 2.30 V | Filtered gas reading is near 150 and 350 ppm |
| Watch `s_state` and lower the wiper voltage below 0.80 V from WARNING | FSM returns to NORMAL below 120 ppm |

Record actual voltages, raw and filtered codes, and timestamps in the report after testing. For the viva, be ready to change `SAMPLE_PERIOD_MS` and explain the rolling sum, four-sample warm-up, and the ISR-to-superloop handoff.
