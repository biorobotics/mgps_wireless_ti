/*
 * File summary:
 *   This file owns SDP33 sensor communication, state handling, conversion,
 *   and UART logging.
 *
 * Related files:
 *   sensors/sdp33.h - Declares the SDP33 sensor structure and public APIs.
 *   empty.c - Calls SDP33 init/read/log functions in the application loop.
 */

#include "sdp33.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SENSOR_NAME_WIDTH                            7
#define SENSOR_STATE_WIDTH                           20
#define SENSOR_DATA_LABEL_WIDTH                      18
#define SENSOR_DATA_VALUE_WIDTH                      8
#define SENSOR_DATA_TEXT_BUFFER_SIZE                 16

#define SDP33_CMD_WRITE_LENGTH                       2U
#define SDP33_CRC_DATA_LENGTH                        2U

#define SDP33_CONFIG_DATA_READ_LENGTH                9U
#define SDP33_CONFIG_PRODUCT_ID_READ_LENGTH          18U
#define SDP33_CONFIG_READ_PRODUCT_ID_PREP            0x367CU
#define SDP33_CONFIG_READ_PRODUCT_ID_FETCH           0xE102U
#define SDP33_CONFIG_CONTINUOUS_AVERAGE_DIF_PRESSURE 0x3615U
#define SDP33_CONFIG_STARTUP_WAIT_US                 25000U
#define SDP33_CONFIG_PRODUCT_ID_MASK                 0xFFFFFF00UL
#define SDP33_CONFIG_PRODUCT_ID_EXPECTED_PREFIX      0x03010300UL

#define SDP33_DATA_PRODUCT_ID_WORD0_OFFSET           0U
#define SDP33_DATA_PRODUCT_ID_WORD1_OFFSET           3U
#define SDP33_DATA_PRESSURE_OFFSET                   0U
#define SDP33_DATA_TEMPERATURE_OFFSET                3U
#define SDP33_DATA_SCALE_FACTOR_OFFSET               6U
#define SDP33_DATA_CRC_OFFSET                        2U

#define SDP33_CAL_PRESSURE_SCALE_FACTOR_FIXED        20
#define SDP33_CAL_TEMPERATURE_COUNTS_PER_C           200.0

#define SDP33_CRC_MSB_MASK                           0x80U
#define SDP33_CRC_POLYNOMIAL                         0x31U

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;
/*
 * Set to 0 to use the pressure scale factor reported by the sensor frame.
 * Set to SDP33_CAL_PRESSURE_SCALE_FACTOR_FIXED to use the documented
 * fixed SDP33 scale factor instead.
 */
const static bool sdp33_pressure_scale_factor_override = false;

/*
 * Function: sdp33_state_to_text
 * General role:
 *   Converts an SDP33 state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal SDP33 state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *sdp33_state_to_text(sdp33_state_t state)
{
    switch (state)
    {
        case SDP33_OK:
            return "OK";
        case SDP33_CONFIG_FAILED:
            return "CONFIG_FAILED";
        case SDP33_CRC_ERROR:
            return "CRC_ERROR";
        case SDP33_I2C_ERROR:
            return "I2C_ERROR";
        case SDP33_INVALID_ARG:
            return "INVALID_ARG";
        case SDP33_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: sdp33_crc8
 * General role:
 *   Calculates the Sensirion CRC-8 used to protect 16-bit data words.
 *
 * Parameters:
 *   data - Pointer to the bytes covered by the checksum.
 *   length - Number of bytes to process.
 *
 * Returns:
 *   Computed CRC byte.
 */
static uint8_t sdp33_crc8(const uint8_t *data, size_t length)
{
    uint8_t crc = 0xFFU;

    for (size_t i = 0U; i < length; ++i)
    {
        crc ^= data[i];

        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            if ((crc & SDP33_CRC_MSB_MASK) != 0U)
            {
                crc = (uint8_t)((crc << 1U) ^ SDP33_CRC_POLYNOMIAL);
            }
            else
            {
                crc <<= 1U;
            }
        }
    }

    return crc;
}

/*
 * Function: sdp33_word_crc_ok
 * General role:
 *   Checks the CRC byte associated with one SDP33 16-bit word.
 *
 * Parameters:
 *   word_with_crc - Pointer to a 3-byte tuple: MSB, LSB, CRC.
 *
 * Returns:
 *   true when the checksum matches, otherwise false.
 */
