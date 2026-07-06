/*
 * File summary:
 *   This file owns BME690 forced-mode configuration, compensation, state
 *   handling, and UART logging.
 *
 * Related files:
 *   sensors/bme690.h - Declares the BME690 sensor structure and public APIs.
 *   empty.c - Calls BME690 init/write/read/log functions in the application loop.
 */

#include "bme690.h"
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

#define BME690_REG_LENGTH                       1U

#define BME690_CONFIG_FILLER                    0U
#define BME690_CONFIG_RESET_ADDR                0xE0U
#define BME690_CONFIG_MEAS_STATUS_ADDR_0        0x1DU
#define BME690_CONFIG_CTRL_GAS_ADDR_0           0x70U
#define BME690_CONFIG_CTRL_GAS_ADDR_1           0x71U
#define BME690_CONFIG_CTRL_HUM_ADDR             0x72U
#define BME690_CONFIG_CTRL_MEAS_ADDR            0x74U
#define BME690_CONFIG_FILTER_ADDR               0x75U
#define BME690_CONFIG_RES_HEAT_ADDR_0           0x5AU
#define BME690_CONFIG_GAS_WAIT_ADDR_0           0x64U
#define BME690_CONFIG_CHIP_ID_EXPECTED_VALUE    0x61U
#define BME690_CONFIG_VARIANT_ID_EXPECTED_VALUE 0x02U
#define BME690_CONFIG_RESET_WAIT_US             3000U

#define BME690_CAL_COEFFICIENT_BLOCK0_START     0x8AU
#define BME690_CAL_COEFFICIENT_BLOCK0_LENGTH    23U
#define BME690_CAL_COEFFICIENT_BLOCK1_START     0xE1U
#define BME690_CAL_COEFFICIENT_BLOCK1_LENGTH    14U
#define BME690_CAL_HEATER_TARGET_TEMP_C         300U
#define BME690_CAL_AMBIENT_TEMP_C               25
#define BME690_CAL_HEATER_BASE_OFFSET           49.0
#define BME690_CAL_HEATER_SLOPE_DIVISOR         32768.0
#define BME690_CAL_HEATER_SLOPE_SCALE           0.0005
#define BME690_CAL_HEATER_SLOPE_OFFSET          0.00235
#define BME690_CAL_HEATER_G3_DIVISOR            1024.0
#define BME690_CAL_HEATER_RANGE_BASE            4.0
#define BME690_CAL_HEATER_VALUE_SCALE           0.002
#define BME690_CAL_HEATER_OUTPUT_SCALE          3.4
#define BME690_CAL_HEATER_OUTPUT_OFFSET         25.0
#define BME690_CAL_HEATER_REGISTER_MAX          255.0
#define BME690_CAL_TEMPERATURE_ADC_SCALE        16.0
#define BME690_CAL_TEMPERATURE_CAL1_SCALE       256.0
#define BME690_CAL_DIVISOR_2_POW_30             1073741824.0
#define BME690_CAL_DIVISOR_2_POW_48             281474976710656.0
#define BME690_CAL_DIVISOR_2_POW_6              64.0
#define BME690_CAL_DIVISOR_2_POW_3              8.0
#define BME690_CAL_DIVISOR_2_POW_8              256.0
#define BME690_CAL_DIVISOR_2_POW_15             32768.0
#define BME690_CAL_DIVISOR_2_POW_20             1048576.0
#define BME690_CAL_DIVISOR_2_POW_29             536870912.0
#define BME690_CAL_DIVISOR_2_POW_32             4294967296.0
#define BME690_CAL_DIVISOR_2_POW_37             137438953472.0
#define BME690_CAL_DIVISOR_2_POW_49             562949953421312.0
#define BME690_CAL_DIVISOR_2_POW_65             36893488147419103232.0
#define BME690_CAL_PRESSURE_CAL_OFFSET          16384.0
#define BME690_CAL_PRESSURE_OUTPUT_PA_TO_KPA    1000.0
#define BME690_CAL_HUMIDITY_TEMP_SCALE          5120.0
#define BME690_CAL_HUMIDITY_TEMP_OFFSET         76800.0
#define BME690_CAL_HUMIDITY_CAL1_SCALE          64.0
#define BME690_CAL_HUMIDITY_CAL2_DIVISOR        16384.0
#define BME690_CAL_HUMIDITY_CAL5_DIVISOR        65536.0
#define BME690_CAL_HUMIDITY_CAL34_DIVISOR       67108864.0
#define BME690_CAL_HUMIDITY_CAL6_DIVISOR        524288.0
#define BME690_CAL_RELATIVE_HUMIDITY_MIN        0.0
#define BME690_CAL_RELATIVE_HUMIDITY_MAX        100.0
#define BME690_CAL_GAS_RANGE_BASE               262144UL
#define BME690_CAL_GAS_ADC_OFFSET               512
#define BME690_CAL_GAS_ADC_SCALE                3
#define BME690_CAL_GAS_ADC_BASE                 4096
#define BME690_CAL_GAS_RESISTANCE_SCALE         1000000.0

