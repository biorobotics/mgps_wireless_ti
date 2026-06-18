/*
 * File summary:
 *   This file owns ABP2 analog sampling, pressure conversion, state
 *   handling, and UART logging.
 *
 * Related files:
 *   sensors/abp2a.h - Declares the ABP2 analog sensor structure and APIs.
 *   empty.c - Calls sensor read and log functions in the application loop.
 */

#include "abp2a.h"
#include "../uart_helper.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SENSOR_NAME_WIDTH                    7
#define SENSOR_STATE_WIDTH                   20
#define SENSOR_DATA_LABEL_WIDTH              18
#define SENSOR_DATA_VALUE_WIDTH              8
#define SENSOR_DATA_TEXT_BUFFER_SIZE         16

#define ABP2A_SENSOR_NAME                    "ABP2A"

#define ABP2A_SUPPLY_UV                     5000000UL

// Voltage divider to scale 0.5-4.5V output to 0.33-3.0V
#define ABP2A_TOP_KOHMS                     10.0
#define ABP2A_BOTTOM_KOHMS                  20.0
#define ABP2A_RATIO                         (ABP2A_BOTTOM_KOHMS / (ABP2A_TOP_KOHMS + ABP2A_BOTTOM_KOHMS))

#define ABP2A_OUTPUT_MIN_FRACTION           0.10
#define ABP2A_OUTPUT_MAX_FRACTION           0.90
#define ABP2A_PRESSURE_MIN_PA               0.0
#define ABP2A_PRESSURE_MAX_PA               1000000.0
#define ABP2A_PERCENT_MAX                   100.0

static ADC_Handle adc = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: abp2a_state_to_text
 * General role:
 *   Converts an ABP2A state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal ABP2A state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *abp2a_state_to_text(abp2a_state_t state)
{
    switch (state)
    {
        case ABP2A_OK:
            return "OK";
        case ABP2A_ADC_ERROR:
            return "ADC_ERROR";
        case ABP2A_INVALID_ARG:
            return "INVALID_ARG";
        case ABP2A_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: abp2a_process_reading
 * General role:
 *   Converts analog output voltage to absolute pressure using the ABP2
 *   datasheet transfer function.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   adc_input_uv - Divided ADC input voltage in microvolts.
 *
 */
static void abp2a_process_reading(abp2a_sensor_t *sensor, uint32_t adc_input_uv)
{
    /* Reconstruct the original 0.5 V to 4.5 V ABP2 output */
    double sensor_output_uv = (double)adc_input_uv / ABP2A_RATIO;
    double output_fraction = sensor_output_uv / (double)ABP2A_SUPPLY_UV;

    sensor->output_uv = (uint32_t)sensor_output_uv;
    sensor->pressure_percent = output_fraction * ABP2A_PERCENT_MAX;
    sensor->pressure_pa =
        (((output_fraction - ABP2A_OUTPUT_MIN_FRACTION) *
          (ABP2A_PRESSURE_MAX_PA - ABP2A_PRESSURE_MIN_PA)) /
         (ABP2A_OUTPUT_MAX_FRACTION - ABP2A_OUTPUT_MIN_FRACTION)) +
        ABP2A_PRESSURE_MIN_PA;
}

/*
 * Function: abp2a_apply_filters
 * General role:
 *   Runs the ABP2A filters and reports any short strike events found during
 *   the current update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 */
static void abp2a_apply_filters(abp2a_sensor_t *sensor)
{
    sensor_filter_event_t pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t pressure_percent_event = SENSOR_FILTER_EVENT_NONE;

    sensor->pressure_pa =
        sensor_filter_update_value_with_event(&sensor->pressure_filter,
                                              sensor->pressure_pa,
                                              &pressure_event);
    sensor->pressure_percent =
        sensor_filter_update_value_with_event(&sensor->pressure_percent_filter,
                                              sensor->pressure_percent,
                                              &pressure_percent_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      ABP2A_SENSOR_NAME,
                                      "pressure_pa",
                                      &sensor->pressure_filter,
                                      pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      ABP2A_SENSOR_NAME,
                                      "pressure_percent",
                                      &sensor->pressure_percent_filter,
                                      pressure_percent_event);
}

/*
 * Function: abp2a_init
 * General role:
 *   Initializes an ABP2 analog sensor object with protocol handles and default
 *   state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   adc - Open ADC handle used for ABP2 analog pressure output.
 *   uart - Open UART handle used for ABP2 analog logging.
 *
 */
void abp2a_init(abp2a_sensor_t *sensor, ADC_Handle adc_handle, UART2_Handle uart_handle)
{
    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    adc = adc_handle;
    uart = uart_handle;
    sensor->state = ABP2A_UNINITIALIZED;
}

/*
 * Function: abp2a_read_calib
 * General role:
 *   Samples the ABP2 analog pressure output and converts it to engineering
 *   units using the datasheet transfer function.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void abp2a_read_calib(abp2a_sensor_t *sensor)
{
    uint16_t adc_counts_raw = 0U;
    uint32_t output_uv;

    if (sensor == NULL)
    {
        return;
    }

    sensor->pressure_pa = 0.0;
    sensor->pressure_percent = 0.0;
    sensor->adc_counts_raw = 0U;
    sensor->output_uv = 0U;
    sensor->state = ABP2A_INVALID_ARG;

    if (adc == NULL)
    {
        return;
    }

    if (ADC_convert(adc, &adc_counts_raw) != ADC_STATUS_SUCCESS)
    {
        sensor->state = ABP2A_ADC_ERROR;
        return;
    }

    output_uv = ADC_convertToMicroVolts(adc, adc_counts_raw);
    sensor->adc_counts_raw = adc_counts_raw;
    abp2a_process_reading(sensor, output_uv);
    sensor->state = ABP2A_OK;
    abp2a_apply_filters(sensor);
}

/*
 * Function: abp2a_log
 * General role:
 *   Formats and prints the latest ABP2 analog state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void abp2a_log(abp2a_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state == ABP2A_UNINITIALIZED) ||
        (sensor->state == ABP2A_ADC_ERROR) ||
        (sensor->state == ABP2A_INVALID_ARG))
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, ABP2A_SENSOR_NAME,
                 SENSOR_STATE_WIDTH, abp2a_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char pressure_kpa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char pressure_percent_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char output_v_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(pressure_kpa_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_pa / 1000.0);
    uart_helper_format_fixed3(pressure_percent_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_percent);
    uart_helper_format_fixed3(output_v_text, SENSOR_DATA_TEXT_BUFFER_SIZE, (double)sensor->output_uv / 1000000.0);

    /* Keep each label/value field padded so the UART columns stay aligned. */
    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s | %-*s=%*s | %-*s=%*u\r\n",
             SENSOR_NAME_WIDTH, ABP2A_SENSOR_NAME,
             SENSOR_STATE_WIDTH, abp2a_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "pressure_kpa",
             SENSOR_DATA_VALUE_WIDTH, pressure_kpa_text,
             SENSOR_DATA_LABEL_WIDTH, "pressure_percent",
             SENSOR_DATA_VALUE_WIDTH, pressure_percent_text,
             SENSOR_DATA_LABEL_WIDTH, "output_v",
             SENSOR_DATA_VALUE_WIDTH, output_v_text,
             SENSOR_DATA_LABEL_WIDTH, "adc_counts",
             SENSOR_DATA_VALUE_WIDTH, sensor->adc_counts_raw);
    uart_helper_write_line(uart, sensor->log_buffer);
}
