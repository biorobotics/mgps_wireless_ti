/*
 * File summary:
 *   This file contains the full MS5803 driver.
 *
 * What this file does:
 *   1. Send command bytes over I2C
 *   2. Read the PROM calibration words stored inside the sensor
 *   3. Read raw 24-bit ADC pressure and temperature values
 *   4. Apply the datasheet compensation formulas
 *   5. Store the final result as pressure in kPa and temperature in C
 *   6. Print the latest result over UART
 *
 * Related files:
 *   sensors/ms5803.h - Public types and function declarations.
 *   empty.c - Calls the driver from the application loop.
 */

#include "ms5803.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SENSOR_NAME_WIDTH                       7
#define SENSOR_STATE_WIDTH                      20
#define SENSOR_DATA_LABEL_WIDTH                 18
#define SENSOR_DATA_VALUE_WIDTH                 8
#define SENSOR_DATA_TEXT_BUFFER_SIZE            16

#define MS5803_CONFIG_READ_PROM_BASE            0xA0U
#define MS5803_CONFIG_RESET                     0x1EU
#define MS5803_CONFIG_RESET_WAIT_US             3000U
#define MS5803_CONFIG_READ_LENGTH               2U

#define MS5803_CMD_WRITE_PRESSURE_4096          0x48U
#define MS5803_CMD_WRITE_TEMPERATURE_4096       0x58U
#define MS5803_CMD_READ                         0x00U
#define MS5803_CMD_WRITE_LENGTH                 1U

#define MS5803_DATA_READ_LENGTH                 3U

#define MS5803_CAL_TEMPERATURE_REF              2000.0
#define MS5803_CAL_TEMPERATURE_LOW              (-1500.0)
#define MS5803_CAL_DIVISOR_2_POW_7              128.0
#define MS5803_CAL_DIVISOR_2_POW_8              256.0
#define MS5803_CAL_DIVISOR_2_POW_15             32768.0
#define MS5803_CAL_DIVISOR_2_POW_21             2097152.0
#define MS5803_CAL_DIVISOR_2_POW_23             8388608.0
#define MS5803_CAL_DIVISOR_2_POW_33             8589934592.0
#define MS5803_CAL_DIVISOR_2_POW_37             137438953472.0

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

