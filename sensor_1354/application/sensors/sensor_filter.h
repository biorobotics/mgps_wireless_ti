#ifndef SENSOR_FILTER_H
#define SENSOR_FILTER_H

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include <ti/drivers/UART2.h>

#ifndef MOVING_AVERAGE_FLAG
#define MOVING_AVERAGE_FLAG 1
#endif

#ifndef SENSOR_FILTER_STA_N
#define SENSOR_FILTER_STA_N 3
#endif

#ifndef SENSOR_FILTER_LTA_N
#define SENSOR_FILTER_LTA_N 50
#endif

#ifndef SENSOR_FILTER_VALUE_SCALE
#define SENSOR_FILTER_VALUE_SCALE 1000
#endif

#ifndef SENSOR_FILTER_ZERO_BAND
#define SENSOR_FILTER_ZERO_BAND SENSOR_FILTER_VALUE_SCALE
#endif

typedef enum
{
    SENSOR_FILTER_EVENT_NONE = 0,
    SENSOR_FILTER_EVENT_STRIKE_START,
    SENSOR_FILTER_EVENT_STRIKE_ACTIVE,
    SENSOR_FILTER_EVENT_STRIKE_END,
    SENSOR_FILTER_EVENT_STRIKE_TIMEOUT
} sensor_filter_event_t;

typedef enum
{
    SENSOR_FILTER_STRIKE_DIRECTION_NONE = 0,
    SENSOR_FILTER_STRIKE_DIRECTION_HIGH,
    SENSOR_FILTER_STRIKE_DIRECTION_LOW
} sensor_filter_strike_direction_t;

typedef struct
{
    /* Enter strike when |STA| moves outside this ratio from |LTA|. */
    uint32_t enter_ratio_num;
    uint32_t enter_ratio_den;

    /* Exit strike when |STA| returns within this ratio from |LTA|. */
    uint32_t exit_ratio_num;
    uint32_t exit_ratio_den;

    /* Treat longer strikes as a real level change after this many samples. */
    uint16_t max_strike_samples;

    bool enabled;

} sensor_filter_config_t;

typedef struct
{
    int32_t sta_buf[SENSOR_FILTER_STA_N];
    int32_t lta_buf[SENSOR_FILTER_LTA_N];

    int64_t sta_sum;
    int64_t lta_sum;

    uint16_t sta_idx;
    uint16_t lta_idx;

    uint16_t sta_count;
    uint16_t lta_count;

    int32_t raw_value;
    int32_t filtered_value;

    int32_t sta_avg;
    int32_t lta_avg;

    bool in_strike;
    bool initialized;

    uint16_t strike_sample_count;
    uint16_t last_strike_ticks;
    sensor_filter_strike_direction_t strike_direction;

    sensor_filter_event_t last_event;

    sensor_filter_config_t config;

} sensor_filter_t;

void sensor_filter_init(sensor_filter_t *filter,
                        const sensor_filter_config_t *config);

void sensor_filter_reset(sensor_filter_t *filter);

sensor_filter_event_t sensor_filter_update(sensor_filter_t *filter,
                                           int32_t sample);
double sensor_filter_update_value_with_event(sensor_filter_t *filter,
                                             double value,
                                             sensor_filter_event_t *event);
void sensor_filter_report_strike_event(UART2_Handle uart,
                                       char *log_buffer,
                                       size_t log_buffer_size,
                                       const char *sensor_name,
                                       const char *field_name,
                                       sensor_filter_t *filter,
                                       sensor_filter_event_t event);

#endif
