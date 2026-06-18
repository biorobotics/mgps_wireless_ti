#include "sensor_filter.h"

#include "../uart_helper.h"

#include <stdio.h>
#include <string.h>

#define SENSOR_NAME_WIDTH 7
#define SENSOR_STATE_WIDTH 20
#define SENSOR_DATA_LABEL_WIDTH 18

static int32_t abs_i32(int32_t x)
{
    return (x < 0) ? -x : x;
}

static bool is_in_zero_band(int32_t x)
{
    return abs_i32(x) <= SENSOR_FILTER_ZERO_BAND;
}

static int32_t encode_value(double value)
{
    double scaled_value = value * (double)SENSOR_FILTER_VALUE_SCALE;

    if (scaled_value >= 0.0)
    {
        return (int32_t)(scaled_value + 0.5);
    }

    return (int32_t)(scaled_value - 0.5);
}

static double decode_value(int32_t value)
{
    return (double)value / (double)SENSOR_FILTER_VALUE_SCALE;
}

static int32_t get_log_value(const sensor_filter_t *filter)
{
    if (filter == NULL)
    {
        return 0;
    }

#if MOVING_AVERAGE_FLAG
    return filter->filtered_value;
#else
    return filter->raw_value;
#endif
}

/*
 * Function: update_sta
 * General role:
 *   Updates the short-term moving-average window used for filtered output.
 *
 * Parameters:
 *   filter - Filter state to update.
 *   sample - New scaled sample value.
 *
 */
static void update_sta(sensor_filter_t *filter, int32_t sample)
{
    if (filter->sta_count < SENSOR_FILTER_STA_N)
    {
        filter->sta_buf[filter->sta_idx] = sample;
        filter->sta_sum += sample;
        filter->sta_count++;
    }
    else
    {
        filter->sta_sum -= filter->sta_buf[filter->sta_idx];
        filter->sta_buf[filter->sta_idx] = sample;
        filter->sta_sum += sample;
    }

    filter->sta_idx = (filter->sta_idx + 1) % SENSOR_FILTER_STA_N;
    filter->sta_avg = (int32_t)(filter->sta_sum / filter->sta_count);
}

/*
 * Function: update_lta
 * General role:
 *   Updates the long-term moving-average window used as the baseline.
 *
 * Parameters:
 *   filter - Filter state to update.
 *   sample - New scaled sample value.
 *
 */
static void update_lta(sensor_filter_t *filter, int32_t sample)
{
    if (filter->lta_count < SENSOR_FILTER_LTA_N)
    {
        filter->lta_buf[filter->lta_idx] = sample;
        filter->lta_sum += sample;
        filter->lta_count++;
    }
    else
    {
        filter->lta_sum -= filter->lta_buf[filter->lta_idx];
        filter->lta_buf[filter->lta_idx] = sample;
        filter->lta_sum += sample;
    }

    filter->lta_idx = (filter->lta_idx + 1) % SENSOR_FILTER_LTA_N;
    filter->lta_avg = (int32_t)(filter->lta_sum / filter->lta_count);
}

/*
 * Function: predict_sta
 * General role:
 *   Predicts the next STA average without committing the new sample.
 *
 * Parameters:
 *   filter - Filter state to inspect.
 *   sample - Candidate scaled sample value.
 *
 * Returns:
 *   Predicted STA average if the sample were accepted.
 *
 */
static int32_t predict_sta(sensor_filter_t *filter, int32_t sample)
{
    int64_t predicted_sum = filter->sta_sum;

    if (filter->sta_count < SENSOR_FILTER_STA_N)
    {
        predicted_sum += sample;
        return (int32_t)(predicted_sum / (filter->sta_count + 1));
    }

    predicted_sum -= filter->sta_buf[filter->sta_idx];
    predicted_sum += sample;

    return (int32_t)(predicted_sum / SENSOR_FILTER_STA_N);
}

