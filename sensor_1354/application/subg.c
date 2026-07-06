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
#include "ssf.h"
#include "smsgs.h"
#include "util_timer.h"
#include <semaphore.h>
#include <ti/drivers/dpl/HwiP.h>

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

/* Outbound message queue: producer (any task, via Subg_queueSend) writes,
   the sender's own send cycle (task context) drains. Mutex-protected since
   the producer may be a different task than the one calling Subg_process(). */
#define SND_QUEUE_DEPTH     8

static char             snd_queue[SND_QUEUE_DEPTH][SUBG_MSG_MAX_LEN];
static uint8_t           snd_qHead = 0;   /* next slot to write */
static uint8_t           snd_qTail = 0;   /* next slot to read  */
/* Guarded with HwiP_disable()/HwiP_restore() rather than a pthread mutex:
   TI's POSIX layer on this toolchain doesn't provide
   PTHREAD_MUTEX_INITIALIZER, and switching to pthread_mutex_init() would
   need to run before either task touches the queue -- but appThread and
   producerThread start via two independent pthread_create() calls with no
   guaranteed ordering, so that init could race. HwiP_disable/restore needs
   no initialization at all and is already used elsewhere in this codebase
   (main.c's assertHandler), so it works safely regardless of task start
   order and under either FreeRTOS or SYS/BIOS. */

#define SND_PERIOD_MS       1000

static bool           snd_joined    = false;
static bool           snd_everJoinTried = false;  /* has Jdllc_join() been
                                                      called at least once? */
static uint8_t        snd_orphanTicks = 0;   /* consecutive watchdog ticks
                                                spent stuck in orphan state */
static uint8_t        snd_consecFailures = 0; /* our own count of back-to-back
                                                  failed sends -- see
                                                  snd_dataCnfCB() */
static volatile bool  snd_forceReconnect = false; /* set from callback/MAC
   context when a fresh join is needed; acted on ONLY from the top of
   Subg_process(). JDLLC's own internals never call MAC requests (like
   ApiMac_mlmeScanReq via Jdllc_join) directly from inside another MAC
   callback's dispatch -- they always defer via an event flag processed
   later at the top level. Calling Jdllc_join() straight from a data-confirm
   callback breaks that pattern and was silently not working; this flag
   fixes it by deferring the actual join to a safe, top-level context. */

/* How many consecutive failed (non-success) data confirms we require, at the
   APP level, before declaring the collector gone and forcing a fresh join.
   We track this ourselves rather than relying on JDLLC's internal
   CONFIG_MAX_DATA_FAILURES threshold, because that constant's value isn't
   known/controllable from this file, and each failed attempt already costs
   a full CSMA/retry timeout cycle -- so an unknown, possibly large threshold
   can make JDLLC's own detection take far longer than expected, which looks
   identical to "never recovers." This gives us a fast, known, tunable path. */
#define SND_MAX_CONSEC_FAILURES   3
static uint16_t       snd_panId     = 0;
static ApiMac_sAddr_t snd_collector = {0};
static uint8_t        snd_handle    = 0;

static ClockP_Struct  snd_clkStruct;
static ClockP_Handle  snd_clkHandle = NULL;

static void snd_recordSendResult(ApiMac_status_t status);
static void snd_dataCnfCB(ApiMac_mcpsDataCnf_t *pDataCnf);
static void snd_timeoutCb(uintptr_t arg);
static void snd_setSendTimer(void);
static bool snd_dequeue(char *out, size_t outLen);
static void snd_tryJoin(void);
static void snd_reconnectWatchdog(void);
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

/* Arm/re-arm the one-shot send timer for SND_PERIOD_MS. Stop first if it's
   still active, exactly like the stock sensor's Ssf_setReadingClock(); a bare
   start on an already-active timer is ignored, which caused "sends once". */
static void snd_setSendTimer(void)
{
    if(UtilTimer_isActive(&snd_clkStruct) == true)
    {
        UtilTimer_stop(&snd_clkStruct);
    }
    UtilTimer_setTimeout(snd_clkHandle, SND_PERIOD_MS);
    UtilTimer_start(&snd_clkStruct);
}

