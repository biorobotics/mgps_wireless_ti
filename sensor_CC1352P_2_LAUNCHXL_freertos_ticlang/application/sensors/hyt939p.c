/*
 * File summary:
 *   This file owns HYT939P sensor communication, conversion, state handling,
 *   configuration, and UART logging.
 *
 * Related files:
 *   sensors/hyt939p.h - Declares the HYT939P sensor structure and public APIs.
 *   empty.c - Calls HYT939P read/write and log functions in the application loop.
 */

#include "hyt939p.h"
#include "sensor_bytes.h"
#include "../uart_helper.h"
#include "ti_drivers_config.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <ti/devices/DeviceFamily.h>
#include DeviceFamily_constructPath(driverlib/ioc.h)
#include <ti/drivers/GPIO.h>
#include <ti/drivers/i2c/I2CCC26XX.h>

#define SENSOR_NAME_WIDTH                           7
#define SENSOR_STATE_WIDTH                          20
#define SENSOR_DATA_LABEL_WIDTH                     18
#define SENSOR_DATA_VALUE_WIDTH                     8
#define SENSOR_DATA_TEXT_BUFFER_SIZE                16

#define HYT939P_CONFIG_ACK_LENGTH                   1U
#define HYT939P_CONFIG_WRITE_LENGTH                 3U
#define HYT939P_CONFIG_READ_LENGTH                  3U

#define HYT939P_CONFIG_ACK                          0x81U
#define HYT939P_CONFIG_START                        0xA0U
#define HYT939P_CONFIG_READ_ADDRESS                 0x1CU
#define HYT939P_CONFIG_WRITE_ADDRESS                0x5CU
#define HYT939P_CONFIG_END                          0x80U
#define HYT939P_CONFIG_FILL                         0x0000U

#define HYT939P_CONFIG_RESET_GPIO                   7U

#define HYT939P_CONFIG_RESET_WAIT_US                1000000U
#define HYT939P_CONFIG_RESET_GRACE_WAIT_US          5000U
#define HYT939P_CONFIG_WRITE_WAIT_US                120U
#define HYT939P_CONFIG_EEPROM_WRITE_WAIT_US         12000U

#define HYT939P_CONFIG_ADDRESS_MASK                 0x7FU
#define HYT939P_CONFIG_RESERVED_BIT7_MASK           0x80U

#define HYT939P_CMD_BITBANG_DELAY_US                10U

#define HYT939P_DATA_READ_LENGTH                    4U
#define HYT939P_DATA_HUMIDITY_MSB_OFFSET            0U
#define HYT939P_DATA_HUMIDITY_LSB_OFFSET            1U
#define HYT939P_DATA_TEMPERATURE_MSB_OFFSET         2U
#define HYT939P_DATA_TEMPERATURE_LSB_OFFSET         3U

#define HYT939P_DATA_STATUS_SHIFT_BITS              6U
#define HYT939P_DATA_STATUS_MASK                    0x03U

#define HYT939P_DATA_HUMIDITY_SHIFT_BITS            8U
#define HYT939P_DATA_HUMIDITY_HIGH_MASK             0x3FU
#define HYT939P_DATA_HUMIDITY_MASK                  0x3FFFU
#define HYT939P_DATA_TEMPERATURE_HIGH_SHIFT_BITS    6U
#define HYT939P_DATA_TEMPERATURE_LOW_SHIFT_BITS     2U
#define HYT939P_DATA_TEMPERATURE_MASK               0x3FFFU

#define HYT939P_CAL_RAW_14BIT_COUNTS_MAX            16383.0
#define HYT939P_CAL_RELATIVE_HUMIDITY_PERCENT_MAX   100.0
#define HYT939P_CAL_TEMPERATURE_OFFSET_C            40.0
#define HYT939P_CAL_TEMPERATURE_SPAN_C              165.0

#define HYT939P_CAL_DEW_POINT_MAGNUS_B              17.625
#define HYT939P_CAL_DEW_POINT_MAGNUS_C              243.04

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Datasheet / sample-code timing:
 * - config response fetch: about 100 us
 * - EEPROM write command: about 12 ms
 *
 */
/*
 * Function: hyt939p_state_to_text
 * General role:
 *   Converts an HYT939P state enum into readable text for logging.
 *
 * Parameters:
 *   state - Internal HYT939P state value.
 *
 * Returns:
 *   Constant string describing the given state.
 */
