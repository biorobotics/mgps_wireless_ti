/*
 * File summary:
 *   This header exposes the STS41A sensor structure and public functions used
 *   to initialize, read, and log STS41A temperature data.
 *
 * Related files:
 *   sensors/sts41a.c - Implements STS41A I2C measurement, CRC, conversion,
 *                      and logging logic.
 *   empty.c - Owns protocol initialization and calls STS41A APIs.
 */

#ifndef SENSORS_STS41A_H
#define SENSORS_STS41A_H

#include <stdint.h>

#include "sensor_filter.h"

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>
#include <stdbool.h>

#define STS41A_I2C_ADDR_A        0x44U
#define STS41A_I2C_ADDR_B        0x45U
#define STS41A_DEFAULT_I2C_ADDR  STS41A_I2C_ADDR_A
#define STS41A_LOG_BUFFER_SIZE   160U

#define STS41A_CONVERSION_WAIT_US 10000U

typedef enum
{
    STS41A_OK = 0,
    STS41A_CRC_ERROR,
    STS41A_I2C_ERROR,
    STS41A_INVALID_ARG,
    STS41A_UNINITIALIZED
} sts41a_state_t;

typedef struct
{
    uint8_t i2c_addr;

    double temperature_c;
    bool measurement_pending;

    sensor_filter_t temperature_filter;

    sts41a_state_t state;
    char log_buffer[STS41A_LOG_BUFFER_SIZE];
} sts41a_sensor_t;

/*
 * Function: sts41a_init
 * General role:
 *   Initializes an STS41A sensor object with protocol handles, address, and
 *   default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for STS41A communication.
 *   uart - Open UART handle used for STS41A logging.
 *   i2c_addr - 7-bit STS41A address; use STS41A_I2C_ADDR_A for AWLB parts
 *              and STS41A_I2C_ADDR_B for BWLB parts.
 *
 */
void sts41a_init(sts41a_sensor_t *sensor,
                 I2C_Handle i2c,
                 UART2_Handle uart,
                 uint8_t i2c_addr);

void sts41a_write(sts41a_sensor_t *sensor);

/*
 * Function: sts41a_read_calib
 * General role:
 *   Takes one high-precision STS41A measurement over I2C and updates the
 *   sensor object's latest value and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void sts41a_read_calib(sts41a_sensor_t *sensor);

/*
 * Function: sts41a_log
 * General role:
 *   Formats and prints the latest STS41A state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void sts41a_log(sts41a_sensor_t *sensor);

#endif
