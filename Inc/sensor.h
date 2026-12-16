#ifndef WIC3003_SENSOR_H
#define WIC3003_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

typedef struct
{
  bool valid;
  uint32_t sample_ms;
  uint16_t raw_adc;
  uint16_t filtered_adc;
  uint16_t millivolts;
  uint32_t gas_millippm;
} SensorReading;

/* Call once after MX_ADC1_Init(). Call Update and GetReading from the superloop. */
void Sensor_Init(void);
void Sensor_Update(uint32_t now_ms);
SensorReading Sensor_GetReading(void);

#endif