static bool sdp33_word_crc_ok(const uint8_t *word_with_crc)
{
    if (word_with_crc == NULL)
    {
        return false;
    }

    return (sdp33_crc8(word_with_crc, SDP33_CRC_DATA_LENGTH) == word_with_crc[SDP33_DATA_CRC_OFFSET]);
}

/*
 * Function: sdp33_verify_product_id
 * General role:
 *   Reads the product identifier sequence and confirms the connected device
 *   looks like an SDP33.
 *
 * Parameters:
 *   sensor - Sensor object receiving state updates on failure.
 *
 * Returns:
 *   true if the product identifier transaction succeeds and matches SDP33.
 */
static bool sdp33_verify_product_id(sdp33_sensor_t *sensor)
{
    uint8_t prep_command[SDP33_CMD_WRITE_LENGTH] = {0};
    uint8_t fetch_command[SDP33_CMD_WRITE_LENGTH] = {0};
    uint8_t rx[SDP33_CONFIG_PRODUCT_ID_READ_LENGTH] = {0};

    sensor_u16_to_be16(SDP33_CONFIG_READ_PRODUCT_ID_PREP, prep_command);
    sensor_u16_to_be16(SDP33_CONFIG_READ_PRODUCT_ID_FETCH, fetch_command);

    if (!sensor_i2c_write(i2c, SDP33_I2C_ADDR, prep_command, SDP33_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = SDP33_I2C_ERROR;
        return false;
    }

    if (!sensor_i2c_write_read(i2c, SDP33_I2C_ADDR, fetch_command, SDP33_CMD_WRITE_LENGTH, rx, SDP33_CONFIG_PRODUCT_ID_READ_LENGTH))
    {
        sensor->state = SDP33_I2C_ERROR;
        return false;
    }

    if (!sdp33_word_crc_ok(&rx[SDP33_DATA_PRODUCT_ID_WORD0_OFFSET]) ||
        !sdp33_word_crc_ok(&rx[SDP33_DATA_PRODUCT_ID_WORD1_OFFSET]))
    {
        sensor->state = SDP33_CRC_ERROR;
        return false;
    }

    uint32_t product_id =
        ((uint32_t)sensor_be16_to_u16(&rx[SDP33_DATA_PRODUCT_ID_WORD0_OFFSET]) << 16U) |
        sensor_be16_to_u16(&rx[SDP33_DATA_PRODUCT_ID_WORD1_OFFSET]);

    if ((product_id & SDP33_CONFIG_PRODUCT_ID_MASK) != SDP33_CONFIG_PRODUCT_ID_EXPECTED_PREFIX)
    {
        sensor->state = SDP33_CONFIG_FAILED;
        return false;
    }

    return true;
}

/*
 * Function: sdp33_process_reading
 * General role:
 *   Converts raw SDP33 differential pressure and temperature values into
 *   engineering units and stores them in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   pressure_counts_raw - Raw signed differential-pressure counts.
 *   temperature_counts_raw - Raw signed temperature counts.
 *   pressure_scale_factor_raw - Raw differential-pressure scale factor.
 *
 */
static void sdp33_process_reading(sdp33_sensor_t *sensor,
                                  int16_t pressure_counts_raw,
                                  int16_t temperature_counts_raw,
                                  int16_t pressure_scale_factor_raw)
{
    sensor->differential_pressure_pa =
        (double)pressure_counts_raw / (double)pressure_scale_factor_raw;
    sensor->temperature_c =
        (double)temperature_counts_raw / SDP33_CAL_TEMPERATURE_COUNTS_PER_C;
}

/*
 * Function: sdp33_apply_filters
 * General role:
 *   Runs the SDP33 filters and reports any short strike events found during
 *   the current update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void sdp33_apply_filters(sdp33_sensor_t *sensor)
{
    sensor_filter_event_t differential_pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    sensor->differential_pressure_pa =
        sensor_filter_update_value_with_event(&sensor->differential_pressure_filter,
                                              sensor->differential_pressure_pa,
                                              &differential_pressure_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "SDP33",
                                      "diff_pressure_pa",
                                      &sensor->differential_pressure_filter,
                                      differential_pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "SDP33",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

/*
 * Function: sdp33_init
 * General role:
 *   Clears the sensor object, stores shared protocol handles, verifies the
 *   product identifier, and starts continuous differential-pressure
 *   measurement with smart averaging.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for SDP33 communication.
 *   uart - Open UART handle used for SDP33 logging.
 *
 */
void sdp33_init(sdp33_sensor_t *sensor, I2C_Handle i2c_handle, UART2_Handle uart_handle)
{
    uint8_t command[SDP33_CMD_WRITE_LENGTH] = {0};

    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = SDP33_UNINITIALIZED;

    if (i2c == NULL)
    {
        sensor->state = SDP33_INVALID_ARG;
        return;
    }

    if (!sdp33_verify_product_id(sensor))
    {
        if (sensor->state == SDP33_UNINITIALIZED)
        {
            sensor->state = SDP33_CONFIG_FAILED;
        }
        return;
    }

    sensor_u16_to_be16(SDP33_CONFIG_CONTINUOUS_AVERAGE_DIF_PRESSURE, command);

    if (!sensor_i2c_write(i2c, SDP33_I2C_ADDR, command, SDP33_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = SDP33_I2C_ERROR;
        return;
    }

    /*
     * The first result is available after 8 ms; waiting longer here lets the
     * main loop's first read start from a stable continuous-measurement state.
     */
    usleep(SDP33_CONFIG_STARTUP_WAIT_US);

    sensor->state = SDP33_OK;
}

/*
 * Function: sdp33_read_calib
 * General role:
 *   Reads the latest continuous-measurement SDP33 result frame, validates its
 *   CRC words, and stores calibrated differential pressure and temperature.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void sdp33_read_calib(sdp33_sensor_t *sensor)
{
    uint8_t rx[SDP33_CONFIG_DATA_READ_LENGTH] = {0};
    if (sensor == NULL)
    {
        return;
    }

    sensor->differential_pressure_pa = 0.0;
    sensor->temperature_c = 0.0;
    sensor->state = SDP33_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    if (!sensor_i2c_read(i2c, SDP33_I2C_ADDR, NULL, EMPTY_WRITE, rx, SDP33_CONFIG_DATA_READ_LENGTH))
    {
        sensor->state = SDP33_I2C_ERROR;
        return;
    }

    if (!sdp33_word_crc_ok(&rx[SDP33_DATA_PRESSURE_OFFSET]) ||
        !sdp33_word_crc_ok(&rx[SDP33_DATA_TEMPERATURE_OFFSET]) ||
        !sdp33_word_crc_ok(&rx[SDP33_DATA_SCALE_FACTOR_OFFSET]))
    {
        sensor->state = SDP33_CRC_ERROR;
        return;
    }

    int16_t pressure_counts_raw = (int16_t)sensor_be16_to_u16(&rx[SDP33_DATA_PRESSURE_OFFSET]);
    int16_t temperature_counts_raw = (int16_t)sensor_be16_to_u16(&rx[SDP33_DATA_TEMPERATURE_OFFSET]);
    int16_t pressure_scale_factor_counts = (int16_t)sensor_be16_to_u16(&rx[SDP33_DATA_SCALE_FACTOR_OFFSET]);


    if (sdp33_pressure_scale_factor_override == true)
    {
        pressure_scale_factor_counts = SDP33_CAL_PRESSURE_SCALE_FACTOR_FIXED;
    }

    if (pressure_scale_factor_counts == 0)
    {
        sensor->state = SDP33_CONFIG_FAILED;
        return;
    }

    sdp33_process_reading(sensor, pressure_counts_raw, temperature_counts_raw, pressure_scale_factor_counts);
    sensor->state = SDP33_OK;
    sdp33_apply_filters(sensor);
}

/*
 * Function: sdp33_log
 * General role:
 *   Formats and prints the latest SDP33 state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void sdp33_log(sdp33_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if (sensor->state != SDP33_OK)
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "SDP33",
                 SENSOR_STATE_WIDTH, sdp33_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char differential_pressure_pa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(differential_pressure_pa_text, SENSOR_DATA_TEXT_BUFFER_SIZE,
                              sensor->differential_pressure_pa);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);

    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "SDP33",
             SENSOR_STATE_WIDTH, sdp33_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "diff_pressure_pa",
             SENSOR_DATA_VALUE_WIDTH, differential_pressure_pa_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text);
    uart_helper_write_line(uart, sensor->log_buffer);
}
