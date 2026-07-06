/******************************************************************************
 @file  main.c
 @brief Sender application entry point. Owns the sensors ONLY:
          1. init buses + sensor drivers,
          2. sample every second,
          3. format "*,<name>,<value>,...,#",
          4. queue it for the wireless layer via Subg_queueSend().

        Wireless (subg.c) is untouched -- it just transmits queued strings.

 Two tasks:
   - appThread:      runs the radio (Subg_init / Subg_process forever).
   - producerThread: inits + samples sensors, builds the string, queues it.
 *****************************************************************************/

#ifndef FREERTOS_SUPPORT
#include <ti/sysbios/BIOS.h>
#else
#include <FreeRTOS.h>
#include <task.h>
#endif

#include <pthread.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>     /* sleep() */

#include "ti_drivers_config.h"
#include <ti/drivers/dpl/HwiP.h>
#include <ti/drivers/GPIO.h>
#include <ti/drivers/I2C.h>
#include <ti/drivers/UART2.h>
#include <ti/drivers/ADC.h>

#include <inc/hw_ccfg.h>
#include <inc/hw_ccfg_simple_struct.h>

#include "subg.h"
#include "uart_helper.h"

/* Sensor drivers */
#include "sensors/sensor_filter.h"
#include "sensors/abp2.h"
#include "sensors/abp2a.h"
#include "sensors/bme690.h"
#include "sensors/hsc.h"
#include "sensors/hyt939p.h"
#include "sensors/ms5803.h"
#include "sensors/sdp33.h"
#include "sensors/sts41a.h"
#include "sensors/tmp117.h"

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

/* ssf.c (linked for JDLLC timers) references this NV config struct. */
#include "macconfig.h"
mac_Config_t Main_user1Cfg = { 0 };

#define EXTADDR_OFFSET 0x2F0

#if defined(DeviceFamily_CC13X2) || defined(DeviceFamily_CC26X2) || \
    defined(DeviceFamily_CC13X2X7) || defined(DeviceFamily_CC26X2X7) || \
    defined(DeviceFamily_CC13X1) || defined(DeviceFamily_CC26X1) || \
    defined(DeviceFamily_CC13X4) || defined(DeviceFamily_CC26X4) || \
    defined(DeviceFamily_CC26X3)
#define APP_TASK_STACK_SIZE 4096
#else
#define APP_TASK_STACK_SIZE 960
#endif
#define APP_TASK_PRIORITY   1

#define PRODUCER_TASK_STACK_SIZE 4096
#define PRODUCER_TASK_PRIORITY   1
#define PRODUCER_PERIOD_SEC      1

/* The ABP2A sensor uses the ADC (CONFIG_ADC_0). Enable this ONLY after you
   add an ADC instance named CONFIG_ADC_0 in SysConfig. Left off so the build
   works with the I2C-only sensors, which are the ones transmitted below. */
/* #define USE_ADC_SENSORS 1 */

extern ApiMac_sAddrExt_t ApiMac_extAddr;
extern void Board_init(void);
#ifdef FREERTOS_SUPPORT
extern void startRfCbThread(void);
#endif

pthread_t appThread;
pthread_t producerThread;
#ifdef OSAL_PORT2TIRTOS
static uint8_t _macTaskId;
#endif

