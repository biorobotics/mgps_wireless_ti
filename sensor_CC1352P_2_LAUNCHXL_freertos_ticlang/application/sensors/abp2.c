/*
 * File summary:
 *   This file owns ABP2 sensor communication, conversion, state handling, and
 *   UART logging.
 *
 * Related files:
 *   sensors/abp2.h - Declares the ABP2 sensor structure and public APIs.
 *   empty.c - Calls ABP2 read/write and log functions in the application loop.
 */

#include "abp2.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SENSOR_NAME_WIDTH                       7
#define SENSOR_STATE_WIDTH                      20
#define SENSOR_DATA_LABEL_WIDTH                 18
#define SENSOR_DATA_VALUE_WIDTH                 8
#define SENSOR_DATA_TEXT_BUFFER_SIZE            16

#define ABP2_CMD_WRITE_LENGTH                   3U
#define ABP2_CMD_WRITE                          0xAAU
#define ABP2_CMD_WRITE_FILL                     0x00U

#define ABP2_DATA_READ_LENGTH                   7U
#define ABP2_DATA_STATUS_OFFSET                 0U
#define ABP2_DATA_PRESSURE_OFFSET               1U
#define ABP2_DATA_TEMPERATURE_OFFSET            4U

#define ABP2_DATA_STATUS_BUSY_MASK              0x20U
#define ABP2_DATA_STATUS_MATH_SAT_MASK          0x01U
#define ABP2_DATA_STATUS_MEM_ERROR_MASK         0x04U
#define ABP2_DATA_STATUS_POWER_ON_MASK          0x40U

#define ABP2_CAL_RAW_PRESSURE_COUNTS_MIN        1677722.0
#define ABP2_CAL_RAW_PRESSURE_COUNTS_MAX        15099494.0
#define ABP2_CAL_PRESSURE_PSI_MIN               (-15.0)
#define ABP2_CAL_PRESSURE_PSI_MAX               15.0
#define ABP2_CAL_RAW_24BIT_COUNTS_MAX           16777215.0
#define ABP2_CAL_PRESSURE_PERCENT_MAX           100.0
#define ABP2_CAL_PRESSURE_ZERO_THRESHOLD_PA     500.0
#define ABP2_CAL_TEMPERATURE_OFFSET_C           50.0
#define ABP2_CAL_TEMPERATURE_SPAN_C             200.0

#define ABP2_CAL_PASCALS_PER_PSI                6894.757293168
#define ABP2_CAL_FLOW_M3S_TO_STANDARD_LPM       60000.0
#define ABP2_CAL_PI                             3.14159265358979323846

