/******************************************************************************
 @file  subg.h
 @brief Shared Sub-1GHz TI 15.4 module, one role per build selected by macro.

 Define EXACTLY ONE of these in the project's predefined symbols:
     SUBG_COLLECTOR   -> coordinator: forms PAN, logs received strings
     SUBG_SENDER      -> end device: joins collector, sends "Hi" every 1 s

 Why a macro and not one file with both: the collector pulls in cllc.h (needs
 CONFIG_MAX_DEVICES from the collector SysConfig) and the sender pulls in
 jdllc.h. Guarding by role keeps coordinator-only headers out of the sender
 build and vice-versa.

 PHY / channel / PAN / TX power come from SysConfig (ti_154stack_config.h +
 advanced_config.h). Both projects must use the same PHY/channel.
 *****************************************************************************/
#ifndef SUBG_H
#define SUBG_H

#include <stdint.h>
#include "ti_154stack_config.h"
#include "api_mac.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SUBG_COLLECTOR
#define SUBG_COLLECTOR
#endif

#if !defined(SUBG_COLLECTOR) && !defined(SUBG_SENDER)
#error "Define SUBG_COLLECTOR or SUBG_SENDER in the project predefined symbols"
#endif
#if defined(SUBG_COLLECTOR) && defined(SUBG_SENDER)
#error "Define only ONE of SUBG_COLLECTOR / SUBG_SENDER"
#endif

/*! App events. */
#define SUBG_START_EVT      0x0001
#define SUBG_SEND_EVT       0x0002

/*! Shared app event flags. */
extern uint16_t Subg_events;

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

#ifdef __cplusplus
}
#endif

#endif /* SUBG_H */