/*
 * File summary:
 *   This file owns STS41A sensor communication, conversion, CRC validation,
 *   state handling, and UART logging.
 *
 * Related files:
 *   sensors/sts41a.h - Declares the STS41A sensor structure and public APIs.
 *   empty.c - Calls STS41A init/read/log functions in the application loop.
 */

#include "sts41a.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SENSOR_NAME_WIDTH                  7
#define SENSOR_STATE_WIDTH                 20
#define SENSOR_DATA_LABEL_WIDTH            18
#define SENSOR_DATA_VALUE_WIDTH            8
#define SENSOR_DATA_TEXT_BUFFER_SIZE       16

#define STS41A_CMD_MEASURE_HIGH_PRECISION  0xFDU
#define STS41A_CMD_SOFT_RESET              0x94U

#define STS41A_CMD_WRITE_LENGTH            1U
#define STS41A_DATA_READ_LENGTH            3U
#define STS41A_DATA_CRC_LENGTH             2U
#define STS41A_DATA_TICKS_OFFSET           0U
#define STS41A_DATA_CRC_OFFSET             2U

#define STS41A_RESET_WAIT_US               1000U

#define STS41A_CRC_INIT                    0xFFU
#define STS41A_CRC_MSB_MASK                0x80U
#define STS41A_CRC_POLYNOMIAL              0x31U

#define STS41A_CAL_RAW_COUNTS_MAX          65535.0
#define STS41A_CAL_TEMPERATURE_SPAN_C      175.0
#define STS41A_CAL_TEMPERATURE_OFFSET_C    45.0

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: sts41a_state_to_text
 * General role:
 *   Converts an STS41A state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal STS41A state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *sts41a_state_to_text(sts41a_state_t state)
{
    switch (state)
    {
        case STS41A_OK:
            return "OK";
        case STS41A_CRC_ERROR:
            return "CRC_ERROR";
        case STS41A_I2C_ERROR:
            return "I2C_ERROR";
        case STS41A_INVALID_ARG:
            return "INVALID_ARG";
        case STS41A_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: sts41a_crc8
 * General role:
 *   Calculates the Sensirion CRC-8 used to protect the 16-bit STS41A word.
 *
 * Parameters:
 *   data - Pointer to the bytes covered by the checksum.
 *   length - Number of bytes to process.
 *
 * Returns:
 *   Computed CRC byte.
 */
static uint8_t sts41a_crc8(const uint8_t *data, size_t length)
{
    uint8_t crc = STS41A_CRC_INIT;
    size_t i;
    uint8_t bit;

    for (i = 0U; i < length; ++i)
    {
        crc ^= data[i];

        for (bit = 0U; bit < 8U; ++bit)
        {
            if ((crc & STS41A_CRC_MSB_MASK) != 0U)
            {
                crc = (uint8_t)((crc << 1U) ^ STS41A_CRC_POLYNOMIAL);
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
 * Function: sts41a_word_crc_ok
 * General role:
 *   Checks the CRC byte associated with one STS41A 16-bit temperature word.
 *
 * Parameters:
 *   word_with_crc - Pointer to a 3-byte tuple: MSB, LSB, CRC.
 *
 * Returns:
 *   true when the checksum matches, otherwise false.
 */
static bool sts41a_word_crc_ok(const uint8_t *word_with_crc)
{
    if (word_with_crc == NULL)
    {
        return false;
    }

    return (sts41a_crc8(word_with_crc, STS41A_DATA_CRC_LENGTH) ==
            word_with_crc[STS41A_DATA_CRC_OFFSET]);
}

/*
 * Function: sts41a_process_reading
 * General role:
 *   Converts raw STS41A temperature ticks into degrees Celsius.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   temperature_ticks_raw - Raw unsigned 16-bit temperature ticks.
 *
 */
static void sts41a_process_reading(sts41a_sensor_t *sensor,
                                   uint16_t temperature_ticks_raw)
{
    sensor->temperature_c =
        ((double)temperature_ticks_raw * STS41A_CAL_TEMPERATURE_SPAN_C /
         STS41A_CAL_RAW_COUNTS_MAX) -
        STS41A_CAL_TEMPERATURE_OFFSET_C;
}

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
 *   i2c_addr - Current 7-bit I2C address of the STS41A.
 *
 */
void sts41a_init(sts41a_sensor_t *sensor,
                 I2C_Handle i2c_handle,
                 UART2_Handle uart_handle,
                 uint8_t i2c_addr)
{
    uint8_t command[STS41A_CMD_WRITE_LENGTH] = {STS41A_CMD_SOFT_RESET};

    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->i2c_addr = i2c_addr;
    sensor->state = STS41A_UNINITIALIZED;

    if ((i2c == NULL) ||
        ((i2c_addr != STS41A_I2C_ADDR_A) && (i2c_addr != STS41A_I2C_ADDR_B)))
    {
        sensor->state = STS41A_INVALID_ARG;
        return;
    }

    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, sizeof(command), NULL, EMPTY_READ))
    {
        sensor->state = STS41A_I2C_ERROR;
        return;
    }

    usleep(STS41A_RESET_WAIT_US);
    sensor->state = STS41A_OK;
}

void sts41a_write(sts41a_sensor_t *sensor)
{
    uint8_t command[STS41A_CMD_WRITE_LENGTH] = {STS41A_CMD_MEASURE_HIGH_PRECISION};

    if (sensor == NULL)
    {
        return;
    }

    sensor->measurement_pending = false;

    if (i2c == NULL)
    {
        sensor->state = STS41A_INVALID_ARG;
        return;
    }

    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, STS41A_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = STS41A_I2C_ERROR;
        return;
    }

    sensor->measurement_pending = true;
}

/*
 * Function: sts41a_read_calib
 * General role:
 *   Takes one high-precision STS41A measurement over I2C, validates the CRC,
 *   and stores calibrated temperature.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void sts41a_read_calib(sts41a_sensor_t *sensor)
{
    uint8_t rx[STS41A_DATA_READ_LENGTH] = {0};
    uint16_t temperature_ticks_raw;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    if (sensor == NULL)
    {
        return;
    }

    sensor->temperature_c = 0.0;
    sensor->state = STS41A_INVALID_ARG;

    if ((i2c == NULL) || (!sensor->measurement_pending))
    {
        return;
    }

    if (!sensor_i2c_read(i2c, sensor->i2c_addr, NULL, EMPTY_WRITE, rx, STS41A_DATA_READ_LENGTH))
    {
        sensor->state = STS41A_I2C_ERROR;
        return;
    }

    sensor->measurement_pending = false;
    
    if (!sts41a_word_crc_ok(rx))
    {
        sensor->state = STS41A_CRC_ERROR;
        return;
    }

    temperature_ticks_raw = sensor_be16_to_u16(&rx[STS41A_DATA_TICKS_OFFSET]);
    sts41a_process_reading(sensor, temperature_ticks_raw);
    sensor->state = STS41A_OK;
    sensor->temperature_c =
    sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "STS41A",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

/*
 * Function: sts41a_log
 * General role:
 *   Formats and prints the latest STS41A state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void sts41a_log(sts41a_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if (sensor->state != STS41A_OK)
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "STS41A",
                 SENSOR_STATE_WIDTH, sts41a_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(temperature_c_text,
                              SENSOR_DATA_TEXT_BUFFER_SIZE,
                              sensor->temperature_c);

    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "STS41A",
             SENSOR_STATE_WIDTH, sts41a_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text);

    uart_helper_write_line(uart, sensor->log_buffer);
}