#define BME690_CMD_LENGTH                       2U
#define BME690_CMD_RESET                        0xB6U
#define BME690_CMD_HUMIDITY_OVERSAMPLING_1X     0x01U
#define BME690_CMD_TEMPERATURE_OVERSAMPLING_2X  0x02U
#define BME690_CMD_PRESSURE_OVERSAMPLING_16X    0x05U
#define BME690_CMD_FILTER_OFF                   0x00U
#define BME690_CMD_RUN_GAS                      0x20U
#define BME690_CMD_NB_CONV_0                    0x00U
#define BME690_CMD_SLEEP_MODE                   0x00U
#define BME690_CMD_FORCED_MODE                  0x01U
#define BME690_CMD_HEATER_ENABLE                0x00U
#define BME690_CMD_GAS_WAIT_100_MS              0x59U
#define BME690_CMD_CTRL_MEAS_SLEEP              0x50U
#define BME690_CMD_CTRL_MEAS_FORCED             0x51U


#define BME690_DATA_STATUS_NEW_DATA_MASK        0x80U
#define BME690_DATA_STATUS_GAS_MEASURING_MASK   0x40U
#define BME690_DATA_STATUS_MEASURING_MASK       0x20U

#define BME690_DATA_GAS_VALID_MASK              0x20U
#define BME690_DATA_HEAT_STABLE_MASK            0x10U
#define BME690_DATA_GAS_RANGE_MASK              0x0FU
#define BME690_DATA_GAS_ADC_LSB_MASK            0xC0U

#define BME690_DATA_FRAME_LENGTH                17U
#define BME690_DATA_STATUS_OFFSET               0U
#define BME690_DATA_PRESSURE_MSB_OFFSET         2U
#define BME690_DATA_TEMPERATURE_MSB_OFFSET      5U
#define BME690_DATA_HUMIDITY_MSB_OFFSET         8U
#define BME690_DATA_GAS_MSB_OFFSET              15U
#define BME690_DATA_GAS_LSB_OFFSET              16U

static I2C_Handle i2c = NULL;
static UART2_Handle uart = NULL;

/*
 * Function: bme690_state_to_text
 * General role:
 *   Converts a BME690 state enum into readable text for UART logging.
 *
 * Parameters:
 *   state - Internal BME690 state value.
 *
 * Returns:
 *   Constant string describing the given state.
 *
 */
static const char *bme690_state_to_text(bme690_state_t state)
{
    switch (state)
    {
        case BME690_OK:
            return "OK";
        case BME690_NO_NEW_DATA:
            return "NO_NEW_DATA";
        case BME690_MEASURING:
            return "MEASURING";
        case BME690_GAS_INVALID:
            return "GAS_INVALID";
        case BME690_HEATER_UNSTABLE:
            return "HEATER_UNSTABLE";
        case BME690_CONFIG_FAILED:
            return "CONFIG_FAILED";
        case BME690_I2C_ERROR:
            return "I2C_ERROR";
        case BME690_INVALID_ARG:
            return "INVALID_ARG";
        case BME690_UNINITIALIZED:
        default:
            return "UNINITIALIZED";
    }
}

/*
 * Function: bme690_calculate_res_heat
 * General role:
 *   Converts a target heater temperature into the register value used by
 *   the BME690 gas-heater hardware.
 *
 * Parameters:
 *   sensor - Sensor object that already contains the gas-heater calibration constants.
 *   target_temp_c - Desired heater target temperature in degrees Celsius.
 *   ambient_temp_c - Estimated ambient temperature in degrees Celsius.
 *
 * Returns:
 *   Heater register value clamped to the sensor's 8-bit register range.
 *
 */
