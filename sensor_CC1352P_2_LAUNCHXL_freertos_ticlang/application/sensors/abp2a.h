/*
 * File summary:
 *   This header exposes the ABP2 analog pressure sensor structure and public
 *   functions used to initialize, sample, and log ABP2A data.
 *
 * Related files:
 *   sensors/abp2a.c - Implements ABP2 analog ADC conversion and logging.
 *   empty.c - Owns driver initialization and calls sensor APIs.
 */

#ifndef SENSORS_ABP2A_H
#define SENSORS_ABP2A_H

#include "sensor_filter.h"

#include <stdint.h>

#include <ti/drivers/ADC.h>
#include <ti/drivers/UART2.h>

#define ABP2A_LOG_BUFFER_SIZE             448U

// ABP2 analog output continuously refreshed by the sensor at 1000 samples/s
#define ABP2A_SAMPLE_PERIOD_US            1000U

typedef enum
{
    ABP2A_UNINITIALIZED = 0,
    ABP2A_OK,
    ABP2A_ADC_ERROR,
    ABP2A_INVALID_ARG
} abp2a_state_t;

typedef struct
{
    double pressure_pa;
    double pressure_percent;
    uint16_t adc_counts_raw;
    uint32_t output_uv;

    sensor_filter_t pressure_filter;
    sensor_filter_t pressure_percent_filter;

    abp2a_state_t state;
    char log_buffer[ABP2A_LOG_BUFFER_SIZE];
} abp2a_sensor_t;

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
void abp2a_init(abp2a_sensor_t *sensor, ADC_Handle adc, UART2_Handle uart);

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
void abp2a_read_calib(abp2a_sensor_t *sensor);

/*
 * Function: abp2a_log
 * General role:
 *   Formats and prints the latest ABP2 analog state/sample values using UART.
 *
 * Parameters:
 *   sensor - Sensor object to log.
 *
 */
void abp2a_log(abp2a_sensor_t *sensor);

#endif