#define ABP2_CAL_FLOW_DISCHARGE_COEFFICIENT     0.95
#define ABP2_CAL_FLOW_AIR_DENSITY_KG_PER_M3     1.225
#define ABP2_CAL_FLOW_RESTRICTION_DIAMETER_M    0.004
#define ABP2_CAL_FLOW_RESTRICTION_AREA_M2 \
    ((ABP2_CAL_PI * ABP2_CAL_FLOW_RESTRICTION_DIAMETER_M * ABP2_CAL_FLOW_RESTRICTION_DIAMETER_M) / 4.0)

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: abp2_state_to_text
 * General role:
 *   Converts an ABP2 state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal ABP2 state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *abp2_state_to_text(abp2_state_t state)
{
    switch (state)
    {
        case ABP2_OK:
            return "OK";
        case ABP2_BUSY:
            return "BUSY";
        case ABP2_MEMORY_ERROR:
            return "MEMORY_ERROR";
        case ABP2_MATH_SATURATION:
            return "MATH_SATURATION";
        case ABP2_I2C_ERROR:
            return "I2C_ERROR";
        case ABP2_INVALID_ARG:
            return "INVALID_ARG";
        case ABP2_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: abp2_status_to_state
 * General role:
 *   Maps raw ABP2 status bits to the module's state enum.
 *
 * Parameters:
 *   status_bits - Raw ABP2 status byte.
 *
 * Returns:
 *   Corresponding abp2_state_t value.
 */
static abp2_state_t abp2_status_to_state(uint8_t status_bits)
{
    /*
     * Collapse any multi-bit hardware status into one public state using a
     * severity order so callers only need to inspect sensor->state.
     */
    if ((status_bits & ABP2_DATA_STATUS_MEM_ERROR_MASK) != 0U)
    {
        return ABP2_MEMORY_ERROR;
    }

    if ((status_bits & ABP2_DATA_STATUS_MATH_SAT_MASK) != 0U)
    {
        return ABP2_MATH_SATURATION;
    }

    if ((status_bits & ABP2_DATA_STATUS_BUSY_MASK) != 0U)
    {
        return ABP2_BUSY;
    }

    return ABP2_OK;
}

/*
 * Function: abp2_calculate_flow_slpm
 * General role:
 *   Calculates signed standard volumetric flow from differential pressure.
 *
 * Parameters:
 *   differential_pressure_pa - Differential pressure in pascals.
 *
 * Returns:
 *   Standard volumetric flow in liters per minute.
 */
static double abp2_calculate_flow_slpm(double differential_pressure_pa)
{
    double pressure_magnitude_pa = differential_pressure_pa;
    double flow_m3_s;

    if (pressure_magnitude_pa < 0.0)
    {
        pressure_magnitude_pa = -pressure_magnitude_pa;
    }

    flow_m3_s =
        ABP2_CAL_FLOW_DISCHARGE_COEFFICIENT *
        ABP2_CAL_FLOW_RESTRICTION_AREA_M2 *
        sqrt((2.0 * pressure_magnitude_pa) / ABP2_CAL_FLOW_AIR_DENSITY_KG_PER_M3);

    if (differential_pressure_pa < 0.0)
    {
        flow_m3_s = -flow_m3_s;
    }

    return flow_m3_s * ABP2_CAL_FLOW_M3S_TO_STANDARD_LPM;
}

/*
 * Function: abp2_process_reading
 * General role:
 *   Converts raw ABP2 pressure and temperature counts into engineering units
 *   and stores them in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   pressure_counts_raw - Raw 24-bit pressure counts from the sensor frame.
 *   temperature_counts_raw - Raw 24-bit temperature counts from the sensor frame.
 *
 */
static void abp2_process_reading(abp2_sensor_t *sensor,
                                 uint32_t pressure_counts_raw,
                                 uint32_t temperature_counts_raw)
{
    /* Convert raw pressure counts to pascals via the sensor's psi span. */
    sensor->pressure_pa =
        ((((double)pressure_counts_raw - ABP2_CAL_RAW_PRESSURE_COUNTS_MIN) *
          (ABP2_CAL_PRESSURE_PSI_MAX - ABP2_CAL_PRESSURE_PSI_MIN) /
          (ABP2_CAL_RAW_PRESSURE_COUNTS_MAX - ABP2_CAL_RAW_PRESSURE_COUNTS_MIN)) +
         ABP2_CAL_PRESSURE_PSI_MIN) *
        ABP2_CAL_PASCALS_PER_PSI;

    if (fabs(sensor->pressure_pa) < ABP2_CAL_PRESSURE_ZERO_THRESHOLD_PA)
    {
        sensor->pressure_pa = 0.0;
    }

    /* Convert raw pressure counts to percentage of full digital range. */
    sensor->pressure_percent =
        ((double)pressure_counts_raw / ABP2_CAL_RAW_24BIT_COUNTS_MAX) * ABP2_CAL_PRESSURE_PERCENT_MAX;

    sensor->flow_slpm = abp2_calculate_flow_slpm(sensor->pressure_pa);

    /* Convert raw temperature counts to degrees Celsius. */
    sensor->temperature_c =
        ((double)temperature_counts_raw * ABP2_CAL_TEMPERATURE_SPAN_C / ABP2_CAL_RAW_24BIT_COUNTS_MAX) -
        ABP2_CAL_TEMPERATURE_OFFSET_C;
}

/*
 * Function: abp2_apply_filters
 * General role:
 *   Runs all ABP2 filter updates, refreshes any values that depend on filtered
 *   pressure, and reports short strike events through the shared UART helper.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void abp2_apply_filters(abp2_sensor_t *sensor)
{
    sensor_filter_event_t differential_pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t pressure_percent_event = SENSOR_FILTER_EVENT_NONE;

    sensor->pressure_pa =
        sensor_filter_update_value_with_event(&sensor->differential_pressure_filter,
                                              sensor->pressure_pa,
                                              &differential_pressure_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);
    sensor->pressure_percent =
        sensor_filter_update_value_with_event(&sensor->pressure_percent_filter,
                                              sensor->pressure_percent,
                                              &pressure_percent_event);
    /* Recompute flow from the filtered pressure so the logged flow matches the final pressure value. */
    sensor->flow_slpm = abp2_calculate_flow_slpm(sensor->pressure_pa);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "ABP2",
                                      "diff_pressure_pa",
                                      &sensor->differential_pressure_filter,
                                      differential_pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "ABP2",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "ABP2",
                                      "pressure_percent",
                                      &sensor->pressure_percent_filter,
                                      pressure_percent_event);
}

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
void abp2_init(abp2_sensor_t *sensor, I2C_Handle i2c_handle, UART2_Handle uart_handle)
{
    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = ABP2_UNINITIALIZED;
}