static uint8_t bme690_calculate_res_heat(const bme690_sensor_t *sensor,
                                         uint16_t target_temp_c,
                                         int8_t ambient_temp_c)
{
    double heater_base_term;
    double heater_slope_term;
    double ambient_correction_term;
    double heater_target_term;
    double heater_compensated_term;
    double heater_register_value;

    heater_base_term = ((double)sensor->gas_cal_1 / BME690_CAL_TEMPERATURE_ADC_SCALE) +
                       BME690_CAL_HEATER_BASE_OFFSET;
    heater_slope_term = (((double)sensor->gas_cal_2 / BME690_CAL_HEATER_SLOPE_DIVISOR) *
                         BME690_CAL_HEATER_SLOPE_SCALE) + BME690_CAL_HEATER_SLOPE_OFFSET;
    ambient_correction_term = (double)sensor->gas_cal_3 / BME690_CAL_HEATER_G3_DIVISOR;
    heater_target_term = heater_base_term * (1.0 + (heater_slope_term * (double)target_temp_c));
    heater_compensated_term = heater_target_term + (ambient_correction_term * (double)ambient_temp_c);

    heater_register_value = BME690_CAL_HEATER_OUTPUT_SCALE *
               ((heater_compensated_term *
                 (BME690_CAL_HEATER_RANGE_BASE /
                  (BME690_CAL_HEATER_RANGE_BASE + (double)sensor->heater_range_cal)) *
                 (1.0 / (1.0 + ((double)sensor->heater_value_cal * BME690_CAL_HEATER_VALUE_SCALE)))) -
                BME690_CAL_HEATER_OUTPUT_OFFSET);

    if (heater_register_value < 0.0)
    {
        return 0U;
    }

    if (heater_register_value > BME690_CAL_HEATER_REGISTER_MAX)
    {
        return 255U;
    }

    return (uint8_t)(heater_register_value + 0.5);
}

/*
 * Function: bme690_init_read_calibration_data
 * General role:
 *   Reads the factory calibration blocks from the BME690 and stores the
 *   coefficients inside the sensor object for later compensation math.
 *
 * Parameters:
 *   sensor - Sensor object that will receive the calibration values.
 *
 * Returns:
 *   true if all calibration reads succeed.
 *   false if any calibration read fails.
 *
 */
static bool bme690_init_read_calibration_data(bme690_sensor_t *sensor)
{
    uint8_t block0[BME690_CAL_COEFFICIENT_BLOCK0_LENGTH] = {0};
    uint8_t block1[BME690_CAL_COEFFICIENT_BLOCK1_LENGTH] = {0};
    uint8_t res_heat_val_raw = 0U;
    uint8_t res_heat_range_raw = 0U;

    uint8_t block0_start = BME690_CAL_COEFFICIENT_BLOCK0_START;
    uint8_t block1_start = BME690_CAL_COEFFICIENT_BLOCK1_START;
    uint8_t res_heat_val_reg = 0x00U;
    uint8_t res_heat_range_reg = 0x02U;
    if (!sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &block0_start, BME690_REG_LENGTH,
                               block0, BME690_CAL_COEFFICIENT_BLOCK0_LENGTH) ||
        !sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &block1_start, BME690_REG_LENGTH,
                               block1, BME690_CAL_COEFFICIENT_BLOCK1_LENGTH) ||
        !sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &res_heat_val_reg, BME690_REG_LENGTH,
                               &res_heat_val_raw, BME690_REG_LENGTH) ||
        !sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &res_heat_range_reg, BME690_REG_LENGTH,
                               &res_heat_range_raw, BME690_REG_LENGTH))
    {
        return false;
    }

    /* These coefficient blocks are stored little-endian and in a device-specific order. */
    sensor->temperature_cal_1 = sensor_le16_to_u16(&block1[8]);
    sensor->temperature_cal_2 = (int16_t)sensor_le16_to_u16(&block0[0]);
    sensor->temperature_cal_3 = (int8_t)block0[2];

    sensor->pressure_cal_1 = sensor_le16_to_u16(&block0[10]);
    sensor->pressure_cal_2 = (int16_t)sensor_le16_to_u16(&block0[12]);
    sensor->pressure_cal_3 = (int8_t)block0[14];
    sensor->pressure_cal_4 = (int8_t)block0[15];
    sensor->pressure_cal_5 = sensor_le16_to_u16(&block0[4]);
    sensor->pressure_cal_6 = sensor_le16_to_u16(&block0[6]);
    sensor->pressure_cal_7 = (int8_t)block0[8];
    sensor->pressure_cal_8 = (int8_t)block0[9];
    sensor->pressure_cal_9 = (int16_t)sensor_le16_to_u16(&block0[18]);
    sensor->pressure_cal_10 = (int8_t)block0[20];
    sensor->pressure_cal_11 = (int8_t)block0[21];

    sensor->humidity_cal_1 = (uint16_t)(((uint16_t)block1[2] << 4U) | (block1[1] & 0x0FU));
    sensor->humidity_cal_2 = block1[3];
    sensor->humidity_cal_3 = (int8_t)block1[5];
    sensor->humidity_cal_4 = (int8_t)block1[4];
    sensor->humidity_cal_5 = (uint16_t)(((uint16_t)block1[0] << 4U) | (block1[1] >> 4U));
    sensor->humidity_cal_6 = block1[6];

    sensor->gas_cal_1 = (int8_t)block1[12];
    sensor->gas_cal_2 = (int16_t)sensor_le16_to_u16(&block1[10]);
    sensor->gas_cal_3 = (int8_t)block1[13];
    sensor->heater_range_cal = (uint8_t)((res_heat_range_raw >> 4U) & 0x03U);
    sensor->heater_value_cal = (int8_t)res_heat_val_raw;

    return true;
}

