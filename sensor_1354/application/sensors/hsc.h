/*
 * File summary:
 *   This header exposes the HSC sensor structure and public functions used to
 *   initialize, read, and log HSC data.
 *
 * Related files:
 *   sensors/hsc.c - Implements the HSC sensor read/log logic.
 *   empty.c - Owns protocol initialization and calls HSC read/log APIs.
 */

#ifndef SENSORS_HSC_H
#define SENSORS_HSC_H

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#include "sensor_filter.h"

#define HSC_I2C_ADDR              0x48U
#define HSC_LOG_BUFFER_SIZE       160U

typedef enum
{
    HSC_OK = 0,
    HSC_CONFIG = 1,
    HSC_STALE = 2,
    HSC_DIAGNOSTIC = 3,
    HSC_I2C_ERROR,
    HSC_INVALID_ARG,
    HSC_UNINITIALIZED
} hsc_state_t;

typedef struct
{
    double pressure_pa;
    double temperature_c;

    sensor_filter_t pressure_filter;
    sensor_filter_t temperature_filter;

    hsc_state_t state;
    char log_buffer[HSC_LOG_BUFFER_SIZE];
} hsc_sensor_t;

/*
 * Function: hsc_init
 * General role:
 *   Initializes an HSC sensor object with protocol handles and default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for HSC communication.
 *   uart - Open UART handle used for HSC logging.
 *
 */
void hsc_init(hsc_sensor_t *sensor, I2C_Handle i2c, UART2_Handle uart);

/*
 * Function: hsc_read_calib
 * General role:
 *   Reads one HSC sample over I2C and updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void hsc_read_calib(hsc_sensor_t *sensor);

/*
 * Function: hsc_log
 * General role:
 *   Formats and prints the latest HSC state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void hsc_log(hsc_sensor_t *sensor);

#endif
