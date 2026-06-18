/*
 * File summary:
 *   This file owns HSC sensor communication, conversion, state handling, and
 *   UART logging.
 *
 * Related files:
 *   sensors/hsc.h - Declares the HSC sensor structure and public APIs.
 *   empty.c - Calls hsc_read_calib() and hsc_log() in the application loop.
 */

#include "hsc.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SENSOR_NAME_WIDTH                       7
#define SENSOR_STATE_WIDTH                      20
#define SENSOR_DATA_LABEL_WIDTH                 18
#define SENSOR_DATA_VALUE_WIDTH                 8
#define SENSOR_DATA_TEXT_BUFFER_SIZE            16

#define HSC_DATA_READ_LENGTH                    4U
#define HSC_DATA_STATUS_AND_PRESSURE_MSB_OFFSET 0U
#define HSC_DATA_PRESSURE_LSB_OFFSET            1U
#define HSC_DATA_TEMPERATURE_MSB_OFFSET         2U
#define HSC_DATA_TEMPERATURE_LSB_OFFSET         3U

#define HSC_DATA_STATUS_SHIFT_BITS              6U
#define HSC_DATA_STATUS_MASK                    0x03U
#define HSC_DATA_STATUS_NORMAL_CODE             0x00U
#define HSC_DATA_STATUS_CONFIG_CODE             0x01U
#define HSC_DATA_STATUS_STALE_CODE              0x02U
#define HSC_DATA_STATUS_DIAGNOSTIC_CODE         0x03U

#define HSC_DATA_PRESSURE_HIGH_SHIFT_BITS       8U
#define HSC_DATA_PRESSURE_HIGH_MASK             0x3FU
#define HSC_DATA_TEMPERATURE_HIGH_SHIFT_BITS    3U
#define HSC_DATA_TEMPERATURE_LOW_SHIFT_BITS     5U

#define HSC_CAL_PASCALS_PER_PSI                 6894.757293168

