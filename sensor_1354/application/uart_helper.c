/******************************************************************************
 @file  uart_helper.c
 @brief Tiny standalone UART2 helper: one init, one print.
 *****************************************************************************/

#include <string.h>
#include <stddef.h>

#include <ti/drivers/UART2.h>
#include "ti_drivers_config.h"

#include "uart_helper.h"
#include <stdio.h>

/*! Handle for the opened UART instance. */
static UART2_Handle uartHandle = NULL;

bool uart_init(void)
{
    UART2_Params params;

    UART2_Params_init(&params);
    params.baudRate  = UART_HELPER_BAUD;
    params.readMode  = UART2_Mode_BLOCKING;
    params.writeMode = UART2_Mode_BLOCKING;

    uartHandle = UART2_open(UART_HELPER_INSTANCE, &params);

    return (uartHandle != NULL);
}

UART2_Handle uart_helper_init(uint_least8_t index, uint32_t baud_rate)
{
    UART2_Params params;

    UART2_Params_init(&params);
    params.baudRate = baud_rate;

    return UART2_open(index, &params);
}

void uart_print(const char *str)
{
    if((uartHandle == NULL) || (str == NULL))
    {
        return;
    }

    size_t written;
    UART2_write(uartHandle, str, strlen(str), &written);
}

void uart_helper_write_line(UART2_Handle uart, const char *text)
{
    if ((uart == NULL) || (text == NULL))
    {
        return;
    }

    UART2_write(uart, text, strlen(text), NULL);
}

/*
 * Function: uart_helper_format_fixed3
 * General role:
 *   Converts one floating-point value into a fixed 3-decimal text string
 *   without using %f formatting in snprintf.
 *
 * Parameters:
 *   buffer - Output text buffer.
 *   buffer_size - Size of the output buffer.
 *   value - Numeric value to format.
 *
 * Returns:
 *   None.
 *
 */
void uart_helper_format_fixed3(char *buffer, size_t buffer_size, double value)
{
    int32_t scaled_milli;
    bool is_negative;
    uint32_t magnitude_milli;
    uint32_t whole_part;
    uint32_t fractional_part;

    if ((buffer == NULL) || (buffer_size == 0U))
    {
        return;
    }

    scaled_milli = (value >= 0.0) ? (int32_t)((value * (double)UART_HELPER_FIXED3_SCALE) + 0.5) :
                                    (int32_t)((value * (double)UART_HELPER_FIXED3_SCALE) - 0.5);
    is_negative = (scaled_milli < 0);
    magnitude_milli = is_negative ? (uint32_t)(-scaled_milli) : (uint32_t)scaled_milli;
    whole_part = magnitude_milli / UART_HELPER_FIXED3_SCALE;
    fractional_part = magnitude_milli % UART_HELPER_FIXED3_SCALE;

    snprintf(buffer, buffer_size, "%s%lu.%0*lu",
             is_negative ? "-" : "",
             (unsigned long)whole_part,
             UART_HELPER_FIXED3_DECIMAL_DIGITS,
             (unsigned long)fractional_part);
}
