/*
 * File summary:
 *   This header exposes the TMP117 sensor structure and public functions used
 *   to initialize, read, and log TMP117 data.
 *
 * Related files:
 *   sensors/tmp117.c - Implements TMP117 register configuration, read, and
 *                      logging logic.
 *   empty.c - Owns protocol initialization and calls TMP117 APIs.
 */

#ifndef SENSORS_TMP117_H
#define SENSORS_TMP117_H

#include <stdint.h>

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#define TMP117_I2C_ADDR           0x49U
#define TMP117_LOG_BUFFER_SIZE    160U

#define TMP117_CONVERSION_WAIT_US 125000U // Keep for reference

typedef enum
{
    TMP117_OK = 0,
    TMP117_EEPROM_BUSY = 1,
    TMP117_DATA_READY = 2,
    TMP117_FAULT = 3,
    TMP117_CONFIG_FAILED,
    TMP117_I2C_ERROR,
    TMP117_INVALID_ARG,
    TMP117_UNINITIALIZED
} tmp117_state_t;

typedef struct
{
    double temperature_c;

    sensor_filter_t temperature_filter;

    tmp117_state_t state;
    char log_buffer[TMP117_LOG_BUFFER_SIZE];
} tmp117_sensor_t;

/*
 * Function: tmp117_init
 * General role:
 *   Initializes a TMP117 sensor object with protocol handles and default
 *   configured state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for TMP117 communication.
 *   uart - Open UART handle used for TMP117 logging.
 *
 */
void tmp117_init(tmp117_sensor_t *sensor,
                 I2C_Handle i2c,
                 UART2_Handle uart);

/*
 * Function: tmp117_read_calib
 * General role:
 *   Reads one TMP117 sample over I2C and updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void tmp117_read_calib(tmp117_sensor_t *sensor);

/*
 * Function: tmp117_log
 * General role:
 *   Formats and prints the latest TMP117 state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void tmp117_log(tmp117_sensor_t *sensor);

#endif