/*
 * Function: abp2_read_calib
 * General role:
 *   Reads and parses the ABP2 sample started in the previous cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void abp2_read_calib(abp2_sensor_t *sensor)
{
    uint8_t rx[ABP2_DATA_READ_LENGTH] = {0};
    if (sensor == NULL)
    {
        return;
    }

    sensor->pressure_pa = 0.0;
    sensor->pressure_percent = 0.0;
    sensor->flow_slpm = 0.0;
    sensor->temperature_c = 0.0;
    sensor->state = ABP2_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    if (!sensor_i2c_read(i2c, ABP2_I2C_ADDR, NULL, EMPTY_WRITE, rx, ABP2_DATA_READ_LENGTH))
    {
        sensor->state = ABP2_I2C_ERROR;
        return;
    }

    uint8_t status_bits = rx[ABP2_DATA_STATUS_OFFSET];
    uint32_t pressure_counts_raw = sensor_be24_to_u32(&rx[ABP2_DATA_PRESSURE_OFFSET]);
    uint32_t temperature_counts_raw = sensor_be24_to_u32(&rx[ABP2_DATA_TEMPERATURE_OFFSET]);

    abp2_process_reading(sensor, pressure_counts_raw, temperature_counts_raw);
    sensor->state = abp2_status_to_state(status_bits);
    abp2_apply_filters(sensor);
}

/*
 * Function: abp2_write
 * General role:
 *   Sends the ABP2 command that starts conversion for the next cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void abp2_write(abp2_sensor_t *sensor)
{
    uint8_t command[ABP2_CMD_WRITE_LENGTH] = {
        ABP2_CMD_WRITE,
        ABP2_CMD_WRITE_FILL,
        ABP2_CMD_WRITE_FILL
    };

    if (sensor == NULL)
    {
        return;
    }

    if (i2c == NULL)
    {
        sensor->state = ABP2_INVALID_ARG;
        return;
    }

    if (!sensor_i2c_write(i2c, ABP2_I2C_ADDR, command, ABP2_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = ABP2_I2C_ERROR;
        return;
    }
}

/*
 * Function: abp2_log
 * General role:
 *   Formats and prints the latest ABP2 state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void abp2_log(abp2_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state == ABP2_UNINITIALIZED) ||
        (sensor->state == ABP2_I2C_ERROR) ||
        (sensor->state == ABP2_INVALID_ARG))
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "ABP2",
                 SENSOR_STATE_WIDTH, abp2_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char flow_slpm_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char pressure_kpa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char pressure_percent_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(flow_slpm_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->flow_slpm);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);
    uart_helper_format_fixed3(pressure_kpa_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_pa / 1000.0);
    uart_helper_format_fixed3(pressure_percent_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_percent);

    /* Keep each label/value field padded so the UART columns stay aligned. */
    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "ABP2",
             SENSOR_STATE_WIDTH, abp2_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "flow_slpm",
             SENSOR_DATA_VALUE_WIDTH, flow_slpm_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text,
             SENSOR_DATA_LABEL_WIDTH, "pressure_kpa",
             SENSOR_DATA_VALUE_WIDTH, pressure_kpa_text,
             SENSOR_DATA_LABEL_WIDTH, "pressure_percent",
             SENSOR_DATA_VALUE_WIDTH, pressure_percent_text);
    uart_helper_write_line(uart, sensor->log_buffer);
}