#ifdef OSAL_PORT2TIRTOS
void Subg_init(uint8_t macTaskId)
#else
void Subg_init(void)
#endif
{
    void *sem;
#ifdef OSAL_PORT2TIRTOS
    sem = subg_initMac(macTaskId);
#else
    sem = subg_initMac(0);
#endif

    Jdllc_init(&snd_macCallbacks, &snd_jdllcCallbacks);
    ApiMac_registerCallbacks(&snd_macCallbacks);

    /* CRITICAL: ssf.c is linked into this build and JDLLC drives ssf.c's
       timers (scan backoff, poll, etc.). Every one of those timer callbacks
       ends with sem_post(sensorSem). Ssf_init() is what stores that
       semaphore. Without this call sensorSem stays NULL and the first JDLLC
       timer callback faults on sem_post(NULL) -- which is the bus fault we
       were chasing. Pass the MAC semaphore, exactly as stock Sensor_init. */
    Ssf_init(sem);

#ifdef FEATURE_MAC_SECURITY
    /* Match the collector: security enabled in SysConfig requires the JDLLC
       security to be initialized before joining. Fresh device -> counter 0. */
    Jdllc_securityInit(0, NULL);
#endif

    /* Construct AND start the periodic 1-second timer here, in task context
       (Subg_init runs in the app task). It drives both the send cycle and
       the reconnect watchdog below, so it must run from boot regardless of
       join state -- gating its start on snd_joined would mean the watchdog
       never fires while the collector has never been found, which is
       exactly the "never reconnects" bug this exists to fix. One-shot +
       manual re-arm each tick mirrors the stock sensor's reading clock. */
    snd_clkHandle = UtilTimer_construct(&snd_clkStruct,
                                        snd_timeoutCb,
                                        SND_PERIOD_MS,
                                        0,      /* one-shot */
                                        false,  /* start explicitly below */
                                        0);
    snd_setSendTimer();

    /* Kick off join. Completion arrives via snd_joinedCB. */
    Util_setEvent(&Subg_events, SUBG_START_EVT);
}

/* Loop structured exactly like the stock Sensor_process: handle app events
   first, pump JDLLC, and ONLY block in ApiMac_processIncoming() when there
   are no pending events. ApiMac_processIncoming() is a BLOCKING message pump,
   not a poll -- calling it every pass unconditionally faults once a data
   confirm is in flight, which is what happened after the first send. */
void Subg_process(void)
{
    /* Handle a forced reconnect flagged by snd_recordSendResult() (from
       either the data-confirm callback or a synchronous send rejection).
       Acted on HERE -- top of the top-level task loop -- rather than from
       inside the callback that set it, matching how JDLLC's own internals
       always defer new MAC requests to this kind of top-level processing
       point instead of issuing them from within another callback. */
    if(snd_forceReconnect)
    {
        snd_forceReconnect = false;
        snd_orphanTicks = 0;
        snd_tryJoin();
    }

    if(Subg_events & SUBG_START_EVT)
    {
        snd_tryJoin();
        Util_clearEvent(&Subg_events, SUBG_START_EVT);
    }

    if(Subg_events & SUBG_SEND_EVT)
    {
        if(snd_joined)
        {
            snd_send();
        }
        else
        {
            /* Not connected -- check whether JDLLC is stuck (accessDenied,
               or reset to initWaiting after a disassociation) and needs an
               explicit nudge to try again. Runs on the same 1-second cadence
               as sending. See snd_reconnectWatchdog() for why only these
               two states need help; "joining" and "orphan" already retry
               themselves inside jdllc.c. */
            snd_reconnectWatchdog();
        }
        /* Re-arm for the next cycle (task context -- safe). Always re-arm:
           the timer runs continuously from boot, not just once joined. */
        snd_setSendTimer();
        Util_clearEvent(&Subg_events, SUBG_SEND_EVT);
    }

    /* Advance the JDLLC state machine (drives association, keeps scanning if
       the collector isn't up yet). */
    Jdllc_process();

    /* Block for the next MAC message/event only when all app events are
       handled. The send timer posts the MAC semaphore to wake this. */
    if(Subg_events == 0)
    {
        ApiMac_processIncoming();
    }
}