#define HSC_CAL_RAW_PRESSURE_COUNTS_MIN         1638.0
#define HSC_CAL_RAW_PRESSURE_COUNTS_MAX         14745.0
#define HSC_CAL_PRESSURE_PSI_MIN                0.0
#define HSC_CAL_PRESSURE_PSI_MAX                145.0
#define HSC_CAL_TEMPERATURE_COUNTS_MAX          2047.0
#define HSC_CAL_TEMPERATURE_OFFSET_C            50.0
#define HSC_CAL_TEMPERATURE_SPAN_C              200.0

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: hsc_state_to_text
 * General role:
 *   Converts an HSC state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal HSC state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *hsc_state_to_text(hsc_state_t state)
{
    switch (state)
    {
        case HSC_OK:
            return "OK";
        case HSC_CONFIG:
            return "CONFIG_MODE";
        case HSC_STALE:
            return "STALE";
        case HSC_DIAGNOSTIC:
            return "DIAGNOSTIC";
        case HSC_I2C_ERROR:
            return "I2C_ERROR";
        case HSC_INVALID_ARG:
            return "INVALID_ARG";
        case HSC_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: hsc_process_reading
 * General role:
 *   Converts raw HSC pressure and temperature counts into engineering units
 *   and stores them in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   pressure_counts_raw - Raw pressure counts extracted from the sensor frame.
 *   temp_counts_raw - Raw temperature counts extracted from the sensor frame.
 *
 */
static void hsc_process_reading(hsc_sensor_t *sensor,
                                uint16_t pressure_counts_raw,
                                uint16_t temp_counts_raw)
{
    /* Convert raw pressure counts to pascals via the sensor's psi span. */
    sensor->pressure_pa =
        ((((double)pressure_counts_raw - HSC_CAL_RAW_PRESSURE_COUNTS_MIN) *
          (HSC_CAL_PRESSURE_PSI_MAX - HSC_CAL_PRESSURE_PSI_MIN) /
          (HSC_CAL_RAW_PRESSURE_COUNTS_MAX - HSC_CAL_RAW_PRESSURE_COUNTS_MIN)) +
         HSC_CAL_PRESSURE_PSI_MIN) *
        HSC_CAL_PASCALS_PER_PSI;

    /* Convert raw temperature counts to degrees Celsius. */
    sensor->temperature_c =
        ((double)temp_counts_raw * HSC_CAL_TEMPERATURE_SPAN_C / HSC_CAL_TEMPERATURE_COUNTS_MAX) -
        HSC_CAL_TEMPERATURE_OFFSET_C;
}

/*
 * Function: hsc_apply_filters
 * General role:
 *   Runs the HSC filters and reports any short strike events found during the
 *   current update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void hsc_apply_filters(hsc_sensor_t *sensor)
{
    sensor_filter_event_t pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    sensor->pressure_pa =
        sensor_filter_update_value_with_event(&sensor->pressure_filter,
                                              sensor->pressure_pa,
                                              &pressure_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HSC",
                                      "pressure_pa",
                                      &sensor->pressure_filter,
                                      pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HSC",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}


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
void hsc_init(hsc_sensor_t *sensor, I2C_Handle i2c_handle, UART2_Handle uart_handle)
{
    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = HSC_UNINITIALIZED;
}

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
void hsc_read_calib(hsc_sensor_t *sensor)
{
    uint8_t rx[HSC_DATA_READ_LENGTH] = {0};
    if (sensor == NULL)
    {
        return;
    }

    sensor->pressure_pa = 0.0;
    sensor->temperature_c = 0.0;
    sensor->state = HSC_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    if (!sensor_i2c_read(i2c, HSC_I2C_ADDR, NULL, EMPTY_WRITE, rx, HSC_DATA_READ_LENGTH))
    {
        sensor->state = HSC_I2C_ERROR;
        return;
    }

    /* Extract status, pressure, and temperature bitfields from the frame. */
    uint8_t status_bits = (uint8_t)((rx[HSC_DATA_STATUS_AND_PRESSURE_MSB_OFFSET] >>
                                     HSC_DATA_STATUS_SHIFT_BITS) &
                                    HSC_DATA_STATUS_MASK);
    uint16_t pressure_counts_raw =
        (((uint16_t)rx[HSC_DATA_STATUS_AND_PRESSURE_MSB_OFFSET] & HSC_DATA_PRESSURE_HIGH_MASK) <<
         HSC_DATA_PRESSURE_HIGH_SHIFT_BITS) |
        rx[HSC_DATA_PRESSURE_LSB_OFFSET];
    /* Temperature is packed across the lower 11 bits of the last two bytes. */
    uint16_t temp_counts_raw =
        ((uint16_t)rx[HSC_DATA_TEMPERATURE_MSB_OFFSET] << HSC_DATA_TEMPERATURE_HIGH_SHIFT_BITS) |
        (rx[HSC_DATA_TEMPERATURE_LSB_OFFSET] >> HSC_DATA_TEMPERATURE_LOW_SHIFT_BITS);

    hsc_process_reading(sensor, pressure_counts_raw, temp_counts_raw);
    sensor->state = (hsc_state_t)status_bits;
    hsc_apply_filters(sensor);
}

/*
 * Function: hsc_log
 * General role:
 *   Formats and prints the latest HSC state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void hsc_log(hsc_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state == HSC_UNINITIALIZED) ||
        (sensor->state == HSC_I2C_ERROR) ||
        (sensor->state == HSC_INVALID_ARG))
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "HSC",
                 SENSOR_STATE_WIDTH, hsc_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char pressure_kpa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(pressure_kpa_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_pa / 1000.0);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);

    /* Keep each label/value field padded so the UART columns stay aligned. */
    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "HSC",
             SENSOR_STATE_WIDTH, hsc_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "pressure_kpa",
             SENSOR_DATA_VALUE_WIDTH, pressure_kpa_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text);
    uart_helper_write_line(uart, sensor->log_buffer);
}
