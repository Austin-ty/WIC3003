#include "sensor.h"
#include "stm32l5xx_hal.h"

#define SAMPLE_PERIOD_MS 100U
#define CONVERSION_TIMEOUT_MS 10U
#define FILTER_SAMPLE_COUNT 4U
#define ADC_FULL_SCALE 4095U
#define ADC_REFERENCE_MV 3300U

extern ADC_HandleTypeDef hadc1;

typedef enum
{
  SENSOR_IDLE,
  SENSOR_CONVERTING,
  SENSOR_FAILED
} SensorState;

typedef enum
{
  ADC_PENDING,
  ADC_COMPLETE,
  ADC_FAILED
} AdcResult;

static SensorState state;
static uint32_t last_start_ms;
static uint16_t samples[FILTER_SAMPLE_COUNT];
static uint32_t sum;
static uint8_t sample_index;
static uint8_t sample_count;

/* Keil Watch can inspect this snapshot. The superloop is its only writer. */
static volatile SensorReading sensor_reading;

/* The ADC interrupt publishes a result; the superloop consumes it. */
static volatile AdcResult adc_result;
static volatile uint16_t adc_raw;
static volatile uint32_t adc_completed_ms;

static void StoreSample(uint16_t raw)
{
  sensor_reading.sample_ms = last_start_ms;
  sensor_reading.raw_adc = raw;

  sum -= samples[sample_index];
  samples[sample_index] = raw;
  sum += raw;
  sample_index = (sample_index + 1U) & (FILTER_SAMPLE_COUNT - 1U);
  if (sample_count < FILTER_SAMPLE_COUNT)
  {
    ++sample_count;
    if (sample_count < FILTER_SAMPLE_COUNT)
    {
      return;
    }
  }

  uint16_t average = (uint16_t)(sum >> 2U);
  uint32_t mv = (average * ADC_REFERENCE_MV + ADC_FULL_SCALE / 2U) / ADC_FULL_SCALE;
  /* Match the two assignment thresholds using piecewise linear interpolation. */
  uint32_t millippm = mv <= 1000U
    ? mv * 150U
    : 150000U + ((mv - 1000U) * 200000U + 650U) / 1300U;

  sensor_reading.filtered_adc = average;
  sensor_reading.millivolts = (uint16_t)mv;
  sensor_reading.gas_millippm = millippm;
  sensor_reading.valid = true;
}

static void MarkFailed(void)
{
  sensor_reading.valid = false;
  state = SENSOR_FAILED;
}

static void StartConversion(uint32_t now_ms)
{
  last_start_ms = now_ms;
  adc_result = ADC_PENDING;
  state = SENSOR_CONVERTING;
  if (HAL_ADC_Start_IT(&hadc1) != HAL_OK)
  {
    MarkFailed();
  }
}

void Sensor_Init(void)
{
  if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_SINGLE_ENDED) != HAL_OK)
  {
    MarkFailed();
    return;
  }

  /* HAL enables the ADC on the first start, before entering the superloop. */
  StartConversion(HAL_GetTick());
}

void Sensor_Update(uint32_t now_ms)
{
  if (state == SENSOR_CONVERTING)
  {
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    AdcResult result = adc_result;
    uint16_t raw = adc_raw;
    uint32_t completed_ms = adc_completed_ms;
    __set_PRIMASK(primask);

    if (result == ADC_COMPLETE)
    {
      if (completed_ms - last_start_ms >= CONVERSION_TIMEOUT_MS)
      {
        MarkFailed();
        return;
      }
      StoreSample(raw);
      state = SENSOR_IDLE;
    }
    else if (result == ADC_FAILED ||
             now_ms - last_start_ms >= CONVERSION_TIMEOUT_MS)
    {
      MarkFailed();
      return;
    }
  }

  if (state == SENSOR_IDLE && now_ms - last_start_ms >= SAMPLE_PERIOD_MS)
  {
    StartConversion(now_ms);
  }
}

SensorReading Sensor_GetReading(void)
{
  return sensor_reading;
}

void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc == &hadc1 && adc_result == ADC_PENDING)
  {
    adc_raw = (uint16_t)HAL_ADC_GetValue(hadc);
    adc_completed_ms = HAL_GetTick();
    adc_result = ADC_COMPLETE;
  }
}

void HAL_ADC_ErrorCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc == &hadc1)
  {
    adc_result = ADC_FAILED;
  }
}