/*
 * Function: bme690_apply_configuration
 * General role:
 *   Writes the startup configuration used by this firmware: oversampling,
 *   gas-heater settings, and sleep-mode baseline before forced conversions.
 *
 * Parameters:
 *   sensor - Sensor object that already contains calibration values used for heater setup.
 *
 * Returns:
 *   true if every configuration write succeeds.
 *   false if any configuration write fails.
 *
 */
static bool bme690_apply_configuration(bme690_sensor_t *sensor)
{
    uint8_t ctrl_hum_command[BME690_CMD_LENGTH] = {BME690_CONFIG_CTRL_HUM_ADDR, BME690_CMD_HUMIDITY_OVERSAMPLING_1X};
    uint8_t filter_command[BME690_CMD_LENGTH] = {BME690_CONFIG_FILTER_ADDR, BME690_CMD_FILTER_OFF};
    uint8_t ctrl_gas_0_command[BME690_CMD_LENGTH] = {BME690_CONFIG_CTRL_GAS_ADDR_0, BME690_CMD_HEATER_ENABLE};
    uint8_t res_heat_0_command[BME690_CMD_LENGTH] = {BME690_CONFIG_RES_HEAT_ADDR_0, BME690_CONFIG_FILLER};
    uint8_t gas_wait_0_command[BME690_CMD_LENGTH] = {BME690_CONFIG_GAS_WAIT_ADDR_0, BME690_CMD_GAS_WAIT_100_MS};
    uint8_t ctrl_gas_1_command[BME690_CMD_LENGTH] = {BME690_CONFIG_CTRL_GAS_ADDR_1, (uint8_t)(BME690_CMD_RUN_GAS | BME690_CMD_NB_CONV_0)};
    uint8_t ctrl_meas_command[BME690_CMD_LENGTH] = {BME690_CONFIG_CTRL_MEAS_ADDR, BME690_CMD_CTRL_MEAS_SLEEP};

    res_heat_0_command[1] = bme690_calculate_res_heat(sensor,
                                           BME690_CAL_HEATER_TARGET_TEMP_C,
                                           BME690_CAL_AMBIENT_TEMP_C);

    return sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            ctrl_hum_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            filter_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            ctrl_gas_0_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           /* res_heat_0 and gas_wait_0 define the heater target and how long it runs. */
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            res_heat_0_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            gas_wait_0_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            ctrl_gas_1_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ) &&
           sensor_i2c_write(i2c, BME690_I2C_ADDR,
                            ctrl_meas_command, BME690_CMD_LENGTH,
                            NULL, EMPTY_READ);
}

/*
 * Function: bme690_process_reading
 * General role:
 *   Converts one raw BME690 sample frame into engineering units and stores
 *   pressure, temperature, humidity, and gas resistance in the sensor object.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *   pressure_adc - Raw 20-bit pressure ADC value.
 *   temperature_adc - Raw 20-bit temperature ADC value.
 *   humidity_adc - Raw 16-bit humidity ADC value.
 *   gas_adc - Raw gas ADC value.
 *   gas_range - Gas range index used by the gas-resistance formula.
 *
 * Returns:
 *   None.
 *
 */
