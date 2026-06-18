/*
 * File summary:
 *   This header exposes the BME690 sensor structure and public functions used
 *   to initialize, trigger, read, and log BME690 data.
 *
 * Related files:
 *   sensors/bme690.c - Implements BME690 forced-mode configuration and readout.
 *   empty.c - Owns protocol initialization and calls BME690 APIs.
 */

#ifndef SENSORS_BME690_H
#define SENSORS_BME690_H

#include <stdint.h>

#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>

#include "sensor_filter.h"

#define BME690_I2C_ADDR             0x76U
#define BME690_LOG_BUFFER_SIZE      224U

typedef enum
{
    BME690_OK = 0,
    BME690_NO_NEW_DATA,
    BME690_MEASURING,
    BME690_GAS_INVALID,
    BME690_HEATER_UNSTABLE,
    BME690_CONFIG_FAILED,
    BME690_I2C_ERROR,
    BME690_INVALID_ARG,
    BME690_UNINITIALIZED
} bme690_state_t;

typedef struct
{
    double pressure_kpa;
    double temperature_c;
    double relative_humidity_percent;
    double gas_resistance_ohms;

    sensor_filter_t pressure_filter;
    sensor_filter_t temperature_filter;
    sensor_filter_t relative_humidity_filter;
    sensor_filter_t gas_resistance_filter;

    uint16_t temperature_cal_1;
    int16_t temperature_cal_2;
    int8_t temperature_cal_3;

    uint16_t pressure_cal_1;
    int16_t pressure_cal_2;
    int8_t pressure_cal_3;
    int8_t pressure_cal_4;
    uint16_t pressure_cal_5;
    uint16_t pressure_cal_6;
    int8_t pressure_cal_7;
    int8_t pressure_cal_8;
    int16_t pressure_cal_9;
    int8_t pressure_cal_10;
    int8_t pressure_cal_11;

    uint16_t humidity_cal_1;
    uint8_t humidity_cal_2;
    int8_t humidity_cal_3;
    int8_t humidity_cal_4;
    uint16_t humidity_cal_5;
    uint8_t humidity_cal_6;

    int8_t gas_cal_1;
    int16_t gas_cal_2;
    int8_t gas_cal_3;
    uint8_t heater_range_cal;
    int8_t heater_value_cal;

    bme690_state_t state;
    char log_buffer[BME690_LOG_BUFFER_SIZE];
} bme690_sensor_t;

void bme690_init(bme690_sensor_t *sensor,
                 I2C_Handle i2c,
                 UART2_Handle uart);
void bme690_write(bme690_sensor_t *sensor);
void bme690_read_calib(bme690_sensor_t *sensor);
void bme690_log(bme690_sensor_t *sensor);

#endif