static const char *hyt939p_state_to_text(hyt939p_state_t state)
{
    switch (state)
    {
        case HYT939P_OK:
            return "OK";
        case HYT939P_STALE:
            return "STALE";
        case HYT939P_CONFIG:
            return "CONFIG_MODE";
        case HYT939P_FAULT:
            return "FAULT";
        case HYT939P_CONFIG_FAILED:
            return "CONFIG_FAILED";
        case HYT939P_I2C_ERROR:
            return "I2C_ERROR";
        case HYT939P_INVALID_ARG:
            return "INVALID_ARG";
        case HYT939P_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

static double hyt939p_calculate_dew_point_c(double temperature_c,
                                            double relative_humidity_percent)
{
    double gamma =
        log(relative_humidity_percent / HYT939P_CAL_RELATIVE_HUMIDITY_PERCENT_MAX) +
        (HYT939P_CAL_DEW_POINT_MAGNUS_B * temperature_c) /
        (HYT939P_CAL_DEW_POINT_MAGNUS_C + temperature_c);

    return
        (HYT939P_CAL_DEW_POINT_MAGNUS_C * gamma) /
        (HYT939P_CAL_DEW_POINT_MAGNUS_B - gamma);
}

/*
 * Function: hyt939p_process_reading
 * General role:
 *   Converts raw HYT939P humidity and temperature counts into engineering
 *   units and stores them in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   humidity_counts_raw - Raw 14-bit humidity counts from the sensor frame.
 *   temperature_counts_raw - Raw 14-bit temperature counts from the sensor frame.
 *
 */
static void hyt939p_process_reading(hyt939p_sensor_t *sensor,
                                    uint16_t humidity_counts_raw,
                                    uint16_t temperature_counts_raw)
{
    sensor->relative_humidity_percent =
        ((double)humidity_counts_raw * HYT939P_CAL_RELATIVE_HUMIDITY_PERCENT_MAX) /
        HYT939P_CAL_RAW_14BIT_COUNTS_MAX;

    sensor->temperature_c =
        ((double)temperature_counts_raw * HYT939P_CAL_TEMPERATURE_SPAN_C /
         HYT939P_CAL_RAW_14BIT_COUNTS_MAX) - HYT939P_CAL_TEMPERATURE_OFFSET_C;

    sensor->dew_point_c = hyt939p_calculate_dew_point_c(sensor->temperature_c,
                                                        sensor->relative_humidity_percent);
}

/*
 * Function: hyt939p_apply_filters
 * General role:
 *   Runs the HYT939P filters, refreshes dew point from the filtered values,
 *   and reports any short strike events found during the update.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void hyt939p_apply_filters(hyt939p_sensor_t *sensor)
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
    /* Dew point should follow the filtered humidity and temperature values. */
    sensor->dew_point_c = hyt939p_calculate_dew_point_c(sensor->temperature_c,
                                                        sensor->relative_humidity_percent);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HYT939P",
                                      "humidity_percent",
                                      &sensor->relative_humidity_filter,
                                      humidity_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "HYT939P",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
}

/*
 * Function: hyt939p_i2c_gpio_delay
 * General role:
 *   Inserts the short timing delay used between manual GPIO transitions in the
 *   address-only measurement-request sequence.
 *
 * Parameters:
 *   None.
 *
 */
static void hyt939p_i2c_gpio_delay(void)
{
    // usleep(HYT939P_CMD_BITBANG_DELAY_US);
    CPUdelay(320);  // roughly 10 us at 48 MHz
}

/*
 * Function: hyt939p_i2c_gpio_write
 * General role:
 *   Drives one GPIO level during the manual I2C sequence, then waits the
 *   required hold time before the next edge.
 *
 * Parameters:
 *   pin - GPIO pin index to drive.
 *   level - Logic level to write on the selected pin.
 *
 */
static void hyt939p_i2c_gpio_write(uint_least8_t pin, unsigned int level)
{
    GPIO_write(pin, level);
    hyt939p_i2c_gpio_delay();
}

/*
 * Function: hyt939p_cmd_write
 * General role:
 *   Sends the HYT measurement-request sequence as an address-only write.
 *
 * Parameters:
 *   sensor - Sensor object containing the I2C handle and current address.
 *
 * Returns:
 *   true if the address-only write is acknowledged, otherwise false.
 */
static bool hyt939p_cmd_write(hyt939p_sensor_t *sensor)
{
    bool ok = false;
    I2CCC26XX_Object *object = i2c->object;
    I2CCC26XX_HWAttrsV1 const *hwAttrs = i2c->hwAttrs;
    uint8_t address_byte = (uint8_t)(sensor->i2c_addr << 1);

    if (SemaphoreP_pend(&(object->mutex), SemaphoreP_WAIT_FOREVER) == SemaphoreP_TIMEOUT)
    {
        return false;
    }

    Power_setConstraint(PowerCC26XX_DISALLOW_STANDBY);

    GPIO_setConfigAndMux(object->sdaPin,
                         GPIO_CFG_OUT_OD_PU | GPIO_CFG_OUT_HIGH,
                         IOC_PORT_GPIO);
    GPIO_setConfigAndMux(object->sclPin,
                         GPIO_CFG_OUT_OD_PU | GPIO_CFG_OUT_HIGH,
                         IOC_PORT_GPIO);

    hyt939p_i2c_gpio_delay();

    if ((GPIO_read(object->sdaPin) == 0U) || (GPIO_read(object->sclPin) == 0U))
    {
        goto cleanup;
    }

    /* START: SDA falls while SCL is high. */
    hyt939p_i2c_gpio_write(object->sdaPin, 1U);
    hyt939p_i2c_gpio_write(object->sclPin, 1U);
    hyt939p_i2c_gpio_write(object->sdaPin, 0U);
    hyt939p_i2c_gpio_write(object->sclPin, 0U);

    for (uint8_t mask = 0x80U; mask != 0U; mask >>= 1U)
    {
        unsigned int sda_level = ((address_byte & mask) != 0U) ? 1U : 0U;
        hyt939p_i2c_gpio_write(object->sdaPin, sda_level);
        hyt939p_i2c_gpio_write(object->sclPin, 1U);
        hyt939p_i2c_gpio_write(object->sclPin, 0U);
    }

    /* ACK bit: release SDA and sample while SCL is high. */
    hyt939p_i2c_gpio_write(object->sdaPin, 1U);
    hyt939p_i2c_gpio_write(object->sclPin, 1U);
    ok = (GPIO_read(object->sdaPin) == 0U);
    hyt939p_i2c_gpio_delay();
    hyt939p_i2c_gpio_write(object->sclPin, 0U);

    /* STOP: SDA rises while SCL is high. */
    hyt939p_i2c_gpio_write(object->sdaPin, 0U);
    hyt939p_i2c_gpio_write(object->sclPin, 1U);
    hyt939p_i2c_gpio_write(object->sdaPin, 1U);

cleanup:
    GPIO_setConfigAndMux(object->sdaPin,
                         GPIO_CFG_OUT_OD_PU | GPIO_CFG_OUT_HIGH,
                         hwAttrs->sdaPinMux);
    GPIO_setConfigAndMux(object->sclPin,
                         GPIO_CFG_OUT_OD_PU | GPIO_CFG_OUT_HIGH,
                         hwAttrs->sclPinMux);

    Power_releaseConstraint(PowerCC26XX_DISALLOW_STANDBY);
    SemaphoreP_post(&(object->mutex));

    return ok;
}

/*
 * Function: hyt939p_init
 * General role:
 *   Initializes an HYT939P sensor object with protocol handles, address, and
 *   default state.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c - Open I2C handle used for HYT939P communication.
 *   uart - Open UART handle used for HYT939P logging.
 *   i2c_addr - Current 7-bit I2C address of the HYT939P.
 *
 */
void hyt939p_init(hyt939p_sensor_t *sensor,
                  I2C_Handle i2c_handle,
                  UART2_Handle uart_handle,
                  uint8_t i2c_addr)
{
    if (sensor == NULL)
    {
        return;
    }

    memset(sensor, 0, sizeof(*sensor));

    i2c = i2c_handle;
    uart = uart_handle;
    sensor->i2c_addr = i2c_addr;
    sensor->state = HYT939P_UNINITIALIZED;

    /* Keep the dedicated config reset pin ready for one-shot address updates. */
    GPIO_setConfig(HYT939P_CONFIG_RESET_GPIO, GPIO_CFG_OUT_STD | GPIO_CFG_OUT_HIGH);
}

/*
 * Function: hyt939p_read_calib
 * General role:
 *   Reads one HYT939P sample over I2C and updates the sensor object's latest
 *   values and state.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void hyt939p_read_calib(hyt939p_sensor_t *sensor)
{
    uint8_t rx[HYT939P_DATA_READ_LENGTH] = {0};
    if (sensor == NULL)
    {
        return;
    }

    sensor->relative_humidity_percent = 0.0;
    sensor->temperature_c = 0.0;
    sensor->state = HYT939P_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    if (!sensor_i2c_read(i2c, sensor->i2c_addr, NULL, EMPTY_WRITE, rx, HYT939P_DATA_READ_LENGTH))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    uint8_t status_bits = (rx[HYT939P_DATA_HUMIDITY_MSB_OFFSET] >> HYT939P_DATA_STATUS_SHIFT_BITS) &
                          HYT939P_DATA_STATUS_MASK;
    /* Humidity uses the lower 14 bits of the first two bytes. */
    uint16_t humidity_counts_raw =
        (((((uint16_t)rx[HYT939P_DATA_HUMIDITY_MSB_OFFSET]) & HYT939P_DATA_HUMIDITY_HIGH_MASK) <<
         HYT939P_DATA_HUMIDITY_SHIFT_BITS) |
        rx[HYT939P_DATA_HUMIDITY_LSB_OFFSET]) &
        HYT939P_DATA_HUMIDITY_MASK;
    /* Temperature is packed across the next 14 valid bits. */
    uint16_t temperature_counts_raw =
        ((((uint16_t)rx[HYT939P_DATA_TEMPERATURE_MSB_OFFSET]) << HYT939P_DATA_TEMPERATURE_HIGH_SHIFT_BITS) |
         (rx[HYT939P_DATA_TEMPERATURE_LSB_OFFSET] >> HYT939P_DATA_TEMPERATURE_LOW_SHIFT_BITS)) &
        HYT939P_DATA_TEMPERATURE_MASK;

    hyt939p_process_reading(sensor, humidity_counts_raw, temperature_counts_raw);
    sensor->state = (hyt939p_state_t)status_bits;
    hyt939p_apply_filters(sensor);
}