static const uint8_t dummyExtAddr[] =
    { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

/* Sensor objects + shared buses. */
static hsc_sensor_t     hsc_sensor;
static abp2_sensor_t    abp2_sensor;
static hyt939p_sensor_t hyt_sensor;
static sdp33_sensor_t   sdp33_sensor;
static sts41a_sensor_t  sts41a_sensor;
static tmp117_sensor_t  tmp117_sensor;
static bme690_sensor_t  bme690_sensor;
#ifdef USE_ADC_SENSORS
static abp2a_sensor_t   abp2a_sensor;
#endif

static I2C_Handle   app_i2c  = NULL;
static UART2_Handle app_uart = NULL;
#ifdef USE_ADC_SENSORS
static ADC_Handle   app_adc  = NULL;
#endif
static bool         app_sensorsReady = false;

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

/* Bring up buses + sensors once (mirrors your uploaded init sequence). */
static void sensorsInit(void)
{
    if(app_sensorsReady) { return; }

    GPIO_init();
    I2C_init();
#ifdef USE_ADC_SENSORS
    ADC_init();
#endif

    GPIO_setConfig(CONFIG_GPIO_GLED, GPIO_CFG_OUT_STD | GPIO_CFG_OUT_LOW);

    app_uart = uart_helper_init(CONFIG_UART2_0, 115200U);

    I2C_Params i2c_params;
    I2C_Params_init(&i2c_params);
    i2c_params.bitRate = I2C_100kHz;
    app_i2c = I2C_open(CONFIG_I2C_0, &i2c_params);

#ifdef USE_ADC_SENSORS
    ADC_Params adc_params;
    ADC_Params_init(&adc_params);
    app_adc = ADC_open(CONFIG_ADC_0, &adc_params);
#endif

    if((app_uart == NULL) || (app_i2c == NULL)
#ifdef USE_ADC_SENSORS
       || (app_adc == NULL)
#endif
      )
    {
        return;   /* no buses -> leave unready; radio still runs */
    }

    hsc_init(&hsc_sensor, app_i2c, app_uart);
    abp2_init(&abp2_sensor, app_i2c, app_uart);
    sdp33_init(&sdp33_sensor, app_i2c, app_uart);
    hyt939p_init(&hyt_sensor, app_i2c, app_uart, 0x31);
    sts41a_init(&sts41a_sensor, app_i2c, app_uart, STS41A_I2C_ADDR_B);
    tmp117_init(&tmp117_sensor, app_i2c, app_uart);
    bme690_init(&bme690_sensor, app_i2c, app_uart);
#ifdef USE_ADC_SENSORS
    abp2a_init(&abp2a_sensor, app_adc, app_uart);
#endif

    sensor_filter_init(&hsc_sensor.pressure_filter, NULL);
    sensor_filter_init(&hsc_sensor.temperature_filter, NULL);
    sensor_filter_init(&abp2_sensor.differential_pressure_filter, NULL);
    sensor_filter_init(&abp2_sensor.temperature_filter, NULL);
    sensor_filter_init(&abp2_sensor.pressure_percent_filter, NULL);
    sensor_filter_init(&sdp33_sensor.differential_pressure_filter, NULL);
    sensor_filter_init(&sdp33_sensor.temperature_filter, NULL);
    sensor_filter_init(&sts41a_sensor.temperature_filter, NULL);
    sensor_filter_init(&hyt_sensor.relative_humidity_filter, NULL);
    sensor_filter_init(&hyt_sensor.temperature_filter, NULL);
    sensor_filter_init(&tmp117_sensor.temperature_filter, NULL);
    sensor_filter_init(&bme690_sensor.pressure_filter, NULL);
    sensor_filter_init(&bme690_sensor.temperature_filter, NULL);
    sensor_filter_init(&bme690_sensor.relative_humidity_filter, NULL);
    sensor_filter_init(&bme690_sensor.gas_resistance_filter, NULL);
#ifdef USE_ADC_SENSORS
    sensor_filter_init(&abp2a_sensor.pressure_filter, NULL);
    sensor_filter_init(&abp2a_sensor.pressure_percent_filter, NULL);
#endif

    abp2_write(&abp2_sensor);
    bme690_write(&bme690_sensor);
    hyt939p_write(&hyt_sensor);

    app_sensorsReady = true;
}

/* Read every sensor, then start next conversion (mirrors your service loop). */
static void sensorsSample(void)
{
    hsc_read_calib(&hsc_sensor);
    abp2_read_calib(&abp2_sensor);
    sdp33_read_calib(&sdp33_sensor);
    sts41a_read_calib(&sts41a_sensor);
    tmp117_read_calib(&tmp117_sensor);
    bme690_read_calib(&bme690_sensor);
    hyt939p_read_calib(&hyt_sensor);
#ifdef USE_ADC_SENSORS
    abp2a_read_calib(&abp2a_sensor);
#endif

    abp2_write(&abp2_sensor);
    bme690_write(&bme690_sensor);
    hyt939p_write(&hyt_sensor);
}

/*
 * Build "*,<name>,<value>,...,#" and queue it.
 *
 * Values come from each sensor's *_filter member. The filter stores a scaled
 * integer (filtered_value, scaled by SENSOR_FILTER_VALUE_SCALE = 1000), so
 * the real reading is filtered_value / 1000.0 -- that's what SENSOR_VAL does.
 * (This matches sensor_filter.c's get_log_value(), i.e. the same number your
 * *_log() calls print.)
 *
 * NOTE: a 15.4 MAC frame carries ~90 payload bytes. The 4 sensors enabled
 * below fit one frame; enable more only within SUBG_MSG_MAX_LEN, or split
 * into a second Subg_queueSend().
 */
#define SENSOR_VAL(f) \
    ((double)(f).filtered_value / (double)SENSOR_FILTER_VALUE_SCALE)

static void buildAndQueue(void)
{
    char line[SUBG_MSG_MAX_LEN];
    int  n = 0;

    n += snprintf(line + n, sizeof(line) - n, "*");
    n += snprintf(line + n, sizeof(line) - n, ",TMP117_T,%.2f",
                  SENSOR_VAL(tmp117_sensor.temperature_filter));
    n += snprintf(line + n, sizeof(line) - n, ",HSC_P,%.2f",
                  SENSOR_VAL(hsc_sensor.pressure_filter));
    n += snprintf(line + n, sizeof(line) - n, ",HYT_RH,%.2f",
                  SENSOR_VAL(hyt_sensor.relative_humidity_filter));
    n += snprintf(line + n, sizeof(line) - n, ",SDP33_dP,%.2f",
                  SENSOR_VAL(sdp33_sensor.differential_pressure_filter));
    n += snprintf(line + n, sizeof(line) - n, ",#");

    (void)Subg_queueSend(line);

    /* --- Remaining sensors (enable within frame budget or send separately):
    n = 0;
    n += snprintf(line + n, sizeof(line) - n, "*");
    n += snprintf(line + n, sizeof(line) - n, ",BME_P,%.2f",
                  SENSOR_VAL(bme690_sensor.pressure_filter));
    n += snprintf(line + n, sizeof(line) - n, ",BME_RH,%.2f",
                  SENSOR_VAL(bme690_sensor.relative_humidity_filter));
    n += snprintf(line + n, sizeof(line) - n, ",ABP2_dP,%.2f",
                  SENSOR_VAL(abp2_sensor.differential_pressure_filter));
    n += snprintf(line + n, sizeof(line) - n, ",ABP2A_P,%.2f",
                  SENSOR_VAL(abp2a_sensor.pressure_filter));
    n += snprintf(line + n, sizeof(line) - n, ",STS41A_T,%.2f",
                  SENSOR_VAL(sts41a_sensor.temperature_filter));
    n += snprintf(line + n, sizeof(line) - n, ",#");
    (void)Subg_queueSend(line);
    */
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

static void *producerTaskFxn(void *arg0)
{
    (void)arg0;

    sensorsInit();

    while(1)
    {
        if(app_sensorsReady)
        {
            sensorsSample();
            buildAndQueue();
        }
        sleep(PRODUCER_PERIOD_SEC);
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

    {
        pthread_attr_t      pAttrs;
        struct sched_param  pPriParam;
        int                 pRetc;

        pthread_attr_init(&pAttrs);
        pPriParam.sched_priority = PRODUCER_TASK_PRIORITY;
        pRetc  = pthread_attr_setschedparam(&pAttrs, &pPriParam);
        pRetc |= pthread_attr_setdetachstate(&pAttrs, PTHREAD_CREATE_DETACHED);
        pRetc |= pthread_attr_setstacksize(&pAttrs, PRODUCER_TASK_STACK_SIZE);
        if(pRetc != 0) { while(1) {} }
        pRetc = pthread_create(&producerThread, &pAttrs, producerTaskFxn, NULL);
        if(pRetc != 0) { while(1) {} }
    }

#ifdef FREERTOS_SUPPORT
    startRfCbThread();
    vTaskStartScheduler();
#else
    BIOS_start();
#endif
    return (0);
}