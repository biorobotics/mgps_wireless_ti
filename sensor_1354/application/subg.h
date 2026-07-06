/******************************************************************************
 @file  subg.h
 @brief Shared Sub-1GHz TI 15.4 module, one role per build selected by macro.

 Define EXACTLY ONE of these in the project's predefined symbols:
     SUBG_COLLECTOR   -> coordinator: forms PAN, logs received strings
     SUBG_SENDER      -> end device: joins collector, sends queued strings

 Why a macro and not one file with both: the collector pulls in cllc.h (needs
 CONFIG_MAX_DEVICES from the collector SysConfig) and the sender pulls in
 jdllc.h. Guarding by role keeps coordinator-only headers out of the sender
 build and vice-versa. IMPORTANT: define the role in the PROJECT's predefined
 symbols (not in this header) -- each project (collector / sender) defines
 its own, so the same subg.c/.h pair serves both.

 PHY / channel / PAN / TX power come from SysConfig (ti_154stack_config.h +
 advanced_config.h). Both projects must use the same PHY/channel.
 *****************************************************************************/
#ifndef SUBG_H
#define SUBG_H

#include <stdbool.h>
#include <stdint.h>
#include "ti_154stack_config.h"
#include "api_mac.h"

#define SUBG_SENDER 1

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(SUBG_COLLECTOR) && !defined(SUBG_SENDER)
#error "Define SUBG_COLLECTOR or SUBG_SENDER in the project predefined symbols"
#endif
#if defined(SUBG_COLLECTOR) && defined(SUBG_SENDER)
#error "Define only ONE of SUBG_COLLECTOR / SUBG_SENDER"
#endif

/*! App events. */
#define SUBG_START_EVT      0x0001
#define SUBG_SEND_EVT        0x0002

/*! Shared app event flags. */
extern uint16_t Subg_events;

/*! Max length (including NUL) of one queued outbound message. */
#define SUBG_MSG_MAX_LEN     32

/*!
 * @brief  Initialize the selected role. Call once from the app task.
 * @param  macTaskId  MAC task id (OSAL_PORT2TIRTOS build only; else ignored).
 */
#ifdef OSAL_PORT2TIRTOS
void Subg_init(uint8_t macTaskId);
#else
void Subg_init(void);
#endif

/*!
 * @brief  Run one pass of the selected role's processing. Call in a loop.
 */
void Subg_process(void);

/*!
 * @brief  SENDER ONLY: queue a string to be transmitted to the collector.
 *
 * Thread-safe -- call this from any task (e.g. a dedicated producer task in
 * main.c), not just the app task that calls Subg_process(). The sender
 * drains the queue on its normal periodic send cadence, once joined; the
 * radio/MAC details stay entirely inside subg.c.
 *
 * @param  str  NUL-terminated string to send. Copied internally (truncated
 *              to SUBG_MSG_MAX_LEN - 1 chars if longer); safe to reuse or
 *              free the caller's buffer immediately after this returns.
 * @return true if the message was queued; false if the queue was full and
 *         the message was dropped.
 */
bool Subg_queueSend(const char *str);

#ifdef __cplusplus
}
#endif

#endif /* SUBG_H */