/*
 * Function: get_enter_strike_direction
 * General role:
 *   Checks whether the predicted STA enters a high or low strike by ratio.
 *
 * Parameters:
 *   filter - Filter configuration and state.
 *   predicted_sta - Predicted STA average.
 *   lta - Current LTA baseline.
 *
 * Returns:
 *   Strike direction when the ratio threshold is exceeded; otherwise NONE.
 *
 */
static sensor_filter_strike_direction_t get_enter_strike_direction(sensor_filter_t *filter,
                                                                   int32_t predicted_sta,
                                                                   int32_t lta)
{
    uint32_t num = filter->config.enter_ratio_num;
    uint32_t den = filter->config.enter_ratio_den;
    int32_t predicted_mag = abs_i32(predicted_sta);
    int32_t lta_mag = abs_i32(lta);

    if ((den == 0U) || (num <= den) ||
        is_in_zero_band(predicted_sta) ||
        is_in_zero_band(lta))
    {
        return SENSOR_FILTER_STRIKE_DIRECTION_NONE;
    }

    if (((int64_t)predicted_mag * den) > ((int64_t)lta_mag * num))
    {
        return SENSOR_FILTER_STRIKE_DIRECTION_HIGH;
    }

    if (((int64_t)predicted_mag * num) < ((int64_t)lta_mag * den))
    {
        return SENSOR_FILTER_STRIKE_DIRECTION_LOW;
    }

    return SENSOR_FILTER_STRIKE_DIRECTION_NONE;
}

/*
 * Function: ratio_exit_recovered
 * General role:
 *   Checks whether the predicted STA has recovered enough to leave strike.
 *
 * Parameters:
 *   filter - Filter configuration and state.
 *   sta - Predicted STA average.
 *   lta - Current LTA baseline.
 *   strike_direction - Direction that triggered the strike.
 *
 * Returns:
 *   true if recovery matches the original strike direction; otherwise false.
 *
 */
static bool ratio_exit_recovered(sensor_filter_t *filter,
                                 int32_t sta,
                                 int32_t lta,
                                 sensor_filter_strike_direction_t strike_direction)
{
    uint32_t num = filter->config.exit_ratio_num;
    uint32_t den = filter->config.exit_ratio_den;
    int32_t sta_mag = abs_i32(sta);
    int32_t lta_mag = abs_i32(lta);
    bool still_too_high;
    bool still_too_low;

    if ((den == 0U) || (num <= den) ||
        is_in_zero_band(sta) ||
        is_in_zero_band(lta))
    {
        return false;
    }

    still_too_high = ((int64_t)sta_mag * den) > ((int64_t)lta_mag * num);
    still_too_low = ((int64_t)sta_mag * num) < ((int64_t)lta_mag * den);

    if (strike_direction == SENSOR_FILTER_STRIKE_DIRECTION_HIGH)
    {
        return !still_too_high;
    }

    if (strike_direction == SENSOR_FILTER_STRIKE_DIRECTION_LOW)
    {
        return !still_too_low;
    }

    return false;
}

/*
 * Function: should_enter_strike
 * General role:
 *   Decides whether the new sample starts a strike.
 *
 * Parameters:
 *   filter - Filter configuration and state.
 *   sample - New scaled sample value.
 *
 * Returns:
 *   Strike direction when a strike starts; otherwise NONE.
 *
 */
static sensor_filter_strike_direction_t should_enter_strike(sensor_filter_t *filter,
                                                            int32_t sample)
{
    int32_t predicted_sta;

    if (!filter->config.enabled)
    {
        return SENSOR_FILTER_STRIKE_DIRECTION_NONE;
    }

    if ((filter->sta_count < SENSOR_FILTER_STA_N) ||
        (filter->lta_count < SENSOR_FILTER_LTA_N))
    {
        return SENSOR_FILTER_STRIKE_DIRECTION_NONE;
    }

    predicted_sta = predict_sta(filter, sample);

    return get_enter_strike_direction(filter, predicted_sta, filter->lta_avg);
}