static void bme690_process_reading(bme690_sensor_t *sensor,
                                   uint32_t pressure_adc,
                                   uint32_t temperature_adc,
                                   uint16_t humidity_adc,
                                   uint16_t gas_adc,
                                   uint8_t gas_range)
{
    double temperature_adc_scaled;
    double pressure_adc_scaled;
    double temperature_delta;
    double temperature_linear_term;
    double pressure_term_1;
    double pressure_term_2;
    double pressure_term_3;
    double pressure_term_4;
    double pressure_offset_term;
    double pressure_sensitivity_term;
    double humidity_temperature_term;
    uint32_t gas_range_factor;
    int32_t gas_adc_adjusted;

    /* Temperature compensation runs first because the other formulas depend on it. */
    temperature_adc_scaled = (double)temperature_adc * BME690_CAL_TEMPERATURE_ADC_SCALE;
    temperature_delta = temperature_adc_scaled -
                        ((double)sensor->temperature_cal_1 * BME690_CAL_TEMPERATURE_CAL1_SCALE);
    temperature_linear_term = (temperature_delta * (double)sensor->temperature_cal_2) /
                              BME690_CAL_DIVISOR_2_POW_30;
    sensor->temperature_c = temperature_linear_term +
            ((temperature_delta * temperature_delta) * (double)sensor->temperature_cal_3) /
                BME690_CAL_DIVISOR_2_POW_48;

    pressure_adc_scaled = (double)pressure_adc * BME690_CAL_TEMPERATURE_ADC_SCALE;
    pressure_term_1 = ((double)sensor->pressure_cal_2 / BME690_CAL_DIVISOR_2_POW_6) * sensor->temperature_c;
    pressure_term_2 = ((double)sensor->pressure_cal_3 / BME690_CAL_DIVISOR_2_POW_8) *
                      sensor->temperature_c * sensor->temperature_c;
    pressure_term_3 = ((double)sensor->pressure_cal_4 / BME690_CAL_DIVISOR_2_POW_15) *
                      sensor->temperature_c * sensor->temperature_c * sensor->temperature_c;
    pressure_offset_term = ((double)sensor->pressure_cal_1 * BME690_CAL_DIVISOR_2_POW_3) +
                           pressure_term_1 + pressure_term_2 + pressure_term_3;

    pressure_term_1 = (((double)sensor->pressure_cal_6 - BME690_CAL_PRESSURE_CAL_OFFSET) /
                       BME690_CAL_DIVISOR_2_POW_29) * sensor->temperature_c;
    pressure_term_2 = ((double)sensor->pressure_cal_7 / BME690_CAL_DIVISOR_2_POW_32) *
                      sensor->temperature_c * sensor->temperature_c;
    pressure_term_3 = ((double)sensor->pressure_cal_8 / BME690_CAL_DIVISOR_2_POW_37) *
                      sensor->temperature_c * sensor->temperature_c * sensor->temperature_c;
    pressure_sensitivity_term = pressure_adc_scaled *
                   ((((double)sensor->pressure_cal_5 - BME690_CAL_PRESSURE_CAL_OFFSET) /
                     BME690_CAL_DIVISOR_2_POW_20) +
                    pressure_term_1 + pressure_term_2 + pressure_term_3);

    pressure_term_1 = pressure_adc_scaled * pressure_adc_scaled;
    pressure_term_2 = ((double)sensor->pressure_cal_9 / BME690_CAL_DIVISOR_2_POW_48) +
                    (((double)sensor->pressure_cal_10 / BME690_CAL_DIVISOR_2_POW_48) *
                     sensor->temperature_c);
    pressure_term_3 = pressure_term_1 * pressure_term_2;
    pressure_term_4 = pressure_term_3 +
                    ((pressure_adc_scaled * pressure_adc_scaled * pressure_adc_scaled) *
                     (double)sensor->pressure_cal_11 / BME690_CAL_DIVISOR_2_POW_65);
    /* The pressure math yields pascals, then the code stores kilopascals for logging. */
    sensor->pressure_kpa =
        (pressure_offset_term + pressure_sensitivity_term + pressure_term_4) /
        BME690_CAL_PRESSURE_OUTPUT_PA_TO_KPA;

    humidity_temperature_term =
        (sensor->temperature_c * BME690_CAL_HUMIDITY_TEMP_SCALE) - BME690_CAL_HUMIDITY_TEMP_OFFSET;
    pressure_term_1 = (double)humidity_adc -
                    (((double)sensor->humidity_cal_1 * BME690_CAL_HUMIDITY_CAL1_SCALE) +
                     (((double)sensor->humidity_cal_2) / BME690_CAL_HUMIDITY_CAL2_DIVISOR) *
                     humidity_temperature_term);
    pressure_term_2 = pressure_term_1 *
                    ((double)sensor->humidity_cal_5 / BME690_CAL_HUMIDITY_CAL5_DIVISOR) *
                    (1.0 + (((double)sensor->humidity_cal_4) / BME690_CAL_HUMIDITY_CAL34_DIVISOR) *
                     humidity_temperature_term) *
                    (1.0 + (((double)sensor->humidity_cal_3) / BME690_CAL_HUMIDITY_CAL34_DIVISOR) *
                     humidity_temperature_term);
    sensor->relative_humidity_percent =
        pressure_term_2 *
        (1.0 - (((double)sensor->humidity_cal_6) / BME690_CAL_HUMIDITY_CAL6_DIVISOR) *
         pressure_term_2);

    if (sensor->relative_humidity_percent > BME690_CAL_RELATIVE_HUMIDITY_MAX)
    {
        sensor->relative_humidity_percent = BME690_CAL_RELATIVE_HUMIDITY_MAX;
    }
    else if (sensor->relative_humidity_percent < BME690_CAL_RELATIVE_HUMIDITY_MIN)
    {
        sensor->relative_humidity_percent = BME690_CAL_RELATIVE_HUMIDITY_MIN;
    }

    /* Gas resistance depends on both the raw gas ADC value and the selected gas range. */
    gas_range_factor = BME690_CAL_GAS_RANGE_BASE >> gas_range;
    gas_adc_adjusted = (int32_t)gas_adc - BME690_CAL_GAS_ADC_OFFSET;
    gas_adc_adjusted *= BME690_CAL_GAS_ADC_SCALE;
    gas_adc_adjusted = BME690_CAL_GAS_ADC_BASE + gas_adc_adjusted;

    if (gas_adc_adjusted <= 0)
    {
        sensor->gas_resistance_ohms = 0.0;
        return;
    }

    sensor->gas_resistance_ohms =
        BME690_CAL_GAS_RESISTANCE_SCALE * (double)gas_range_factor / (double)gas_adc_adjusted;
}