/*!
 * @brief  Public API: queue a string for transmission. Thread-safe; may be
 *         called from any task, not just the one running Subg_process().
 */
bool Subg_queueSend(const char *str)
{
    bool ok = false;
    uintptr_t key;

    if(str == NULL)
    {
        return false;
    }

    key = HwiP_disable();

    uint8_t next = (uint8_t)((snd_qHead + 1) % SND_QUEUE_DEPTH);
    if(next != snd_qTail)   /* room available */
    {
        strncpy(snd_queue[snd_qHead], str, SUBG_MSG_MAX_LEN - 1);
        snd_queue[snd_qHead][SUBG_MSG_MAX_LEN - 1] = '\0';
        snd_qHead = next;
        ok = true;
    }
    /* else: queue full -- drop the message rather than block the caller. */

    HwiP_restore(key);
    return ok;
}

/* Pop the oldest queued message into out (task-context only). Returns false
   if the queue is empty. */
static bool snd_dequeue(char *out, size_t outLen)
{
    bool ok = false;
    uintptr_t key = HwiP_disable();

    if(snd_qTail != snd_qHead)
    {
        strncpy(out, snd_queue[snd_qTail], outLen - 1);
        out[outLen - 1] = '\0';
        snd_qTail = (uint8_t)((snd_qTail + 1) % SND_QUEUE_DEPTH);
        ok = true;
    }
    HwiP_restore(key);

    return ok;
}

/*!
 * @brief  Transmit the next queued message to the collector, if any.
 *         Called on the normal 1-second send cadence. If nothing is queued
 *         this cycle, it's a no-op -- the radio is untouched.
 */
static void snd_send(void)
{
    ApiMac_mcpsDataReq_t dataReq;
    char msg[SUBG_MSG_MAX_LEN];

    if(!snd_joined)
    {
        return;
    }

    /* Nothing queued -- nothing to send this cycle. */
    if(!snd_dequeue(msg, sizeof(msg)))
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
    dataReq.msdu.len      = (uint16_t)strlen(msg);
    dataReq.msdu.p        = (uint8_t *)msg;

    /* ApiMac_mcpsDataReq() consumes/copies the payload synchronously within
       this call (confirmed against the stock sensor, which frees its msg
       buffer immediately after this call returns) -- so it's safe to point
       msdu.p at this local stack buffer; nothing holds the pointer after
       the call returns. */
    {
        ApiMac_status_t txStatus = ApiMac_mcpsDataReq(&dataReq);

        /* A synchronous non-success return (e.g. transactionOverflow, if the
           MAC is still busy retrying a previous send whose ACK timeout ran
           longer than our send period) means the request was REJECTED and
           will NEVER generate an async data confirm -- so it would silently
           never reach snd_dataCnfCB() at all. Count it as a failure here too,
           through the same shared counter, so a collector that's gone still
           gets detected even if every retry-in-flight starves out our
           confirm-based counting. */
        if(txStatus != ApiMac_status_success)
        {
            snd_recordSendResult(txStatus);
        }
    }
}

/* Timer expiry (clock/SWI context): flag a send and wake the blocked loop by
   posting the MAC semaphore. Do NOT transmit from here -- the actual send
   happens in Subg_process(), in task context. */
static void snd_timeoutCb(uintptr_t arg)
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
    snd_orphanTicks = 0;

    /* Timer already runs continuously from boot (started in Subg_init), so
       nothing to arm here -- just record that we're connected. */
}

/*!
 * @brief  Called after every data confirm (chained behind JDLLC's own
 *         internal dataCnfCb -- this runs in task context, same call stack
 *         as ApiMac_processIncoming(), so it's safe to call Jdllc_join()
 *         directly from here).
 *
 *         Tracks consecutive send failures ourselves instead of waiting on
 *         JDLLC's internal orphan-scan path, which can take an unknown
 *         (and possibly very long) time to even notice the collector is
 *         gone. After SND_MAX_CONSEC_FAILURES failures in a row, sets
 *         snd_forceReconnect -- it does NOT call Jdllc_join() itself. This
 *         callback runs nested inside the MAC's own callback dispatch
 *         (inside ApiMac_processIncoming(), inside JDLLC's own dataCnfCb),
 *         and JDLLC's own internals never issue a new MAC request (like the
 *         scan request inside Jdllc_join()) from within another callback's
 *         dispatch -- they always defer via a flag/event handled later at
 *         the top level. The actual join happens in Subg_process(), which
 *         checks snd_forceReconnect right at the top, outside any callback
 *         context.
 */
