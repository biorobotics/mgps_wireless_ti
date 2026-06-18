/*
 * File summary:
 *   This header describes the MS5803 sensor object and the public functions
 *   used by the rest of the firmware.
 *
 * What this module is responsible for:
 *   - talking to the MS5803 over I2C
 *   - storing the calibration data read from the sensor PROM
 *   - storing the latest converted pressure and temperature values
 *   - exposing simple init / sample / log functions
 *
 * Related files:
 *   sensors/ms5803.c - Contains the actual implementation.
 *   empty.c - Calls these functions from the main sensor loop.
 */

#ifndef SENSORS_MS5803_H
#define SENSORS_MS5803_H

#include <stdbool.h>
#include <stdint.h>

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#define MS5803_I2C_ADDR             0x76U
#define MS5803_LOG_BUFFER_SIZE      160U

#define MS5803_CONVERSION_WAIT_US   9100U // Keep for reference

#define MS5803_CAL_PROM_COEFFICIENT_COUNT            8U

typedef enum
{
    MS5803_UNINITIALIZED = 0,
    MS5803_OK,
    MS5803_CONFIG_FAILED,
    MS5803_I2C_ERROR,
    MS5803_INVALID_ARG
} ms5803_state_t;

/*
 * Structure: ms5803_sensor_t
 * General role:
 *   Holds everything this driver needs for one MS5803 sensor.
 *
 * Important fields:
 *   prom[]
 *     The PROM words read from the sensor. These are the factory calibration
 *     values used by the compensation math.
 *
 *   pressure_kpa / temperature_c
 *     The latest converted engineering values.
 *   state
 *     Tracks whether init succeeded and whether the last transaction completed
 *     cleanly. Normal sampling is blocked only before init or after init
 *     configuration failure.
 */
typedef struct
{
    uint16_t prom[MS5803_CAL_PROM_COEFFICIENT_COUNT];

    double pressure_kpa;
    double temperature_c;

    sensor_filter_t pressure_filter;
    sensor_filter_t temperature_filter;

    ms5803_state_t state;
    char log_buffer[MS5803_LOG_BUFFER_SIZE];
} ms5803_sensor_t;

/*
 * Function: ms5803_init
 * General role:
 *   Prepares one sensor object for use, resets the MS5803, and reads its PROM
 *   calibration data.
 *
 * Parameters:
 *   sensor - The sensor object to initialize.
 *   i2c - Open I2C handle used to talk to the MS5803.
 *   uart - Open UART handle used for later logging.
 *
 * Returns:
 *   None.
 */
void ms5803_init(ms5803_sensor_t *sensor, I2C_Handle i2c, UART2_Handle uart);

/*
 * Function: ms5803_write_read_calib
 * General role:
 *   Runs one full pressure/temperature conversion sequence, then converts
 *   both raw values into real units using the PROM calibration constants.
 *
 * Parameters:
 *   sensor - The sensor object to update.
 *
 * Returns:
 *   None.
 */
void ms5803_write_read_calib(ms5803_sensor_t *sensor);

/*
 * Function: ms5803_log
 * General role:
 *   Formats the latest measurement into human-readable text and sends it over
 *   UART.
 *
 * Parameters:
 *   sensor - The sensor object to log.
 *
 * Returns:
 *   None.
 */
void ms5803_log(ms5803_sensor_t *sensor);

#endif
