/******************************************************************************
 @file  main_collector.c
 @brief Entry point: collector (define SUBG_COLLECTOR in predefined symbols).
        collector project. Identical startup for both roles; only the
        Subg_init / Subg_process calls differ.
 *****************************************************************************/

#ifndef FREERTOS_SUPPORT
#include <ti/sysbios/BIOS.h>
#else
#include <FreeRTOS.h>
#include <task.h>
#endif

#include <pthread.h>
#include <string.h>

#include "ti_drivers_config.h"
#include <ti/drivers/dpl/HwiP.h>

#include <inc/hw_ccfg.h>
#include <inc/hw_ccfg_simple_struct.h>

#include "subg.h"

#ifdef OSAL_PORT2TIRTOS
#include "macTask.h"
#include "rom_jt_154.h"
#else
#include "api_mac.h"
#include "icall.h"
#endif

#ifndef USE_DEFAULT_USER_CFG
#include "mac_user_config.h"
macUserCfg_t macUser0Cfg[] = MAC_USER_CFG;
#endif

#define EXTADDR_OFFSET 0x2F0

#if defined(DeviceFamily_CC13X2) || defined(DeviceFamily_CC26X2) || \
    defined(DeviceFamily_CC13X2X7) || defined(DeviceFamily_CC26X2X7) || \
    defined(DeviceFamily_CC13X1) || defined(DeviceFamily_CC26X1) || \
    defined(DeviceFamily_CC13X4) || defined(DeviceFamily_CC26X4) || \
    defined(DeviceFamily_CC26X3)
#define APP_TASK_STACK_SIZE 1536
#else
#define APP_TASK_STACK_SIZE 960
#endif
#define APP_TASK_PRIORITY   1

extern ApiMac_sAddrExt_t ApiMac_extAddr;
extern void Board_init(void);
#ifdef FREERTOS_SUPPORT
extern void startRfCbThread(void);
#endif

pthread_t appThread;
#ifdef OSAL_PORT2TIRTOS
static uint8_t _macTaskId;
#endif

static const uint8_t dummyExtAddr[] =
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static inline void CCFGRead_IEEE_MAC(ApiMac_sAddrExt_t addr)
{
    uint32_t macAddr = ((HWREG(CCFG_BASE + CCFG_O_IEEE_MAC_0) &
                         CCFG_IEEE_MAC_0_ADDR_M) >> CCFG_IEEE_MAC_0_ADDR_S);
    memcpy(addr, (uint8_t *)&macAddr, (APIMAC_SADDR_EXT_LEN / 2));
    macAddr = ((HWREG(CCFG_BASE + CCFG_O_IEEE_MAC_1) &
                CCFG_IEEE_MAC_1_ADDR_M) >> CCFG_IEEE_MAC_1_ADDR_S);
    memcpy(addr + (APIMAC_SADDR_EXT_LEN / 2), (uint8_t *)&macAddr,
           (APIMAC_SADDR_EXT_LEN / 2));
}

void assertHandler(void)
{
    HwiP_disable();
    while(1) {}
}

static void *appTaskFxn(void *arg0)
{
    (void)arg0;

#ifndef OSAL_PORT2TIRTOS
    ICall_init();
#endif

    CCFGRead_IEEE_MAC(ApiMac_extAddr);
    if(memcmp(ApiMac_extAddr, dummyExtAddr, APIMAC_SADDR_EXT_LEN) == 0)
    {
        memcpy(ApiMac_extAddr, (uint8_t *)(FCFG1_BASE + EXTADDR_OFFSET),
               (APIMAC_SADDR_EXT_LEN));
    }

#ifdef OSAL_PORT2TIRTOS
    Subg_init(_macTaskId);
#else
    ICall_createRemoteTasks();
    Subg_init();
#endif

    while(1)
    {
        Subg_process();
    }
}

int main(void)
{
    pthread_attr_t      attrs;
    struct sched_param  priParam;
    int                 retc;

#ifndef USE_DEFAULT_USER_CFG
    macUser0Cfg[0].pAssertFP = assertHandler;
#endif

    Board_init();

#ifdef OSAL_PORT2TIRTOS
    _macTaskId = macTaskInit(macUser0Cfg);
#endif

    pthread_attr_init(&attrs);
    priParam.sched_priority = APP_TASK_PRIORITY;
    retc  = pthread_attr_setschedparam(&attrs, &priParam);
    retc |= pthread_attr_setdetachstate(&attrs, PTHREAD_CREATE_DETACHED);
    retc |= pthread_attr_setstacksize(&attrs, APP_TASK_STACK_SIZE);
    if(retc != 0) { while(1) {} }

    retc = pthread_create(&appThread, &attrs, appTaskFxn, NULL);
    if(retc != 0) { while(1) {} }

#ifdef FREERTOS_SUPPORT
    startRfCbThread();
    vTaskStartScheduler();
#else
    BIOS_start();
#endif
    return (0);
}