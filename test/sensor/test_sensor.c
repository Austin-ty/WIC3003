
#include "sensor.h"
#include "stm32l5xx_hal.h"

/* Keep the first failed line, including checks inside the HAL stubs. */
static int failure;
#define CHECK(condition) do { if (!(condition) && !failure) failure = __LINE__; } while (0)
ADC_HandleTypeDef hadc1;
static uint32_t calibrations, calls, tick, value, mask;
static HAL_StatusTypeDef cal, start;

HAL_StatusTypeDef HAL_ADCEx_Calibration_Start(ADC_HandleTypeDef *handle, uint32_t mode)
{
  CHECK(handle == &hadc1 && mode == ADC_SINGLE_ENDED);
  ++calibrations;
  return cal;
}

HAL_StatusTypeDef HAL_ADC_Start_IT(ADC_HandleTypeDef *handle)
{
  CHECK(handle == &hadc1);
  ++calls;
  return start;
}

uint32_t HAL_ADC_GetValue(ADC_HandleTypeDef *handle)
{
  CHECK(handle == &hadc1);
  return value;
}

uint32_t HAL_GetTick(void) { return tick; }
uint32_t __get_PRIMASK(void) { return mask; }
void __disable_irq(void) { mask = 1U; }
void __set_PRIMASK(uint32_t previous) { mask = previous; }

static SensorReading feed(uint32_t sample_time, uint16_t code)
{
  tick = sample_time;
  Sensor_Update(tick);
  CHECK(calls > 0);
  ++tick;
  value = code;
  HAL_ADC_ConvCpltCallback(&hadc1);
  Sensor_Update(tick);
  return Sensor_GetReading();
}

static void check_window(uint32_t time, uint16_t code, uint16_t mv, uint32_t millippm)
{
  SensorReading x;
  for (unsigned i = 0; i < 4; ++i)
    x = feed(time + i * 100U, code);
  CHECK(x.valid && x.raw_adc == code && x.filtered_adc == code);
  CHECK(x.millivolts == mv && x.gas_millippm == millippm);
}

static void check_sampling(void)
{
  CHECK(calls == 1);
  CHECK(!feed(0, 1000).valid);
  Sensor_Update(99);
  CHECK(calls == 1);
  CHECK(!feed(100, 1200).valid);
  mask = 1;
  CHECK(!feed(200, 1400).valid);
  CHECK(mask == 1);
  mask = 0;
  SensorReading x = feed(300, 1600);
  CHECK(x.valid && x.filtered_adc == 1300 && x.raw_adc == 1600 && x.sample_ms == 300);
  x = feed(400, 1800);
  CHECK(x.valid && x.filtered_adc == 1500 && x.sample_ms == 400);
  CHECK(calls == 5 && mask == 0);

  check_window(500, 1241, 1000, 150000);
  CHECK(feed(900, 1281).filtered_adc == 1251); /* +40 counts for one sample */
  check_window(1000, 2854, 2300, 350000);
  check_window(1400, 2855, 2301, 350154);
  check_window(1800, 993, 800, 120000);
  check_window(2200, 3519, 2836, 432462);
  check_window(2600, 0, 0, 0);
  check_window(3000, 4095, 3300, 503846);

  Sensor_Update(3400);
  Sensor_Update(3409);
  CHECK(Sensor_GetReading().valid);
  Sensor_Update(3410);
  CHECK(!Sensor_GetReading().valid);
}

static void check_wrap(void)
{
  CHECK(!feed(tick, 1241).valid);
  Sensor_Update(68);
  CHECK(calls == 1);
  CHECK(!feed(69, 1241).valid);
  CHECK(!feed(169, 1241).valid);
  SensorReading x = feed(269, 1241);
  CHECK(x.valid && x.sample_ms == 269 && x.gas_millippm == 150000);
}

/* Run once per process, just like Sensor_Init on a cold boot. */
#ifdef _WIN32
__declspec(dllexport)
#endif
int run_case(int scenario)
{
  if (scenario == 1) cal = HAL_ERROR;
  if (scenario == 2) start = HAL_ERROR;
  if (scenario == 6) tick = UINT32_MAX - 30U;
  Sensor_Init();
  CHECK(calibrations == 1 && !Sensor_GetReading().valid);
  CHECK(calls == (scenario == 1 ? 0U : 1U));

  switch (scenario)
  {
    case 0:
      check_sampling();
      return failure;
    case 1: /* Calibration failed. */
    case 2: /* First conversion failed to start. */
      break;
    case 3:
      Sensor_Update(9);
      Sensor_Update(10);
      break;
    case 4:
      tick = 10;
      HAL_ADC_ConvCpltCallback(&hadc1);
      Sensor_Update(tick);
      break;
    case 5:
      HAL_ADC_ErrorCallback(&hadc1);
      Sensor_Update(1);
      break;
    case 6:
      check_wrap();
      return failure;
    default:
      return -1;
  }

  /* A latched fault must ignore late callbacks and prevent new conversions. */
  tick = 101;
  HAL_ADC_ConvCpltCallback(&hadc1);
  Sensor_Update(tick);
  Sensor_Update(1000);
  CHECK(!Sensor_GetReading().valid);
  CHECK(calls == (scenario == 1 ? 0U : 1U));
  return failure;
}
