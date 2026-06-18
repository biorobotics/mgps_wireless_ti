/*
 * File summary:
 *   This file owns HTU20D sensor communication, state handling, conversion,
 *   and UART logging.
 *
 * Related files:
 *   sensors/htu20d.h - Declares the HTU20D sensor structure and public APIs.
 *   empty.c - Calls the HTU20D read/log functions in the application loop.
 */

#include "htu20d.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <math.h>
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

#define HTU20D_CMD_WRITE_LENGTH                      1U
#define HTU20D_CMD_TEMPERATURE_HOLD                  0xE3U
#define HTU20D_CMD_HUMIDITY_HOLD                     0xE5U
#define HTU20D_CMD_TEMPERATURE_NO_HOLD               0xF3U
#define HTU20D_CMD_HUMIDITY_NO_HOLD                  0xF5U
#define HTU20D_CMD_RESET                             0xFEU

#define HTU20D_CONFIG_STARTUP_WAIT_US                15000U
#define HTU20D_CONFIG_RESET_WAIT_US                  15000U

#define HTU20D_DATA_READ_LENGTH                      3U
#define HTU20D_DATA_WORD_LENGTH                      2U
#define HTU20D_DATA_MSB_OFFSET                       0U
#define HTU20D_DATA_LSB_OFFSET                       1U
#define HTU20D_DATA_CRC_OFFSET                       2U
#define HTU20D_DATA_STATUS_MASK                      0x03U
#define HTU20D_DATA_STATUS_TYPE_MASK                 0x02U
#define HTU20D_DATA_STATUS_TEMPERATURE               0x00U
#define HTU20D_DATA_STATUS_HUMIDITY                  0x02U
#define HTU20D_DATA_STATUS_SHORT_CIRCUIT             0x03U
#define HTU20D_DATA_SIGNAL_MASK                      0xFFFCU
#define HTU20D_DATA_OPEN_CIRCUIT_WORD                0x0000U

#define HTU20D_CRC_INIT                              0x00U
#define HTU20D_CRC_MSB_MASK                          0x80U
#define HTU20D_CRC_POLYNOMIAL                        0x31U

