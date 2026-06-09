/******************************************************************************
 @file  subg.c
 @brief Shared Sub-1GHz module. Compile one role per build by defining
        SUBG_COLLECTOR or SUBG_SENDER (see subg.h).
 *****************************************************************************/

#include <string.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>

#include "ti_154stack_config.h"
#include "advanced_config.h"
#include "mac_util.h"
#include "api_mac.h"
#include "llc.h"

#include "subg.h"

/* Role-specific stack headers, pulled in only for the matching build. */
#if defined(SUBG_COLLECTOR)
#include "cllc.h"
#include "uart_helper.h"
#elif defined(SUBG_SENDER)
#include "jdllc.h"
#include "smsgs.h"
#include "util_timer.h"
#include <semaphore.h>

/* jdllc.c (from the sensor example) references this stats struct, which the
   stock sensor.c used to define. We replaced sensor.c, so define it here so
   JDLLC links. JDLLC only writes to it; nothing here reads it. */
Smsgs_msgStatsField_t Sensor_msgStats = {0};
#endif

/******************************************************************************
 Shared state + MAC bring-up
 *****************************************************************************/

uint16_t Subg_events = 0;

static void *sem;

static void *subg_initMac(uint8_t macTaskId)
{
#ifdef OSAL_PORT2TIRTOS
    sem = ApiMac_init(macTaskId, CONFIG_FH_ENABLE);
#else
    (void)macTaskId;
    sem = ApiMac_init(CONFIG_FH_ENABLE);
#endif

    ApiMac_mlmeSetReqUint8(ApiMac_attribute_phyCurrentDescriptorId,
                           (uint8_t)CONFIG_PHY_ID);
    ApiMac_mlmeSetReqUint8(ApiMac_attribute_channelPage,
                           (uint8_t)CONFIG_CHANNEL_PAGE);

    ApiMac_mlmeSetReqUint8(ApiMac_attribute_phyTransmitPowerSigned,
                           (uint8_t)CONFIG_TRANSMIT_POWER);
    ApiMac_mlmeSetReqUint8(ApiMac_attribute_backoffExponent,
                           (uint8_t)CONFIG_MIN_BE);
    ApiMac_mlmeSetReqUint8(ApiMac_attribute_maxBackoffExponent,
                           (uint8_t)CONFIG_MAX_BE);
    ApiMac_mlmeSetReqUint8(ApiMac_attribute_maxCsmaBackoffs,
                           (uint8_t)CONFIG_MAC_MAX_CSMA_BACKOFFS);
    ApiMac_mlmeSetReqUint8(ApiMac_attribute_maxFrameRetries,
                           (uint8_t)CONFIG_MAX_RETRIES);

    return sem;
}

/******************************************************************************
 ============================ COLLECTOR ROLE ============================
 *****************************************************************************/
#if defined(SUBG_COLLECTOR)

#define COL_RX_BUF_LEN      128
#define COL_LINE_LEN        160

static Cllc_states_t col_state = Cllc_states_initWaiting;
static uint16_t      col_panId = 0;

static char          col_pending[COL_LINE_LEN];
static volatile bool col_pendingValid = false;

static void col_dataIndCB(ApiMac_mcpsDataInd_t *pDataInd);
static void col_startedCB(Llc_netInfo_t *pStartedInfo);
static ApiMac_assocStatus_t col_joiningCB(ApiMac_deviceDescriptor_t *pDevInfo,
                                          ApiMac_capabilityInfo_t *pCapInfo);
static void col_stateChangedCB(Cllc_states_t state);

static ApiMac_callbacks_t col_macCallbacks =
{
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL,
    col_dataIndCB,    /* Data Indication */
    NULL, NULL, NULL, NULL
};

static Cllc_callbacks_t col_cllcCallbacks =
{
    col_startedCB,
    col_joiningCB,
    col_stateChangedCB
};

static void col_queue(const char *str)
{
    if(!col_pendingValid)
    {
        strncpy(col_pending, str, COL_LINE_LEN - 1);
        col_pending[COL_LINE_LEN - 1] = '\0';
        col_pendingValid = true;
    }
}

#ifdef OSAL_PORT2TIRTOS
void Subg_init(uint8_t macTaskId)
#else
void Subg_init(void)
#endif
{
    uart_init();
    uart_print("\r\n[collector] init\r\n");

#ifdef OSAL_PORT2TIRTOS
    subg_initMac(macTaskId);
#else
    subg_initMac(0);
#endif

    Cllc_init(&col_macCallbacks, &col_cllcCallbacks);
    ApiMac_registerCallbacks(&col_macCallbacks);

#ifdef FEATURE_MAC_SECURITY
    /* SysConfig has network security enabled (CONFIG_SECURE true), so the
       CLLC must have its security initialized before starting the network,
       or the start silently fails. Fresh device -> frame counter 0. */
    Cllc_securityInit(0, NULL);
#endif

    /* Explicitly load the fixed-channel scan mask from SysConfig so the
       coordinator has a channel to start on. Harmless if CLLC already had
       it; required if it didn't. */
    if(!CONFIG_FH_ENABLE)
    {
        uint8_t chanMask[APIMAC_154G_CHANNEL_BITMAP_SIZ] = CONFIG_CHANNEL_MASK;
        Cllc_setChanMask(chanMask);
    }

    Util_setEvent(&Subg_events, SUBG_START_EVT);
    uart_print("[collector] starting network...\r\n");
}