static void snd_recordSendResult(ApiMac_status_t status)
{
    if(status == ApiMac_status_success)
    {
        snd_consecFailures = 0;
        return;
    }

    snd_consecFailures++;
    if(snd_consecFailures >= SND_MAX_CONSEC_FAILURES)
    {
        snd_consecFailures = 0;
        snd_joined = false;        /* declare disconnected right now */
        snd_forceReconnect = true; /* acted on at the top of Subg_process() */
    }
}

static void snd_dataCnfCB(ApiMac_mcpsDataCnf_t *pDataCnf)
{
    if(pDataCnf == NULL)
    {
        return;
    }

    snd_recordSendResult(pDataCnf->status);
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
        snd_orphanTicks = 0;
    }
    else
    {
        /* Any other state (orphan, accessDenied, initWaiting, joining) means
           we are not currently able to send. */
        snd_joined = false;
    }
}

/* Wrap Jdllc_join() so we remember an attempt has been made -- the watchdog
   below must not act until at least one join has actually been kicked off. */
static void snd_tryJoin(void)
{
    snd_everJoinTried = true;
    Jdllc_join();
}

/* How many consecutive 1-second watchdog ticks we let JDLLC's own orphan-scan
   retry run before giving up on it and forcing a fresh full join instead. */
#define SND_ORPHAN_FALLBACK_TICKS   5

/*!
 * @brief  Runs every 1-second tick while not joined.
 *
 * Handles THREE distinct stuck cases, differently:
 *
 *  - Jdllc_states_accessDenied: the collector rejected association (PAN at
 *    capacity / access denied). JDLLC lands here and simply stops -- no
 *    scan-backoff clock is scheduled from this state. We force a fresh join
 *    immediately.
 *
 *  - Jdllc_states_initWaiting (after at least one join attempt): a
 *    disassociation resets JDLLC straight back to initWaiting, which is
 *    otherwise the pre-first-join idle state; nothing re-triggers scanning
 *    from here on its own. We force a fresh join immediately.
 *
 *  - Jdllc_states_orphan: JDLLC DOES retry this on its own via an orphan
 *    scan -- but an orphan scan only succeeds if the SAME collector still
 *    remembers this device in its association table. If the collector
 *    rebooted (as ours does, with no NV), its table is empty and the orphan
 *    scan can retry forever without ever succeeding. So after
 *    SND_ORPHAN_FALLBACK_TICKS seconds stuck here, we give up on orphan
 *    recovery and force a full fresh join (the same path used for a
 *    first-time connection), which works regardless of whether the
 *    collector remembers us.
 *
 *  Jdllc_states_joining is left alone -- JDLLC's own active-scan backoff is
 *  already retrying, and that path doesn't depend on the collector
 *  "remembering" anything, so there's nothing for us to fix there.
 */
static void snd_reconnectWatchdog(void)
{
    Jdllc_states_t state;

    if(!snd_everJoinTried)
    {
        return;
    }

    state = (Jdllc_states_t)Jdllc_getProvState();

    if((state == Jdllc_states_accessDenied) ||
       (state == Jdllc_states_initWaiting))
    {
        snd_orphanTicks = 0;
        snd_tryJoin();
        return;
    }

    if(state == Jdllc_states_orphan)
    {
        snd_orphanTicks++;
        if(snd_orphanTicks >= SND_ORPHAN_FALLBACK_TICKS)
        {
            snd_orphanTicks = 0;
            snd_tryJoin();
        }
        return;
    }

    /* Jdllc_states_joining -- JDLLC is already retrying its own scan. */
    snd_orphanTicks = 0;
}

#endif /* SUBG_SENDER */