#define HTU20D_CAL_RAW_COUNTS_DIVISOR                65536.0
#define HTU20D_CAL_RELATIVE_HUMIDITY_OFFSET_PERCENT  (-6.0)
#define HTU20D_CAL_RELATIVE_HUMIDITY_SPAN_PERCENT    125.0
#define HTU20D_CAL_TEMPERATURE_OFFSET_C              (-46.85)
#define HTU20D_CAL_TEMPERATURE_SPAN_C                175.72
#define HTU20D_CAL_DEW_POINT_A                       8.1332
#define HTU20D_CAL_DEW_POINT_B                       1762.39
#define HTU20D_CAL_DEW_POINT_C                       235.66
#define HTU20D_CAL_RELATIVE_HUMIDITY_PERCENT_MAX     100.0

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: htu20d_state_to_text
 * General role:
 *   Converts an HTU20D state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal HTU20D state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *htu20d_state_to_text(htu20d_state_t state)
{
    switch (state)
    {
        case HTU20D_OK:
            return "OK";
        case HTU20D_CRC_ERROR:
            return "CRC_ERROR";
        case HTU20D_I2C_ERROR:
            return "I2C_ERROR";
        case HTU20D_OPEN_CIRCUIT_STATE:
            return "OPEN_CIRCUIT_STATE";
        case HTU20D_SHORT_CIRCUIT_STATE:
            return "SHORT_CIRCUIT_STATE";
        case HTU20D_DATA_TYPE_MISMATCH:
            return "DATA_TYPE_MISMATCH";
        case HTU20D_INVALID_ARG:
            return "INVALID_ARG";
        case HTU20D_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: htu20d_crc8
 * General role:
 *   Calculates the Sensirion CRC-8 used to protect the 16-bit HTU20D word.
 *
 * Parameters:
 *   data - Pointer to the bytes covered by the checksum.
 *   length - Number of bytes to process.
 *
 * Returns:
 *   Computed CRC byte.
 */
static uint8_t htu20d_crc8(const uint8_t *data, size_t length)
{
    uint8_t crc = HTU20D_CRC_INIT;

    for (size_t i = 0U; i < length; ++i)
    {
        crc ^= data[i];

        for (uint8_t bit = 0U; bit < 8U; ++bit)
        {
            if ((crc & HTU20D_CRC_MSB_MASK) != 0U)
            {
                crc = (uint8_t)((crc << 1U) ^ HTU20D_CRC_POLYNOMIAL);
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
 * Function: htu20d_word_crc_ok
 * General role:
 *   Checks the CRC byte associated with one HTU20D 16-bit word.
 *
 * Parameters:
 *   word_with_crc - Pointer to a 3-byte tuple: MSB, LSB, CRC.
 *
 * Returns:
 *   true when the checksum matches, otherwise false.
 */
static bool htu20d_word_crc_ok(const uint8_t *word_with_crc)
{
    if (word_with_crc == NULL)
    {
        return false;
    }

    return (htu20d_crc8(word_with_crc, HTU20D_DATA_WORD_LENGTH) ==
            word_with_crc[HTU20D_DATA_CRC_OFFSET]);
}

/*
 * Function: htu20d_status_to_state
 * General role:
 *   Maps the diagnostic raw word and status bits into the public state enum.
 *
 * Parameters:
 *   raw_word - Raw 16-bit word before status-bit masking.
 *
 * Returns:
 *   HTU20D state for the raw diagnostic condition.
 */
static htu20d_state_t htu20d_status_to_state(uint16_t raw_word)
{
    if (raw_word == HTU20D_DATA_OPEN_CIRCUIT_WORD)
    {
        return HTU20D_OPEN_CIRCUIT_STATE;
    }

    if ((raw_word & HTU20D_DATA_STATUS_MASK) == HTU20D_DATA_STATUS_SHORT_CIRCUIT)
    {
        return HTU20D_SHORT_CIRCUIT_STATE;
    }

    return HTU20D_OK;
}

/*
 * Function: htu20d_write_read_hold
 * General role:
 *   Sends one hold-master measurement command, reads the protected 16-bit word,
 *   validates CRC and measurement type, and returns the raw word.
 *
 * Prerequisites: 
 *   command must be 0xE3 (temperature) or 0xE5 (humidity)
 *
 * Parameters:
 *   command - HTU20D hold-master measurement command (temperature or humidity).
 *   expected_status_type - Expected status type bit for the command 
                            (temperature or humidity).
 *   raw_word - Output raw 16-bit word, including status bits.
 *   state - Output state on validation failure.
 *
 * Returns:
 *   true if the command/read and validation succeeded.
 */
static bool htu20d_write_read_hold(uint8_t command,
                                   uint8_t expected_status_type,
                                   uint16_t *raw_word,
                                   htu20d_state_t *state)
{
    uint8_t rx[HTU20D_DATA_READ_LENGTH] = {0};

    if ((raw_word == NULL) || (state == NULL))
    {
        return false;
    }

    if (!sensor_i2c_write_read(i2c,
                               HTU20D_I2C_ADDR,
                               &command,
                               HTU20D_CMD_WRITE_LENGTH,
                               rx,
                               HTU20D_DATA_READ_LENGTH))
    {
        *state = HTU20D_I2C_ERROR;
        return false;
    }

    if (!htu20d_word_crc_ok(rx))
    {
        *state = HTU20D_CRC_ERROR;
        return false;
    }

    *raw_word = sensor_be16_to_u16(&rx[HTU20D_DATA_MSB_OFFSET]);

    *state = htu20d_status_to_state(*raw_word);
    if (*state != HTU20D_OK) // diagnostic status set
    {
        return false;
    }

    if ((*raw_word & HTU20D_DATA_STATUS_TYPE_MASK) != expected_status_type)
    {
        *state = HTU20D_DATA_TYPE_MISMATCH;
        return false;
    }

    return true;
}

/*
 * Function: htu20d_write_no_hold
 * General role:
 *   Sends one no-hold-master measurement command.
 *
 * Prerequisites: 
 *   command must be 0xF3 (temperature) or 0xF5 (humidity)
 *
 * Parameters:
 *   command - HTU20D no-hold-master measurement command (temperature or humidity).
 *   state - Output state on validation failure.
 *
 * Returns:
 *   true if the command succeeded.
 */
static bool htu20d_write_no_hold(uint8_t command,
                                 htu20d_state_t *state)
{
    uint8_t cmd[HTU20D_CMD_WRITE_LENGTH] = {command};

    if (!sensor_i2c_write(i2c,
                          HTU20D_I2C_ADDR,
                          cmd,
                          HTU20D_CMD_WRITE_LENGTH,
                          NULL,
                          EMPTY_READ))
    {
        *state = HTU20D_I2C_ERROR;
        return false;
    }
    return true;
}

/*
 * Function: htu20d_read_no_hold
 * General role:
 *   Sends one no-hold-master read command following a conversion period, reads 
 *   the protected 16-bit word, validates CRC and measurement type, and returns
 *   the raw word.
 *
 * Parameters:
 *   expected_status_type - Expected status type bit for the command 
                            (temperature or humidity).
 *   raw_word - Output raw 16-bit word, including status bits.
 *   state - Output state on validation failure.
 *
 * Returns:
 *   true if the command succeeded.
 */
static bool htu20d_read_no_hold(uint8_t expected_status_type,
                                uint16_t *raw_word,
                                htu20d_state_t *state)
{
    uint8_t rx[HTU20D_DATA_READ_LENGTH] = {0};

    if ((raw_word == NULL) || (state == NULL))
    {
        return false;
    }

    if (!sensor_i2c_read(i2c,
                         HTU20D_I2C_ADDR,
                         NULL,
                         EMPTY_WRITE,
                         rx,
                         HTU20D_DATA_READ_LENGTH))
    {
        *state = HTU20D_I2C_ERROR;
        return false;
    }

    if (!htu20d_word_crc_ok(rx))
    {
        *state = HTU20D_CRC_ERROR;
        return false;
    }

    *raw_word = sensor_be16_to_u16(&rx[HTU20D_DATA_MSB_OFFSET]);

    *state = htu20d_status_to_state(*raw_word);
    if (*state != HTU20D_OK) // diagnostic status set
    {
        return false;
    }

    if ((*raw_word & HTU20D_DATA_STATUS_TYPE_MASK) != expected_status_type)
    {
        *state = HTU20D_DATA_TYPE_MISMATCH;
        return false;
    }

    return true;
}

/*
 * Function: htu20d_calculate_dew_point_c
 * General role:
 *   Calculates dew point from ambient temperature and relative humidity using
 *   the constants and log10 form given in the HTU20D datasheet.
 *
 * Parameters:
 *   temperature_c - Ambient temperature in degrees Celsius.
 *   relative_humidity_percent - Relative humidity in percent.
 *
 * Returns:
 *   Dew point in degrees Celsius.
 */
static double htu20d_calculate_dew_point_c(double temperature_c,
                                           double relative_humidity_percent)
{
    double partial_pressure_mmhg;
    double actual_pressure_mmhg;
    double pressure_log10;

    // for log10 safety
    if (relative_humidity_percent <= 0.0)
    {
        return -HTU20D_CAL_DEW_POINT_C;
    }

    partial_pressure_mmhg =
        pow(10.0,
            HTU20D_CAL_DEW_POINT_A -
            (HTU20D_CAL_DEW_POINT_B /
             (temperature_c + HTU20D_CAL_DEW_POINT_C)));
    actual_pressure_mmhg =
        (relative_humidity_percent / HTU20D_CAL_RELATIVE_HUMIDITY_PERCENT_MAX) *
        partial_pressure_mmhg;
    pressure_log10 = log10(actual_pressure_mmhg);

    return
        (HTU20D_CAL_DEW_POINT_B /
         (HTU20D_CAL_DEW_POINT_A - pressure_log10)) -
        HTU20D_CAL_DEW_POINT_C;
}

/*
 * Function: htu20d_process_reading
 * General role:
 *   Converts raw HTU20D temperature and humidity words into engineering units
 *   and stores them in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   temperature_word_raw - Raw 16-bit temperature word including status bits.
 *   humidity_word_raw - Raw 16-bit humidity word including status bits.
 *
 */
static void htu20d_process_reading(htu20d_sensor_t *sensor,
                                   uint16_t temperature_word_raw,
                                   uint16_t humidity_word_raw)
{
    // Zero out status bits 
    uint16_t temperature_counts_raw =
        temperature_word_raw & HTU20D_DATA_SIGNAL_MASK;
    uint16_t humidity_counts_raw =
        humidity_word_raw & HTU20D_DATA_SIGNAL_MASK;

    sensor->temperature_c =
        HTU20D_CAL_TEMPERATURE_OFFSET_C +
        ((double)temperature_counts_raw *
         HTU20D_CAL_TEMPERATURE_SPAN_C /
         HTU20D_CAL_RAW_COUNTS_DIVISOR);

    sensor->relative_humidity_percent =
        HTU20D_CAL_RELATIVE_HUMIDITY_OFFSET_PERCENT +
        ((double)humidity_counts_raw *
         HTU20D_CAL_RELATIVE_HUMIDITY_SPAN_PERCENT /
         HTU20D_CAL_RAW_COUNTS_DIVISOR);

    sensor->dew_point_c =
        htu20d_calculate_dew_point_c(sensor->temperature_c,
                                     sensor->relative_humidity_percent);
}

/*
 * Function: htu20d_apply_filters
 * General role:
 *   Runs the HTU20D filters, then recomputes dew point from filtered humidity
 *   and temperature values.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 */
static void htu20d_apply_filters(htu20d_sensor_t *sensor)
{
    sensor_filter_event_t humidity_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    sensor->relative_humidity_percent =
        sensor_filter_update_value_with_event(&sensor->relative_humidity_filter,
                                              sensor->relative_humidity_percent,
                                              &humidity_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);
    sensor->dew_point_c =
        htu20d_calculate_dew_point_c(sensor->temperature_c,
                                     sensor->relative_humidity_percent);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HTU20D",
                                      "humidity_percent",
                                      &sensor->relative_humidity_filter,
                                      humidity_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HTU20D",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

/*
 * Function: htu20d_init
 * General role:
 *   Initializes an HTU20D sensor object with protocol handles and default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for HTU20D communication.
 *   uart - Open UART handle used for HTU20D logging.
 *
 */
void htu20d_init(htu20d_sensor_t *sensor,
                 I2C_Handle i2c_handle,
                 UART2_Handle uart_handle)
{
    uint8_t command = HTU20D_CMD_RESET;

    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = HTU20D_UNINITIALIZED;

    if (i2c == NULL)
    {
        sensor->state = HTU20D_INVALID_ARG;
        return;
    }

    usleep(HTU20D_CONFIG_STARTUP_WAIT_US);

    if (!sensor_i2c_write(i2c, HTU20D_I2C_ADDR, &command, HTU20D_CMD_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HTU20D_I2C_ERROR;
        return;
    }

    usleep(HTU20D_CONFIG_RESET_WAIT_US);
    sensor->state = HTU20D_OK;
}

/*
 * Function: htu20d_read_calib
 * General role:
 *   Reads ready temperature measurement triggered in previous write_temp call, 
 *   triggers one blocking hold-master humidity measurement, validates CRC/status, 
 *   converts both values, and updates the sensor filters.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void htu20d_read_calib(htu20d_sensor_t *sensor)
{
    uint16_t temperature_word_raw = 0U;
    uint16_t humidity_word_raw = 0U;
    htu20d_state_t read_state = HTU20D_INVALID_ARG;

    if (sensor == NULL)
    {
        return;
    }

    sensor->relative_humidity_percent = 0.0;
    sensor->temperature_c = 0.0;
    sensor->dew_point_c = 0.0;
    sensor->state = HTU20D_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    // Read temperature measurement triggered in previous cycle
    if (!htu20d_read_no_hold(HTU20D_DATA_STATUS_TEMPERATURE,
                             &temperature_word_raw,
                             &read_state))
    {
        sensor->state = read_state;
        return;
    }

    // Trigger and read humidity measurement
    if (!htu20d_write_read_hold(HTU20D_CMD_HUMIDITY_HOLD,
                                HTU20D_DATA_STATUS_HUMIDITY,
                                &humidity_word_raw,
                                &read_state))
    {
        sensor->state = read_state;
        return;
    }

    htu20d_process_reading(sensor, temperature_word_raw, humidity_word_raw);
    sensor->state = HTU20D_OK;
    htu20d_apply_filters(sensor);
}

/*
 * Function: htu20d_write_temp
 * General role:
 *   Sends the HTU20D command that starts temperature conversion for the 
 *   next cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void htu20d_write_temp(htu20d_sensor_t *sensor)
{
    htu20d_state_t read_state = HTU20D_INVALID_ARG;

    if (sensor == NULL)
    {
        return;
    }

    if (i2c == NULL)
    {
        sensor->state = HTU20D_INVALID_ARG;
        return;
    }

    if (!htu20d_write_no_hold(HTU20D_CMD_TEMPERATURE_NO_HOLD, 
                              &read_state))
    {
        sensor->state = read_state;
        return;
    }
}

/*
 * Function: htu20d_log
 * General role:
 *   Formats and prints the latest HTU20D state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void htu20d_log(htu20d_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if (sensor->state != HTU20D_OK)
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "HTU20D",
                 SENSOR_STATE_WIDTH, htu20d_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char dew_point_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char humidity_percent_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(dew_point_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->dew_point_c);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);
    uart_helper_format_fixed3(humidity_percent_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->relative_humidity_percent);

    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "HTU20D",
             SENSOR_STATE_WIDTH, htu20d_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "dew_point_c",
             SENSOR_DATA_VALUE_WIDTH, dew_point_c_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text,
             SENSOR_DATA_LABEL_WIDTH, "humidity_percent",
             SENSOR_DATA_VALUE_WIDTH, humidity_percent_text);

    uart_helper_write_line(uart, sensor->log_buffer);
}
