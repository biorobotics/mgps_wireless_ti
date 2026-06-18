/*
 * File summary:
 *   This file owns TMP117 sensor communication, conversion, state handling,
 *   and UART logging.
 *
 * Related files:
 *   sensors/tmp117.h - Declares the TMP117 sensor structure and public APIs.
 *   empty.c - Calls TMP117 init/read/log functions in the application loop.
 */

#include "tmp117.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define SENSOR_NAME_WIDTH                   7
#define SENSOR_STATE_WIDTH                  20
#define SENSOR_DATA_LABEL_WIDTH             18
#define SENSOR_DATA_VALUE_WIDTH             8
#define SENSOR_DATA_TEXT_BUFFER_SIZE        16

#define TMP117_CONFIG_CONFIGURATION         0x01U
#define TMP117_CONFIG_TEMPERATURE_OFFSET    0x07U

#define TMP117_REGISTER_WRITE_LENGTH        3U
#define TMP117_CONFIG_FILL                  0x00U

/*
 * TMP117 configuration register bits.
 *
 * Selected configuration:
 *   HIGH_Alert[15]
 *   LOW_Alert[14]
 *   Data_Ready[13]
 *   EEPROM_Busy[12]
 *   MOD[11:10]     = 00  continuous conversion
 *   CONV[9:7]      = 000 fastest conversion cycle
 *   AVG[6:5]       = 01  8 averaged conversions
 *   T/nA[4]        = 0   alert mode selected
 *   POL[3]         = 0   alert pin active low
 *   DR/Alert[2]    = 1   ALERT pin reflects Data_Ready flag
 *   Soft_Reset[1]  = 0   
 *   Not_Used[0]
 *
 * Result:
 *   8 averaged conversions with 125 ms conversion cycle.
 */

#define TMP117_CONFIG_TARGET                        0x0024U
#define TMP117_CONFIG_TEMPERATURE_OFFSET_CLEAR      0x0000U
#define TMP117_CONFIG_TARGET_MASK                   0x0FFCU

#define TMP117_CMD_READ                             0x00U
#define TMP117_REGISTER_SELECT_LENGTH              1U
#define TMP117_DATA_READ_LENGTH                     2U

#define TMP117_DATA_STATUS_DATA_READY_MASK          0x2000U
#define TMP117_DATA_STATUS_EEPROM_BUSY_MASK         0x1000U
#define TMP117_DATA_STATUS_SHIFT_BITS               12U
#define TMP117_DATA_STATUS_MASK                     0x03U

