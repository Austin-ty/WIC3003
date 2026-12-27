# WIC3003 Capstone Firmware

Option 1 runs on an ST NUCLEO-L552ZE-Q with TrustZone disabled. Open
[MDK-ARM/WIC3003.uvprojx](MDK-ARM/WIC3003.uvprojx) in Keil µVision and build
the NUCLEO-L552ZE-Q target. The project uses Arm Compiler 6 and the
Keil.STM32L5xx_DFP 1.4.0 device pack. HAL and CMSIS headers are included with
their licenses so the project does not depend on an absolute STM32Cube path.

[WIC3003.ioc](WIC3003.ioc) records the shared configuration. The baseline
adapts the STM32CubeL5 v1.6.0
`ADC_SingleConversion_TriggerSW_IT` example to PA3 and removes the example's
DAC and BSP dependencies. The .ioc was adapted from the ST example alongside
the Keil project. Review diffs in a scratch directory before replacing the
working project with newly generated sources.

For member 1 wiring, the sensor API, and bench checks, see
[Sensor Acquisition and Digital Filtering](docs/sensor.md).

For current integration and hardware validation, see the [module interfaces](docs/fsm_and_interfaces.md) and [bench test plan](docs/integration_test_plan.md).