/*
 * Function: hyt939p_write
 * General role:
 *   Sends the HYT939P measurement request so the next read returns a fresh
 *   sample.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 */
void hyt939p_write(hyt939p_sensor_t *sensor)
{
    if (sensor == NULL)
    {
        return;
    }

    if (i2c == NULL)
    {
        sensor->state = HYT939P_INVALID_ARG;
        return;
    }

    /* MR = write to slave with no payload */
    if (!hyt939p_cmd_write(sensor))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }
}

/*
 * Function: hyt939p_log
 * General role:
 *   Formats and prints the latest HYT939P state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void hyt939p_log(hyt939p_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state != HYT939P_OK) &&
        (sensor->state != HYT939P_STALE) &&
        (sensor->state != HYT939P_CONFIG))
    {
        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | READ_FAILED\r\n",
                 SENSOR_NAME_WIDTH, "HYT939P",
                 SENSOR_STATE_WIDTH, hyt939p_state_to_text(sensor->state));
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    char dew_point_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
    char humidity_percent_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

    uart_helper_format_fixed3(dew_point_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->dew_point_c);
    uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);
    uart_helper_format_fixed3(humidity_percent_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->relative_humidity_percent);

    /* Keep each label/value field padded so the UART columns stay aligned. */
    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s | %-*s=%*s\r\n",
             SENSOR_NAME_WIDTH, "HYT939P",
             SENSOR_STATE_WIDTH, hyt939p_state_to_text(sensor->state),
             SENSOR_DATA_LABEL_WIDTH, "dew_point_c",
             SENSOR_DATA_VALUE_WIDTH, dew_point_c_text,
             SENSOR_DATA_LABEL_WIDTH, "temperature_c",
             SENSOR_DATA_VALUE_WIDTH, temperature_c_text,
             SENSOR_DATA_LABEL_WIDTH, "humidity_percent",
             SENSOR_DATA_VALUE_WIDTH, humidity_percent_text);

    uart_helper_write_line(uart, sensor->log_buffer);
}