/*
 * Function: bme690_apply_filters
 * General role:
 *   Runs the BME690 filters and reports any short strike events found during
 *   the update cycle.
 *
 * Parameters:
 *   sensor - Sensor object whose filtered values should be updated.
 *
 * Returns:
 *   None.
 *
 */
static void bme690_apply_filters(bme690_sensor_t *sensor)
{
    sensor_filter_event_t pressure_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t temperature_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t humidity_event = SENSOR_FILTER_EVENT_NONE;
    sensor_filter_event_t gas_event = SENSOR_FILTER_EVENT_NONE;

    sensor->pressure_kpa =
        sensor_filter_update_value_with_event(&sensor->pressure_filter,
                                              sensor->pressure_kpa,
                                              &pressure_event);
    sensor->temperature_c =
        sensor_filter_update_value_with_event(&sensor->temperature_filter,
                                              sensor->temperature_c,
                                              &temperature_event);
    sensor->relative_humidity_percent =
        sensor_filter_update_value_with_event(&sensor->relative_humidity_filter,
                                              sensor->relative_humidity_percent,
                                              &humidity_event);

    sensor->gas_resistance_ohms =
        sensor_filter_update_value_with_event(&sensor->gas_resistance_filter,
                                              sensor->gas_resistance_ohms,
                                              &gas_event);

    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "BME690",
                                      "pressure_kpa",
                                      &sensor->pressure_filter,
                                      pressure_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "BME690",
                                      "temperature_c",
                                      &sensor->temperature_filter,
                                      temperature_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "BME690",
                                      "humidity_percent",
                                      &sensor->relative_humidity_filter,
                                      humidity_event);
    sensor_filter_report_strike_event(uart, sensor->log_buffer, sizeof(sensor->log_buffer),
                                      "BME690",
                                      "gas_ohms",
                                      &sensor->gas_resistance_filter,
                                      gas_event);
}

/*
 * Function: bme690_init
 * General role:
 *   Clears the sensor object, resets the BME690, verifies identity, loads
 *   factory calibration values, and applies the startup configuration.
 *
 * Parameters:
 *   sensor - Sensor object to initialize.
 *   i2c_handle - Open I2C handle used for BME690 communication.
 *   uart_handle - Open UART handle used for later logging.
 *
 * Returns:
 *   None.
 *
 */
