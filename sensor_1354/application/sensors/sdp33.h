/*
 * File summary:
 *   This header exposes the SDP33 sensor structure and public functions used
 *   to initialize, read, and log SDP33 data.
 *
 * Related files:
 *   sensors/sdp33.c - Implements the SDP33 continuous-measurement driver.
 *   empty.c - Owns protocol initialization and calls SDP33 APIs.
 */

#ifndef SENSORS_SDP33_H
#define SENSORS_SDP33_H

#include <stdint.h>

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#define SDP33_I2C_ADDR            0x23U
#define SDP33_LOG_BUFFER_SIZE     160U

typedef enum
{
    SDP33_UNINITIALIZED = 0,
    SDP33_OK,
    SDP33_CONFIG_FAILED,
    SDP33_CRC_ERROR,
    SDP33_I2C_ERROR,
    SDP33_INVALID_ARG
} sdp33_state_t;

typedef struct
{
    double differential_pressure_pa;
    double temperature_c;

    sensor_filter_t differential_pressure_filter;
    sensor_filter_t temperature_filter;

    sdp33_state_t state;
    char log_buffer[SDP33_LOG_BUFFER_SIZE];
} sdp33_sensor_t;

/*
 * Function: sdp33_init
 * General role:
 *   Initializes an SDP33 sensor object, verifies basic identity, and starts
 *   continuous differential-pressure measurement with smart averaging.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for SDP33 communication.
 *   uart - Open UART handle used for SDP33 logging.
 *
 */
void sdp33_init(sdp33_sensor_t *sensor, I2C_Handle i2c, UART2_Handle uart);

/*
 * Function: sdp33_read_calib
 * General role:
 *   Reads the latest continuous-mode SDP33 sample and updates the sensor
 *   object's engineering values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void sdp33_read_calib(sdp33_sensor_t *sensor);

/*
 * Function: sdp33_log
 * General role:
 *   Formats and prints the latest SDP33 state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void sdp33_log(sdp33_sensor_t *sensor);

#endif
