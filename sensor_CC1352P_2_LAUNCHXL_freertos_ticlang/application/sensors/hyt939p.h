/*
 * File summary:
 *   This header exposes the HYT939P sensor structure and public functions used
 *   to initialize, read, write, and log HYT939P data.
 *
 * Related files:
 *   sensors/hyt939p.c - Implements HYT939P read/write, config, and logging logic.
 *   empty.c - Owns protocol initialization and calls HYT939P APIs.
 */

#ifndef SENSORS_HYT939P_H
#define SENSORS_HYT939P_H

#include <stdint.h>

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#include "sensor_filter.h"

#define HYT939P_DEFAULT_I2C_ADDR    0x28U
#define HYT939P_LOG_BUFFER_SIZE     160U

#define HYT939P_CONVERSION_WAIT_US  100000U // Keep for reference

typedef enum
{
    HYT939P_OK = 0,
    HYT939P_STALE = 1,
    HYT939P_CONFIG = 2,
    HYT939P_FAULT = 3,
    HYT939P_CONFIG_FAILED,
    HYT939P_I2C_ERROR,
    HYT939P_INVALID_ARG,
    HYT939P_UNINITIALIZED
} hyt939p_state_t;

typedef struct
{
    uint8_t i2c_addr;

    double relative_humidity_percent;
    double temperature_c;
    double dew_point_c;

    sensor_filter_t relative_humidity_filter;
    sensor_filter_t temperature_filter;

    hyt939p_state_t state;
    char log_buffer[HYT939P_LOG_BUFFER_SIZE];
} hyt939p_sensor_t;

/*
 * Function: hyt939p_init
 * General role:
 *   Initializes an HYT939P sensor object with protocol handles and default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for HYT939P communication.
 *   uart - Open UART handle used for HYT939P logging.
 *   i2c_addr - Current 7-bit I2C address of the HYT939P.
 *
 */
void hyt939p_init(hyt939p_sensor_t *sensor,
                  I2C_Handle i2c,
                  UART2_Handle uart,
                  uint8_t i2c_addr);

/*
 * Function: hyt939p_read_calib
 * General role:
 *   Reads one HYT939P sample over I2C and updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void hyt939p_read_calib(hyt939p_sensor_t *sensor);

/*
 * Function: hyt939p_write
 * General role:
 *   Triggers one HYT939P measurement request for the next sample cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void hyt939p_write(hyt939p_sensor_t *sensor);

/*
 * Function: hyt939p_log
 * General role:
 *   Formats and prints the latest HYT939P state using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void hyt939p_log(hyt939p_sensor_t *sensor);

/*
 * Function: hyt939p_change_i2c_address
 * General role:
 *   Changes the HYT939P I2C address once using the config sequence.
 *
 * Important:
 *   Caller must power-cycle or reset the HYT sensor immediately before calling
 *   this function, because the config start command must be sent within 10 ms after power-on.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   new_i2c_addr - New 7-bit I2C address to write into EEPROM bits [6:0].
 *
 */
void hyt939p_change_i2c_address(hyt939p_sensor_t *sensor, uint8_t new_i2c_addr);

#endif