void Subg_process(void)
{
    if(Subg_events & SUBG_START_EVT)
    {
        if(col_state == Cllc_states_initWaiting)
        {
            Cllc_startNetwork();
        }
        Util_clearEvent(&Subg_events, SUBG_START_EVT);
    }

    /* Advance the CLLC state machine. This is what drives the start through
       to completion and fires col_startedCB; without it the network never
       comes up. */
    Cllc_process();

    if(col_pendingValid)
    {
        uart_print(col_pending);
        col_pendingValid = false;
    }

    if(Subg_events == 0)
    {
        ApiMac_processIncoming();
        if(col_pendingValid)
        {
            uart_print(col_pending);
            col_pendingValid = false;
        }
    }
}

static void col_dataIndCB(ApiMac_mcpsDataInd_t *pDataInd)
{
    char tmp[COL_RX_BUF_LEN];
    char out[COL_LINE_LEN];

    if((pDataInd == NULL) || (pDataInd->msdu.p == NULL) ||
       (pDataInd->msdu.len == 0))
    {
        return;
    }

    uint16_t len = pDataInd->msdu.len;
    if(len > (COL_RX_BUF_LEN - 1))
    {
        len = COL_RX_BUF_LEN - 1;
    }
    memcpy(tmp, pDataInd->msdu.p, len);
    tmp[len] = '\0';

    uint16_t src = 0xFFFF;
    if(pDataInd->srcAddr.addrMode == ApiMac_addrType_short)
    {
        src = pDataInd->srcAddr.addr.shortAddr;
    }

    snprintf(out, sizeof(out), "[0x%04X] %s\r\n", src, tmp);
    col_queue(out);
}

static void col_startedCB(Llc_netInfo_t *pStartedInfo)
{
    char out[COL_LINE_LEN];
    if(pStartedInfo != NULL)
    {
        col_panId = pStartedInfo->devInfo.panID;
    }
    Cllc_setJoinPermit(0xFFFFFFFF);
    snprintf(out, sizeof(out),
             "[collector] network up, PAN 0x%04X, joins open\r\n", col_panId);
    col_queue(out);
}

static ApiMac_assocStatus_t col_joiningCB(ApiMac_deviceDescriptor_t *pDevInfo,
                                          ApiMac_capabilityInfo_t *pCapInfo)
{
    char out[COL_LINE_LEN];
    (void)pCapInfo;
    if((pDevInfo != NULL) && (pDevInfo->panID == col_panId))
    {
        snprintf(out, sizeof(out), "[collector] device 0x%04X joined\r\n",
                 pDevInfo->shortAddress);
        col_queue(out);
        return ApiMac_assocStatus_success;
    }
    return ApiMac_assocStatus_panAccessDenied;
}

static void col_stateChangedCB(Cllc_states_t state)
{
    col_state = state;
}

#endif /* SUBG_COLLECTOR */

/******************************************************************************
 ============================= SENDER ROLE =============================
 *****************************************************************************/
#if defined(SUBG_SENDER)

/* The string this sender transmits, once per second. */
static const char     SND_MESSAGE[] = "Hi";
#define SND_PERIOD_MS       1000

static bool           snd_joined    = false;
static uint16_t       snd_panId     = 0;
static ApiMac_sAddr_t snd_collector = {0};
static uint8_t        snd_handle    = 0;

static ClockP_Struct  snd_clkStruct;
static ClockP_Handle  snd_clkHandle = NULL;

static void snd_dataCnfCB(ApiMac_mcpsDataCnf_t *pDataCnf);
static void snd_clockCb(uintptr_t arg);
static void snd_joinedCB(ApiMac_deviceDescriptor_t *pDevInfo,
                         Llc_netInfo_t *pParentInfo);
static void snd_disassocIndCB(ApiMac_sAddrExt_t *extAddress,
                              ApiMac_disassocateReason_t reason);
static void snd_disassocCnfCB(ApiMac_sAddrExt_t *extAddress,
                              ApiMac_status_t status);
static void snd_stateChangeCB(Jdllc_states_t state);
static void snd_send(void);

static ApiMac_callbacks_t snd_macCallbacks =
{
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, NULL,
    NULL, NULL, NULL, NULL,
    snd_dataCnfCB,    /* Data Confirm */
    NULL,             /* Data Indication (unused for a pure sender) */
    NULL, NULL, NULL, NULL
};

static Jdllc_callbacks_t snd_jdllcCallbacks =
{
    snd_joinedCB,
    snd_disassocIndCB,
    snd_disassocCnfCB,
    snd_stateChangeCB
};