void bme690_init(bme690_sensor_t *sensor,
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
    sensor->state = BME690_UNINITIALIZED;

    if (i2c == NULL)
    {
        sensor->state = BME690_INVALID_ARG;
        return;
    }

    /* A soft reset gives the sensor a known starting point before any setup reads/writes. */
    uint8_t reset_command[BME690_CMD_LENGTH] = {BME690_CONFIG_RESET_ADDR, BME690_CMD_RESET};
    if (!sensor_i2c_write(i2c, BME690_I2C_ADDR,
                          reset_command, BME690_CMD_LENGTH,
                          NULL, EMPTY_READ))
    {
        sensor->state = BME690_I2C_ERROR;
        return;
    }

    usleep(BME690_CONFIG_RESET_WAIT_US);

    const uint8_t chip_id_addr = 0xD0U;
    const uint8_t variant_id_addr = 0xF0U;
    uint8_t chip_id = 0U;
    uint8_t variant_id = 0U;
    if (!sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &chip_id_addr, BME690_REG_LENGTH,
                               &chip_id, BME690_REG_LENGTH) ||
        !sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &variant_id_addr, BME690_REG_LENGTH,
                               &variant_id, BME690_REG_LENGTH))
    {
        sensor->state = BME690_I2C_ERROR;
        return;
    }

    /* Only continue if the device answers as the expected BME690 variant. */
    if ((chip_id != BME690_CONFIG_CHIP_ID_EXPECTED_VALUE) ||
        (variant_id != BME690_CONFIG_VARIANT_ID_EXPECTED_VALUE))
    {
        sensor->state = BME690_CONFIG_FAILED;
        return;
    }

    if (!bme690_init_read_calibration_data(sensor) || !bme690_apply_configuration(sensor))
    {
        sensor->state = BME690_CONFIG_FAILED;
        return;
    }

    sensor->state = BME690_OK;
}

/*
 * Function: bme690_write
 * General role:
 *   Starts one forced-mode BME690 conversion for the next sample cycle.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 * Returns:
 *   None.
 *
 */
void bme690_write(bme690_sensor_t *sensor)
{
    uint8_t ctrl_meas_command[BME690_CMD_LENGTH] = {BME690_CONFIG_CTRL_MEAS_ADDR, BME690_CMD_CTRL_MEAS_FORCED};

    if (sensor == NULL)
    {
        return;
    }

    if (i2c == NULL)
    {
        sensor->state = BME690_INVALID_ARG;
        return;
    }

    if (!sensor_i2c_write(i2c, BME690_I2C_ADDR,
                          ctrl_meas_command, BME690_CMD_LENGTH,
                          NULL, EMPTY_READ))
    {
        sensor->state = BME690_I2C_ERROR;
    }
}

/*
 * Function: bme690_read_calib
 * General role:
 *   Reads the latest BME690 field-data frame, checks status bits, converts
 *   raw values into engineering units, and updates the sensor filters.
 *
 * Parameters:
 *   sensor - Sensor object to update.
 *
 * Returns:
 *   None.
 *
 */