/*
 * Function: hyt939p_check_config_ack
 * General role:
 *   Performs a DF read and checks whether the first response byte is 0x81.
 *
 * Parameters:
 *   sensor - Sensor object to use.
 *   rx - Buffer receiving the response bytes.
 *   rx_size - Number of bytes to read back.
 *
 * Returns:
 *   true if the DF read succeeds and first byte is 0x81, otherwise false.
 */
static bool hyt939p_check_config_ack(hyt939p_sensor_t *sensor,
                                       uint8_t *rx,
                                       size_t rx_size)
{
    if ((sensor == NULL) || (rx == NULL) || (rx_size == 0U))
    {
        return false;
    }

    memset(rx, 0, rx_size);

    usleep(HYT939P_CONFIG_WRITE_WAIT_US);

    if (!sensor_i2c_read(i2c, sensor->i2c_addr, NULL, EMPTY_WRITE, rx, rx_size))
    {
        return false;
    }

    return (rx[0] == HYT939P_CONFIG_ACK);
}

/*
 * Function: hyt939p_change_i2c_address
 * General role:
 *   Runs the HYT939P config sequence that updates the 7-bit I2C address
 *   stored in the sensor's EEPROM.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   new_i2c_addr - New 7-bit I2C address to store in EEPROM bits [6:0].
 *
 */