static const char *ms5803_state_to_text(ms5803_state_t state)
/*
 * Function: ms5803_state_to_text
 * General role:
 *   Converts the internal state enum into easy-to-print text.
 *
 * Parameters:
 *   state - The current driver state.
 *
 * Returns:
 *   Pointer to a constant string that names the state.
 */
{
    switch (state)
    {
        case MS5803_OK:
            return "OK";
        case MS5803_CONFIG_FAILED:
            return "CONFIG_FAILED";
        case MS5803_I2C_ERROR:
            return "I2C_ERROR";
        case MS5803_INVALID_ARG:
            return "INVALID_ARG";
        case MS5803_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

static uint32_t ms5803_wait_us_from_command(uint8_t conversion_command)
/*
 * Function: ms5803_wait_us_from_command
 * General role:
 *   Returns how long the code should wait after starting an ADC conversion.
 *
 * Parameters:
 *   conversion_command - The MS5803 conversion command byte. The OSR bits
 *       inside this command decide how long the conversion takes.
 *
 * Returns:
 *   Delay time in microseconds.
 *
 * Notes:
 *   Higher OSR gives better resolution, but it also needs more time.
 */
{
    /* Only the OSR bits matter for timing, so the other command bits are masked away. */
    switch (conversion_command & 0x0EU)
    {
        case 0x00U:
            return 600U;
        case 0x02U:
            return 1200U;
        case 0x04U:
            return 2300U;
        case 0x06U:
            return 4600U;
        case 0x08U:
            return 9100U;
        default:
            return 10000U;
    }
}

static bool ms5803_read_prom(ms5803_sensor_t *sensor)
/*
 * Function: ms5803_read_prom
 * General role:
 *   Reads all PROM words from the sensor and stores them in sensor->prom[].
 *
 * Parameters:
 *   sensor - Sensor object to fill with PROM data.
 *
 * Returns:
 *   true if all PROM words were read successfully.
 *   false if any PROM read failed.
 *
 * Notes:
 *   The PROM contains factory calibration data. Without it, the raw ADC data
 *   cannot be converted correctly.
 */
{
    uint8_t i;

    for (i = 0U; i < MS5803_CAL_PROM_COEFFICIENT_COUNT; ++i)
    {
        uint8_t rx[MS5803_CONFIG_READ_LENGTH] = {0};
        uint8_t command[MS5803_CMD_WRITE_LENGTH] = {MS5803_CONFIG_READ_PROM_BASE + (i * 2U)};

        /* Each PROM word lives at its own command address: 0xA0, 0xA2, 0xA4, ... */
        if (!sensor_i2c_write_read(i2c, MS5803_I2C_ADDR, command, MS5803_CMD_WRITE_LENGTH, rx, MS5803_CONFIG_READ_LENGTH))
        {
            return false;
        }

        /* PROM words are returned as two bytes, high byte first. */
        sensor->prom[i] = sensor_be16_to_u16(rx);
    }

    return true;
}

static bool ms5803_read_data(uint32_t *value)
/*
 * Function: ms5803_read_data
 * General role:
 *   Reads the current 24-bit ADC result from the sensor.
 *
 * Parameters:
 *   value - Output pointer that receives the ADC result.
 *
 * Returns:
 *   true if the read succeeds.
 *   false if the read fails or if the input pointers are invalid.
 */
{
    uint8_t rx[MS5803_DATA_READ_LENGTH] = {0};
    uint8_t command[MS5803_CMD_WRITE_LENGTH] = {MS5803_CMD_READ};

    if (!sensor_i2c_write_read(i2c, MS5803_I2C_ADDR, command, MS5803_CMD_WRITE_LENGTH, rx, MS5803_DATA_READ_LENGTH))
    {
        return false;
    }

    *value = sensor_be24_to_u32(rx);
    return true;
}

static void ms5803_process_reading(ms5803_sensor_t *sensor,
                                   uint32_t pressure_counts_raw,
                                   uint32_t temperature_counts_raw)
/*
 * Function: ms5803_process_reading
 * General role:
 *   Uses the raw ADC values and the PROM calibration constants to compute the
 *   final pressure and temperature.
 *
 * Parameters:
 *   sensor - Sensor object that already contains PROM coefficients.
 *   pressure_counts_raw - Raw 24-bit pressure ADC result from the sensor.
 *   temperature_counts_raw - Raw 24-bit temperature ADC result from the sensor.
 *
 * Returns:
 *   None.
 *
 * Notes:
 *   This function follows the datasheet compensation flow:
 *   - compute dT
 *   - compute first-order temperature, OFF, and SENS
 *   - apply second-order low/high temperature compensation
 *   - compute final pressure
 */
{
    double dT;
    double temp_cx100;
    double off;
    double sens;
    double t2 = 0.0;
    double off2 = 0.0;
    double sens2 = 0.0;
    double temp_delta;
    double pressure_x10_mbar;

    /* Use double here so intermediate math keeps as much precision as possible. */
    dT = (double)temperature_counts_raw -
         (((double)sensor->prom[5]) * MS5803_CAL_DIVISOR_2_POW_8);
    temp_cx100 =
        MS5803_CAL_TEMPERATURE_REF +
        ((dT * (double)sensor->prom[6]) / MS5803_CAL_DIVISOR_2_POW_23);
    off = (((double)sensor->prom[2]) * 65536.0) +
          ((((double)sensor->prom[4]) * dT) / MS5803_CAL_DIVISOR_2_POW_7);
    sens = (((double)sensor->prom[1]) * MS5803_CAL_DIVISOR_2_POW_15) +
           ((((double)sensor->prom[3]) * dT) / MS5803_CAL_DIVISOR_2_POW_8);

    /* The datasheet uses extra correction terms when temperature is away from room temperature. */
    if (temp_cx100 < MS5803_CAL_TEMPERATURE_REF)
    {
        temp_delta = temp_cx100 - MS5803_CAL_TEMPERATURE_REF;
        t2 = (3.0 * dT * dT) / MS5803_CAL_DIVISOR_2_POW_33;
        off2 = (3.0 * temp_delta * temp_delta) / 2.0;
        sens2 = (5.0 * temp_delta * temp_delta) / 8.0;

        if (temp_cx100 < MS5803_CAL_TEMPERATURE_LOW)
        {
            double very_low_delta = temp_cx100 - MS5803_CAL_TEMPERATURE_LOW;

            /* Very low temperatures need even more correction. */
            off2 += 7.0 * very_low_delta * very_low_delta;
            sens2 += 4.0 * very_low_delta * very_low_delta;
        }
    }
    else
    {
        temp_delta = temp_cx100 - MS5803_CAL_TEMPERATURE_REF;
        t2 = (7.0 * dT * dT) / MS5803_CAL_DIVISOR_2_POW_37;
        off2 = (temp_delta * temp_delta) / 16.0;
        sens2 = 0;
    }

    temp_cx100 -= t2;
    off -= off2;
    sens -= sens2;

    /* This is the final compensated pressure equation from the datasheet flow. */
    pressure_x10_mbar =
        ((((double)pressure_counts_raw * sens) / MS5803_CAL_DIVISOR_2_POW_21) - off) /
        MS5803_CAL_DIVISOR_2_POW_15;

    /* Convert centi-degC to degC, and convert 0.1 mbar into kPa. */
    sensor->temperature_c = temp_cx100 / 100.0;
    sensor->pressure_kpa = pressure_x10_mbar / 100.0;
}

/*
 * Function: ms5803_apply_filters
 * General role:
 *   Runs the MS5803 filters and reports any short strike events found during
 *   the current update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void ms5803_apply_filters(ms5803_sensor_t *sensor)
{
    sensor_filter_event_t pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    sensor->pressure_kpa =
        sensor_filter_update_value_with_event(&sensor->pressure_filter,
                                              sensor->pressure_kpa,
                                              &pressure_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "MS5803",
                                      "pressure_kpa",
                                      &sensor->pressure_filter,
                                      pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "MS5803",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

void ms5803_init(ms5803_sensor_t *sensor, I2C_Handle i2c_handle, UART2_Handle uart_handle)
/*
 * Function: ms5803_init
 * General role:
 *   Clears the sensor object, stores the shared driver handles, resets the
 *   sensor, and reads its PROM calibration data.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used to talk to the MS5803.
 *   uart - Open UART handle used later for logging.
 *
 * Returns:
 *   None.
 */
{
    uint8_t command[MS5803_CMD_WRITE_LENGTH] = {MS5803_CONFIG_RESET};

    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = MS5803_UNINITIALIZED;

    if (i2c == NULL)
    {
        sensor->state = MS5803_INVALID_ARG;
        return;
    }

    /* Reset gives the sensor a known starting state before PROM reads begin. */
    if (!sensor_i2c_write(i2c, MS5803_I2C_ADDR, command, MS5803_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = MS5803_CONFIG_FAILED;
        return;
    }

    /* The sensor needs a short delay after reset before it is ready again. */
    usleep(MS5803_CONFIG_RESET_WAIT_US);

    if (!ms5803_read_prom(sensor))
    {
        sensor->state = MS5803_CONFIG_FAILED;
        return;
    }

    /* Init succeeded, so normal conversion cycles may begin. */
    sensor->state = MS5803_OK;
}

void ms5803_write_read_calib(ms5803_sensor_t *sensor)
/*
 * Function: ms5803_write_read_calib
 * General role:
 *   Runs the full MS5803 measurement flow in one place:
 *   start pressure, wait, read pressure, start temperature, wait, read
 *   temperature, then compute the final compensated sample.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 * Returns:
 *   None.
 *
 */
{
    uint8_t command[MS5803_CMD_WRITE_LENGTH] = {0};
    if (sensor == NULL)
    {
        return;
    }

    sensor->pressure_kpa = 0.0;
    sensor->temperature_c = 0.0;
    sensor->state = MS5803_INVALID_ARG;

    if (i2c == NULL)
    {
        sensor->state = MS5803_INVALID_ARG;
        return;
    }

    command[0] = MS5803_CMD_WRITE_PRESSURE_4096;
    if (!sensor_i2c_write(i2c, MS5803_I2C_ADDR, command, MS5803_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = MS5803_I2C_ERROR;
        return;
    }



    uint32_t pressure_wait_us = ms5803_wait_us_from_command(MS5803_CMD_WRITE_PRESSURE_4096);
    usleep(pressure_wait_us);

    uint32_t pressure_counts_raw;
    if (!ms5803_read_data(&pressure_counts_raw))
    {
        sensor->state = MS5803_I2C_ERROR;
        return;
    }

    command[0] = MS5803_CMD_WRITE_TEMPERATURE_4096;
    if (!sensor_i2c_write(i2c, MS5803_I2C_ADDR, command, MS5803_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = MS5803_I2C_ERROR;
        return;
    }

    uint32_t temperature_wait_us = ms5803_wait_us_from_command(MS5803_CMD_WRITE_TEMPERATURE_4096);
    usleep(temperature_wait_us);

    uint32_t temperature_counts_raw;
    if (!ms5803_read_data(&temperature_counts_raw))
    {
        sensor->state = MS5803_I2C_ERROR;
        return;
    }

    /* Now that both raw values are available, compute the final engineering values. */
    ms5803_process_reading(sensor, pressure_counts_raw, temperature_counts_raw);
    sensor->state = MS5803_OK;
    ms5803_apply_filters(sensor);
}

void ms5803_log(ms5803_sensor_t *sensor)
/*
 * Function: ms5803_log
 * General role:
 *   Sends the latest converted MS5803 values to UART in human-readable form.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 * Returns:
 *   None.
 */
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if (sensor->state != MS5803_OK)
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "MS5803",
                 SENSOR_STATE_WIDTH, ms5803_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char pressure_kpa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(pressure_kpa_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_kpa);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);

    /* Keep each label/value field padded so the UART columns stay aligned. */
    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "MS5803",
             SENSOR_STATE_WIDTH, ms5803_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "pressure_kpa",
             SENSOR_DATA_VALUE_WIDTH, pressure_kpa_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text);
    uart_helper_write_line(uart, sensor->log_buffer);
}
