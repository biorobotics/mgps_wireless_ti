/*
 * File summary:
 *   This header exposes the ABP2 sensor structure and public functions used
 *   to initialize, read, and log ABP2 data.
 *
 * Related files:
 *   sensors/abp2.c - Implements ABP2 write/read and logging logic.
 *   empty.c - Owns protocol initialization and calls ABP2 interface/log APIs.
 */

#ifndef SENSORS_ABP2_H
#define SENSORS_ABP2_H

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#define ABP2_I2C_ADDR                       0x28U
#define ABP2_LOG_BUFFER_SIZE                448U

#define ABP2_CONVERSION_WAIT_US             6000U // Keep for reference

typedef enum
{
    ABP2_UNINITIALIZED = 0,
    ABP2_OK,
    ABP2_BUSY,
    ABP2_MEMORY_ERROR,
    ABP2_MATH_SATURATION,
    ABP2_I2C_ERROR,
    ABP2_INVALID_ARG
} abp2_state_t;

typedef struct
{
    double pressure_pa;
    double temperature_c;
    double pressure_percent;
    double flow_slpm;

    sensor_filter_t differential_pressure_filter;
    sensor_filter_t temperature_filter;
    sensor_filter_t pressure_percent_filter;

    abp2_state_t state;
    char log_buffer[ABP2_LOG_BUFFER_SIZE];
} abp2_sensor_t;

/*
 * Function: abp2_init
 * General role:
 *   Initializes an ABP2 sensor object with protocol handles and default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for ABP2 communication.
 *   uart - Open UART handle used for ABP2 logging.
 *
 */
void abp2_init(abp2_sensor_t *sensor, I2C_Handle i2c, UART2_Handle uart);

/*
 * Function: abp2_read_calib
 * General role:
 *   Reads and parses the ABP2 sample started in the previous cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void abp2_read_calib(abp2_sensor_t *sensor);

/*
 * Function: abp2_write
 * General role:
 *   Sends the ABP2 command that starts conversion for the next cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void abp2_write(abp2_sensor_t *sensor);

/*
 * Function: abp2_log
 * General role:
 *   Formats and prints the latest ABP2 state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void abp2_log(abp2_sensor_t *sensor);

#endif