void hyt939p_change_i2c_address(hyt939p_sensor_t *sensor, uint8_t new_i2c_addr)
{
    uint8_t rx[HYT939P_CONFIG_READ_LENGTH] = {0};
    uint8_t command[HYT939P_CONFIG_WRITE_LENGTH] = {0};

    if (sensor == NULL)
    {
        return;
    }

    if ((i2c == NULL) || (new_i2c_addr > HYT939P_CONFIG_ADDRESS_MASK))
    {
        sensor->state = HYT939P_INVALID_ARG;
        return;
    }

    /*
     * Step 1:
     * Pulse the dedicated GPIO low to force a fresh sensor restart, then
     * raise it and immediately send the config start command within the timing window.
     * Send the config start command (0xA0 00 00) within 10 ms after power-on.
     */
    GPIO_write(HYT939P_CONFIG_RESET_GPIO, 0U);
    usleep(HYT939P_CONFIG_RESET_WAIT_US);
    GPIO_write(HYT939P_CONFIG_RESET_GPIO, 1U);
    usleep(HYT939P_CONFIG_RESET_GRACE_WAIT_US);
    
    command[0] = HYT939P_CONFIG_START;
    sensor_u16_to_be16(HYT939P_CONFIG_FILL, &command[1]);
    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, HYT939P_CONFIG_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    if (!hyt939p_check_config_ack(sensor,
                                    rx,
                                    HYT939P_CONFIG_ACK_LENGTH))
    {
        sensor->state = HYT939P_CONFIG_FAILED;
        return;
    }

    /*
     * Step 2:
     * Read config register 0x1C, which includes the I2C address.
     */
    command[0] = HYT939P_CONFIG_READ_ADDRESS;
    sensor_u16_to_be16(HYT939P_CONFIG_FILL, &command[1]);
    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, HYT939P_CONFIG_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    if (!hyt939p_check_config_ack(sensor,
                                    rx,
                                    HYT939P_CONFIG_READ_LENGTH))
    {
        sensor->state = HYT939P_CONFIG_FAILED;
        return;
    }

    uint8_t config_high = rx[1];
    uint8_t config_low = rx[2];

    /*
     * Step 3:
     * Replace only bits [6:0] of low byte with the new 7-bit address.
     * Preserve bit 7.
     */
    /* Bit 7 stays untouched because it belongs to a different config flag. */
    uint8_t new_config_low = (uint8_t)((config_low & HYT939P_CONFIG_RESERVED_BIT7_MASK) |
                                       (new_i2c_addr & HYT939P_CONFIG_ADDRESS_MASK));

    command[0] = HYT939P_CONFIG_WRITE_ADDRESS;
    sensor_u16_to_be16(((uint16_t)config_high << 8) | new_config_low, &command[1]);
    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, HYT939P_CONFIG_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    usleep(HYT939P_CONFIG_EEPROM_WRITE_WAIT_US);

    if (!hyt939p_check_config_ack(sensor,
                                    rx,
                                    HYT939P_CONFIG_ACK_LENGTH))
    {
        sensor->state = HYT939P_CONFIG_FAILED;
        return;
    }

    /*
     * Step 4:
     * Re-read 0x1C to verify the new address was written correctly.
     */
    command[0] = HYT939P_CONFIG_READ_ADDRESS;
    sensor_u16_to_be16(HYT939P_CONFIG_FILL, &command[1]);
    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, HYT939P_CONFIG_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    if (!hyt939p_check_config_ack(sensor,
                                    rx,
                                    HYT939P_CONFIG_READ_LENGTH))
    {
        sensor->state = HYT939P_CONFIG_FAILED;
        return;
    }

    /* Compare only the writable 7-bit address field from the readback value. */
    if ((rx[2] & HYT939P_CONFIG_ADDRESS_MASK) !=
        (new_i2c_addr & HYT939P_CONFIG_ADDRESS_MASK))
    {
        sensor->state = HYT939P_CONFIG_FAILED;
        return;
    }

    /*
     * Step 5:
     * Exit config mode and return to normal mode.
     */
    command[0] = HYT939P_CONFIG_END;
    sensor_u16_to_be16(HYT939P_CONFIG_FILL, &command[1]);
    if (!sensor_i2c_write(i2c, sensor->i2c_addr, command, HYT939P_CONFIG_WRITE_LENGTH, NULL, EMPTY_READ))
    {
        sensor->state = HYT939P_I2C_ERROR;
        return;
    }

    sensor->i2c_addr = new_i2c_addr;
    sensor->state = HYT939P_OK;
}