void bme690_read_calib(bme690_sensor_t *sensor)
{
    uint8_t frame[BME690_DATA_FRAME_LENGTH] = {0};
    uint8_t meas_status_reg = BME690_CONFIG_MEAS_STATUS_ADDR_0;
    if (sensor == NULL)
    {
        return;
    }

    /* Start each cycle from a known default so failed reads do not leave stale values behind. */
    sensor->pressure_kpa = 0.0;
    sensor->temperature_c = 0.0;
    sensor->relative_humidity_percent = 0.0;
    sensor->gas_resistance_ohms = 0.0;
    sensor->state = BME690_INVALID_ARG;

    if (i2c == NULL)
    {
        return;
    }

    if (!sensor_i2c_write_read(i2c, BME690_I2C_ADDR,
                               &meas_status_reg, BME690_REG_LENGTH,
                               frame, BME690_DATA_FRAME_LENGTH))
    {
        sensor->state = BME690_I2C_ERROR;
        return;
    }

    /* The first status byte tells us whether the measurement is still running or fresh. */
    if ((frame[BME690_DATA_STATUS_OFFSET] & (BME690_DATA_STATUS_MEASURING_MASK | BME690_DATA_STATUS_GAS_MEASURING_MASK)) != 0U)
    {
        sensor->state = BME690_MEASURING;
        return;
    }

    if ((frame[BME690_DATA_STATUS_OFFSET] & BME690_DATA_STATUS_NEW_DATA_MASK) == 0U)
    {
        sensor->state = BME690_NO_NEW_DATA;
        return;
    }

    /* Pressure and temperature are packed as 20-bit values across three bytes each. */
    uint32_t pressure_adc = sensor_be20_to_u32(&frame[BME690_DATA_PRESSURE_MSB_OFFSET]);
    uint32_t temperature_adc = sensor_be20_to_u32(&frame[BME690_DATA_TEMPERATURE_MSB_OFFSET]);
    uint16_t humidity_adc = sensor_be16_to_u16(&frame[BME690_DATA_HUMIDITY_MSB_OFFSET]);

    /* Gas ADC uses 10 bits, with the two least-significant bits stored in the status byte. */
    uint8_t gas_status = frame[BME690_DATA_GAS_LSB_OFFSET];
    uint16_t gas_adc =
        ((uint16_t)frame[BME690_DATA_GAS_MSB_OFFSET] << 2U) |
        ((uint16_t)(gas_status & BME690_DATA_GAS_ADC_LSB_MASK) >> 6U);
    uint8_t gas_range = gas_status & BME690_DATA_GAS_RANGE_MASK;

    if ((gas_status & BME690_DATA_GAS_VALID_MASK) == 0U)
    {
        sensor->state = BME690_GAS_INVALID;
        return;
    }

    if ((gas_status & BME690_DATA_HEAT_STABLE_MASK) == 0U)
    {
        sensor->state = BME690_HEATER_UNSTABLE;
        return;
    }

    bme690_process_reading(sensor,
                           pressure_adc,
                           temperature_adc,
                           humidity_adc,
                           gas_adc,
                           gas_range);
    bme690_apply_filters(sensor);

    sensor->state = BME690_OK;
}

/*
 * Function: bme690_log
 * General role:
 *   Formats and prints the latest BME690 values and state using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 * Returns:
 *   None.
 *
 */
void bme690_log(bme690_sensor_t *sensor)
{
    if ((sensor == NULL) || (uart == NULL))
    {
        return;
    }

    if ((sensor->state == BME690_OK) ||
        (sensor->state == BME690_GAS_INVALID) ||
        (sensor->state == BME690_HEATER_UNSTABLE))
    {
        char pressure_kpa_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
        char temperature_c_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
        char humidity_percent_text[SENSOR_DATA_TEXT_BUFFER_SIZE];
        char gas_ohms_text[SENSOR_DATA_TEXT_BUFFER_SIZE];

        uart_helper_format_fixed3(pressure_kpa_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->pressure_kpa);
        uart_helper_format_fixed3(temperature_c_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->temperature_c);
        uart_helper_format_fixed3(humidity_percent_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->relative_humidity_percent);
        uart_helper_format_fixed3(gas_ohms_text, SENSOR_DATA_TEXT_BUFFER_SIZE, sensor->gas_resistance_ohms);

        snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
                 "%-*s | state=%-*s | %-*s=%*s | %-*s=%*s | %-*s=%*s | %-*s=%*s\r\n",
                 SENSOR_NAME_WIDTH, "BME690",
                 SENSOR_STATE_WIDTH, bme690_state_to_text(sensor->state),
                 SENSOR_DATA_LABEL_WIDTH, "pressure_kpa",
                 SENSOR_DATA_VALUE_WIDTH, pressure_kpa_text,
                 SENSOR_DATA_LABEL_WIDTH, "temperature_c",
                 SENSOR_DATA_VALUE_WIDTH, temperature_c_text,
                 SENSOR_DATA_LABEL_WIDTH, "humidity_percent",
                 SENSOR_DATA_VALUE_WIDTH, humidity_percent_text,
                 SENSOR_DATA_LABEL_WIDTH, "gas_ohms",
                 SENSOR_DATA_VALUE_WIDTH, gas_ohms_text);
        uart_helper_write_line(uart, sensor->log_buffer);
        return;
    }

    snprintf(sensor->log_buffer, sizeof(sensor->log_buffer),
             "%-*s | state=%-*s | READ_FAILED\r\n",
             SENSOR_NAME_WIDTH, "BME690",
             SENSOR_STATE_WIDTH, bme690_state_to_text(sensor->state));
    uart_helper_write_line(uart, sensor->log_buffer);
}