#define TMP117_CAL_TEMPERATURE_COUNTS_PER_C        128.0

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: tmp117_state_to_text
 * General role:
 *   Converts a TMP117 state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal TMP117 state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *tmp117_state_to_text(tmp117_state_t state)
{
    switch (state)
    {
        case TMP117_OK:
            return "OK";
        case TMP117_EEPROM_BUSY:
            return "EEPROM_BUSY";
        case TMP117_DATA_READY:
            return "DATA_READY";
        case TMP117_FAULT:
            return "FAULT";
        case TMP117_CONFIG_FAILED:
            return "CONFIG_FAILED";
        case TMP117_I2C_ERROR:
            return "I2C_ERROR";
        case TMP117_INVALID_ARG:
            return "INVALID_ARG";
        case TMP117_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: tmp117_process_reading
 * General role:
 *   Converts the raw TMP117 temperature register value into engineering units
 *   and stores it in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   temperature_counts_raw - Signed raw temperature code from the TMP117.
 *
 */
static void tmp117_process_reading(tmp117_sensor_t *sensor, int16_t temperature_counts_raw)
{
    sensor->temperature_c = ((double)temperature_counts_raw) / TMP117_CAL_TEMPERATURE_COUNTS_PER_C;
}

/*
 * Function: tmp117_apply_filters
 * General role:
 *   Runs the TMP117 temperature filter and reports any short strike event
 *   found during the current update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered value should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void tmp117_apply_filters(tmp117_sensor_t *sensor)
{
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;

    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "TMP117",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

/*
 * Function: tmp117_init
 * General role:
 *   Initializes a TMP117 sensor object with protocol handles and default
 *   state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for TMP117 communication.
 *   uart - Open UART handle used for TMP117 logging.
 *
 */
void tmp117_init(tmp117_sensor_t *sensor,
                 I2C_Handle i2c_handle,
                 UART2_Handle uart_handle)
{
    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->state = TMP117_UNINITIALIZED;

    if (i2c == NULL)
    {
        sensor->state = TMP117_INVALID_ARG;
        return;
    }

    uint8_t write_command[TMP117_REGISTER_WRITE_LENGTH] = {0};
    write_command[0] = TMP117_CONFIG_CONFIGURATION;
    sensor_u16_to_be16(TMP117_CONFIG_TARGET, &write_command[1]);
    if (!sensor_i2c_write(i2c, TMP117_I2C_ADDR, write_command, TMP117_REGISTER_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }

    uint8_t read_command[TMP117_REGISTER_SELECT_LENGTH] = {TMP117_CONFIG_CONFIGURATION};
    uint8_t rx[TMP117_DATA_READ_LENGTH] = {0};
    if (!sensor_i2c_write_read(i2c, TMP117_I2C_ADDR, read_command, TMP117_REGISTER_SELECT_LENGTH, rx, sizeof(rx)))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }

    uint16_t config_readback = sensor_be16_to_u16(rx);

    if ((config_readback & TMP117_CONFIG_TARGET_MASK) !=
        (TMP117_CONFIG_TARGET & TMP117_CONFIG_TARGET_MASK))
    {
        sensor->state = TMP117_CONFIG_FAILED;
        return;
    }

    /*
     * Clear the TMP117 runtime temperature-offset register so hidden factory or
     * previously programmed system calibration does not shift the measurement.
     * The datasheet specifies this register uses the same 7.8125 mC/LSB format
     * as the temperature result and is added to the reported temperature.
     */
    write_command[0] = TMP117_CONFIG_TEMPERATURE_OFFSET;
    sensor_u16_to_be16(TMP117_CONFIG_TEMPERATURE_OFFSET_CLEAR, &write_command[1]);
    if (!sensor_i2c_write(i2c, TMP117_I2C_ADDR, write_command, TMP117_REGISTER_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }

    read_command[0] = TMP117_CONFIG_TEMPERATURE_OFFSET;
    if (!sensor_i2c_write_read(i2c, TMP117_I2C_ADDR, read_command, TMP117_REGISTER_SELECT_LENGTH, rx, sizeof(rx)))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }

    uint16_t temp_offset_readback = sensor_be16_to_u16(rx);

    if (temp_offset_readback != TMP117_CONFIG_TEMPERATURE_OFFSET_CLEAR)
    {
        sensor->state = TMP117_CONFIG_FAILED;
        return;
    }

    sensor->state = TMP117_OK;
}

/*
 * Function: tmp117_read_calib
 * General role:
 *   Reads one TMP117 sample over I2C and updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void tmp117_read_calib(tmp117_sensor_t *sensor)
{
    if (sensor == NULL)
    {
        return;
    }

    sensor->temperature_c = 0.0;
    sensor->state = TMP117_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    uint8_t rx[TMP117_DATA_READ_LENGTH] = {0};
    uint8_t read_command[TMP117_REGISTER_SELECT_LENGTH] = {TMP117_CONFIG_CONFIGURATION};

    /* Read config first so status bits and temperature come from the same cycle. */
    if (!sensor_i2c_write_read(i2c,
                               TMP117_I2C_ADDR,
                               read_command,
                               TMP117_REGISTER_SELECT_LENGTH,
                               rx,
                               TMP117_DATA_READ_LENGTH))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }

    uint16_t config_raw = sensor_be16_to_u16(rx);
    uint16_t status_bits = (config_raw >> TMP117_DATA_STATUS_SHIFT_BITS) & TMP117_DATA_STATUS_MASK;

    read_command[0] = TMP117_CMD_READ;

    if (!sensor_i2c_write_read(i2c,
                               TMP117_I2C_ADDR,
                               read_command,
                               TMP117_REGISTER_SELECT_LENGTH,
                               rx,
                               TMP117_DATA_READ_LENGTH))
    {
        sensor->state = TMP117_I2C_ERROR;
        return;
    }
    status_bits = TMP117_OK;
    int16_t temperature_counts_raw = (int16_t)sensor_be16_to_u16(rx);

    tmp117_process_reading(sensor, temperature_counts_raw);
    sensor->state = (tmp117_state_t)status_bits;
    tmp117_apply_filters(sensor);
}

void tmp117_log(tmp117_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state != TMP117_OK) &&
        (sensor->state != TMP117_DATA_READY) &&
        (sensor->state != TMP117_EEPROM_BUSY))
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "TMP117",
                 SENSOR_STATE_WIDTH, tmp117_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);

    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "TMP117",
             SENSOR_STATE_WIDTH, tmp117_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text);

    uart_helper_write_line(uart, sensor->log_buffer);
}
