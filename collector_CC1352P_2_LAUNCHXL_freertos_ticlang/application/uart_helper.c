/******************************************************************************
 @file  uart_helper.c
 @brief Tiny standalone UART2 helper: one init, one print.
 *****************************************************************************/

#include <string.h>
#include <stddef.h>

#include <ti/drivers/UART2.h>
#include "ti_drivers_config.h"

#include "uart_helper.h"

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

void uart_print(const char *str)
{
    if((uartHandle == NULL) || (str == NULL))
    {
        return;
    }

    size_t written;
    UART2_write(uartHandle, str, strlen(str), &written);
}