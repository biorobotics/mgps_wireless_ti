/*
 * File summary:
 *   This header exposes the HTU20D sensor structure and public functions used
 *   to initialize, read, and log HTU20D data.
 *
 * Related files:
 *   sensors/htu20d.c - Implements HTU20D read and logging logic.
 *   empty.c - Owns protocol initialization and calls HTU20D APIs.
 */

#ifndef SENSORS_HTU20D_H
#define SENSORS_HTU20D_H

#include <stdint.h>

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#define HTU20D_I2C_ADDR                       0x40U
#define HTU20D_LOG_BUFFER_SIZE                160U

#define HTU20D_TEMP_CONVERSION_WAIT_US        50000U // for 14-bit resolution
#define HTU20D_HUMIDITY_CONVERSION_WAIT_US    16000U // for 12-bit resolution

typedef enum
{
    HTU20D_UNINITIALIZED = 0,
    HTU20D_OK,
    HTU20D_CRC_ERROR,
    HTU20D_I2C_ERROR,
    HTU20D_OPEN_CIRCUIT_STATE,
    HTU20D_SHORT_CIRCUIT_STATE,
    HTU20D_DATA_TYPE_MISMATCH,
    HTU20D_INVALID_ARG
} htu20d_state_t;

typedef struct
{
    double relative_humidity_percent;
    double temperature_c;
    double dew_point_c;

    sensor_filter_t relative_humidity_filter;
    sensor_filter_t temperature_filter;

    htu20d_state_t state;
    char log_buffer[HTU20D_LOG_BUFFER_SIZE];
} htu20d_sensor_t;

/*
 * Function: htu20d_init
 * General role:
 *   Initializes an HTU20D sensor object with protocol handles and default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for HTU20D communication.
 *   uart - Open UART handle used for HTU20D logging.
 *
 */
void htu20d_init(htu20d_sensor_t *sensor,
                 I2C_Handle i2c,
                 UART2_Handle uart);

/*
 * Function: htu20d_read_calib
 * General role:
 *   Reads one ready no-hold-master temperature measurement, triggers one blocking
 *   hold-master humidity measurement, then updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void htu20d_read_calib(htu20d_sensor_t *sensor);

/*
 * Function: htu20d_write_temp
 * General role:
 *   Sends the HTU20D command that starts temperature conversion for the 
 *   next cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void htu20d_write_temp(htu20d_sensor_t *sensor);

/*
 * Function: htu20d_log
 * General role:
 *   Formats and prints the latest HTU20D state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void htu20d_log(htu20d_sensor_t *sensor);

#endif