/*
 * Function: should_exit_strike
 * General role:
 *   Decides whether the current strike should end.
 *
 * Parameters:
 *   filter - Filter configuration and state.
 *   sample - New scaled sample value.
 *
 * Returns:
 *   true when the predicted STA has recovered enough to exit strike.
 *
 */
static bool should_exit_strike(sensor_filter_t *filter, int32_t sample)
{
    int32_t predicted_sta = predict_sta(filter, sample);

    return ratio_exit_recovered(filter,
                                predicted_sta,
                                filter->lta_avg,
                                filter->strike_direction);
}

/*
 * Function: sensor_filter_init
 * General role:
 *   Clears the filter state and applies either caller-provided or default
 *   strike settings.
 *
 * Parameters:
 *   filter - Filter state to initialize.
 *   config - Optional filter configuration; NULL selects defaults.
 *
 */
void sensor_filter_init(sensor_filter_t *filter,
                        const sensor_filter_config_t *config)
{
    if (filter == NULL)
    {
        return;
    }

    memset(filter, 0, sizeof(sensor_filter_t));

    if (config != NULL)
    {
        filter->config = *config;
        return;
    }

    filter->config.enter_ratio_num = 12;
    filter->config.enter_ratio_den = 10;
    filter->config.exit_ratio_num = 11;
    filter->config.exit_ratio_den = 10;
    filter->config.max_strike_samples = 8;
    filter->config.enabled = true;
}

/*
 * Function: sensor_filter_reset
 * General role:
 *   Clears the runtime filter state while preserving the current config.
 *
 * Parameters:
 *   filter - Filter state to reset.
 *
 */
void sensor_filter_reset(sensor_filter_t *filter)
{
    sensor_filter_config_t old_config;

    if (filter == NULL)
    {
        return;
    }

    old_config = filter->config;
    memset(filter, 0, sizeof(sensor_filter_t));
    filter->config = old_config;
}

/*
 * Function: sensor_filter_update
 * General role:
 *   Processes one scaled sample, updates strike state, and updates the
 *   filtered output when the sample is accepted.
 *
 * Parameters:
 *   filter - Filter state to update.
 *   sample - New scaled sample value.
 *
 * Returns:
 *   Filter event describing the result of this sample.
 *
 */
sensor_filter_event_t sensor_filter_update(sensor_filter_t *filter,
                                           int32_t sample)
{
    sensor_filter_strike_direction_t strike_direction;

    if (filter == NULL)
    {
        return SENSOR_FILTER_EVENT_NONE;
    }

    filter->raw_value = sample;
    filter->last_event = SENSOR_FILTER_EVENT_NONE;

    if (!filter->initialized)
    {
        filter->filtered_value = sample;
        filter->initialized = true;

        update_sta(filter, sample);
        update_lta(filter, sample);

        return SENSOR_FILTER_EVENT_NONE;
    }

    if ((filter->sta_count < SENSOR_FILTER_STA_N) ||
        (filter->lta_count < SENSOR_FILTER_LTA_N))
    {
        update_sta(filter, sample);
        update_lta(filter, sample);
        filter->filtered_value = filter->sta_avg;

        return SENSOR_FILTER_EVENT_NONE;
    }

    if (!filter->in_strike)
    {
        strike_direction = should_enter_strike(filter, sample);

        if (strike_direction != SENSOR_FILTER_STRIKE_DIRECTION_NONE)
        {
            filter->in_strike = true;
            filter->strike_sample_count = 1;
            filter->last_strike_ticks = 0;
            filter->strike_direction = strike_direction;
            filter->last_event = SENSOR_FILTER_EVENT_STRIKE_START;

            return filter->last_event;
        }

        update_sta(filter, sample);
        update_lta(filter, sample);
        filter->filtered_value = filter->sta_avg;

        return SENSOR_FILTER_EVENT_NONE;
    }

    filter->strike_sample_count++;

    if (should_exit_strike(filter, sample))
    {
        filter->in_strike = false;
        filter->last_strike_ticks = filter->strike_sample_count;
        filter->strike_sample_count = 0;
        filter->strike_direction = SENSOR_FILTER_STRIKE_DIRECTION_NONE;

        update_sta(filter, sample);
        update_lta(filter, sample);
        filter->filtered_value = filter->sta_avg;
        filter->last_event = SENSOR_FILTER_EVENT_STRIKE_END;

        return filter->last_event;
    }

    if (filter->strike_sample_count >= filter->config.max_strike_samples)
    {
        filter->in_strike = false;
        filter->last_strike_ticks = 0;
        filter->strike_sample_count = 0;
        filter->strike_direction = SENSOR_FILTER_STRIKE_DIRECTION_NONE;

        update_sta(filter, sample);
        update_lta(filter, sample);
        filter->filtered_value = filter->sta_avg;
        filter->last_event = SENSOR_FILTER_EVENT_STRIKE_TIMEOUT;

        return filter->last_event;
    }

    filter->last_event = SENSOR_FILTER_EVENT_STRIKE_ACTIVE;
    return filter->last_event;
}