#ifdef OSAL_PORT2TIRTOS
void Subg_init(uint8_t macTaskId)
#else
void Subg_init(void)
#endif
{
#ifdef OSAL_PORT2TIRTOS
    subg_initMac(macTaskId);
#else
    subg_initMac(0);
#endif

    Jdllc_init(&snd_macCallbacks, &snd_jdllcCallbacks);
    ApiMac_registerCallbacks(&snd_macCallbacks);

#ifdef FEATURE_MAC_SECURITY
    /* Match the collector: security enabled in SysConfig requires the JDLLC
       security to be initialized before joining. Fresh device -> counter 0. */
    Jdllc_securityInit(0, NULL);
#endif

    /* One-shot millisecond timer that flags a send, restarted after each
       send (see snd_send). Using UtilTimer matches the stock sensor and
       takes the period directly in ms. Starts after join (started here so
       the first tick arrives ~1 s in; if not joined yet, snd_send just
       reschedules). */
    snd_clkHandle = UtilTimer_construct(&snd_clkStruct,
                                        snd_clockCb,
                                        SND_PERIOD_MS,
                                        0,        /* one-shot (no auto period) */
                                        false,    /* don't start yet */
                                        0);

    Util_setEvent(&Subg_events, SUBG_START_EVT);
}

void Subg_process(void)
{
    if(Subg_events & SUBG_START_EVT)
    {
        Jdllc_join();
        Util_clearEvent(&Subg_events, SUBG_START_EVT);
    }

    if(Subg_events & SUBG_SEND_EVT)
    {
        snd_send();
        Util_clearEvent(&Subg_events, SUBG_SEND_EVT);
    }

    /* Advance the JDLLC state machine. This drives discovery / association
       through to completion and fires snd_joinedCB; without it the device
       never joins the collector. */
    Jdllc_process();

    if(Subg_events == 0)
    {
        ApiMac_processIncoming();
    }
}

static void snd_send(void)
{
    ApiMac_mcpsDataReq_t dataReq;

    if(!snd_joined)
    {
        return;
    }

    memset(&dataReq, 0, sizeof(dataReq));
    memcpy(&dataReq.dstAddr, &snd_collector, sizeof(ApiMac_sAddr_t));
    dataReq.srcAddrMode = (snd_collector.addrMode == ApiMac_addrType_extended)
                          ? ApiMac_addrType_extended : ApiMac_addrType_short;
    dataReq.dstPanId      = snd_panId;
    dataReq.msduHandle    = snd_handle++;
    dataReq.txOptions.ack = true;
    dataReq.msdu.len      = (uint16_t)strlen(SND_MESSAGE);
    dataReq.msdu.p        = (uint8_t *)SND_MESSAGE;

    (void)ApiMac_mcpsDataReq(&dataReq);

    /* Re-arm the one-shot timer for the next send. Stop first if still
       active, then set timeout and start -- mirrors the stock sensor's
       Ssf_setReadingClock(); a bare start on an already-constructed timer
       can be ignored, which would make it fire only once. */
    if(UtilTimer_isActive(&snd_clkStruct) == true)
    {
        UtilTimer_stop(&snd_clkStruct);
    }
    UtilTimer_setTimeout(snd_clkHandle, SND_PERIOD_MS);
    UtilTimer_start(&snd_clkStruct);
}

/* Clock callback (clock/SWI context): flag a send AND post the MAC semaphore
   so the blocked ApiMac_processIncoming() wakes to act on it. */
static void snd_clockCb(uintptr_t arg)
{
    (void)arg;
    Util_setEvent(&Subg_events, SUBG_SEND_EVT);
    if(sem != NULL)
    {
        sem_post((sem_t *)sem);
    }
}

static void snd_joinedCB(ApiMac_deviceDescriptor_t *pDevInfo,
                         Llc_netInfo_t *pParentInfo)
{
    (void)pDevInfo;
    if(pParentInfo == NULL)
    {
        return;
    }
    snd_panId = pParentInfo->devInfo.panID;
    snd_collector.addrMode       = ApiMac_addrType_short;
    snd_collector.addr.shortAddr = pParentInfo->devInfo.shortAddress;
    snd_joined = true;

    /* Now that we're joined, kick off the first send timer. */
    UtilTimer_setTimeout(snd_clkHandle, SND_PERIOD_MS);
    UtilTimer_start(&snd_clkStruct);
}

static void snd_dataCnfCB(ApiMac_mcpsDataCnf_t *pDataCnf)
{
    (void)pDataCnf;
}

static void snd_disassocIndCB(ApiMac_sAddrExt_t *extAddress,
                              ApiMac_disassocateReason_t reason)
{
    (void)extAddress; (void)reason;
    snd_joined = false;
}

static void snd_disassocCnfCB(ApiMac_sAddrExt_t *extAddress,
                              ApiMac_status_t status)
{
    (void)extAddress; (void)status;
    snd_joined = false;
}

static void snd_stateChangeCB(Jdllc_states_t state)
{
    if(state == Jdllc_states_joined || state == Jdllc_states_rejoined)
    {
        snd_joined = true;
    }
    else if(state == Jdllc_states_orphan)
    {
        snd_joined = false;
    }
}

#endif /* SUBG_SENDER */