/*
 * Function: sensor_filter_update_value_with_event
 * General role:
 *   Converts one floating-point sample into filter units, updates the filter,
 *   and returns the filtered floating-point value.
 *
 * Parameters:
 *   filter - Filter state to update.
 *   value - New sample in engineering units.
 *   event - Optional output receiving the filter event.
 *
 * Returns:
 *   Filtered value in engineering units.
 *
 */
double sensor_filter_update_value_with_event(sensor_filter_t *filter,
                                             double value,
                                             sensor_filter_event_t *event)
{
    sensor_filter_event_t local_event;

    if (filter == NULL)
    {
        if (event != NULL)
        {
            *event = SENSOR_FILTER_EVENT_NONE;
        }

        return value;
    }

    local_event = sensor_filter_update(filter, encode_value(value));

    if (event != NULL)
    {
        *event = local_event;
    }

    return decode_value(get_log_value(filter));
}

/*
 * Function: sensor_filter_report_strike_event
 * General role:
 *   Prints one short-strike message when a strike exits within the allowed
 *   sample window.
 *
 * Parameters:
 *   uart - Open UART handle used for printing.
 *   log_buffer - Sensor-owned buffer reused for formatted output.
 *   log_buffer_size - Size of the provided log buffer.
 *   sensor_name - Sensor label for the UART line.
 *   field_name - Modality label for the UART line.
 *   filter - Filter state that owns the strike duration.
 *   event - Filter event from the current update.
 *
 */
void sensor_filter_report_strike_event(UART2_Handle uart,
                                       char *log_buffer,
                                       size_t log_buffer_size,
                                       const char *sensor_name,
                                       const char *field_name,
                                       sensor_filter_t *filter,
                                       sensor_filter_event_t event)
{
    uint16_t strike_ticks;

    if ((uart == NULL) || (log_buffer == NULL) || (sensor_name == NULL) ||
        (field_name == NULL) || (filter == NULL))
    {
        return;
    }

    if (event != SENSOR_FILTER_EVENT_STRIKE_END)
    {
        return;
    }

    strike_ticks = filter->last_strike_ticks;

    if ((strike_ticks == 0U) || (strike_ticks > filter->config.max_strike_samples))
    {
        return;
    }

    snprintf(log_buffer, log_buffer_size,
             "%-*s | event=%-*s | %-*s=%u ticks\r\n",
             SENSOR_NAME_WIDTH, sensor_name,
             SENSOR_STATE_WIDTH, "STRIKE_SHORT",
             SENSOR_DATA_LABEL_WIDTH, field_name,
             strike_ticks);
    uart_helper_write_line(uart, log_buffer);
}
