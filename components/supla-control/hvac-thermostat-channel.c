/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/hvac-thermostat-channel.h"

#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <math.h>
#include <nvs.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <esp_log.h>
#include <esp_timer.h>
#include <esp-supla.h>
#include <libsupla/device.h>
#include <hvac-source-channel.h>
#include <thermometer-channel.h>

static const char *TAG = "THERMOSTAT";
#define THERMOSTAT_DEFAULT_POLL_INTERVAL_MS 10000
#define THERMOSTAT_COUNTDOWN_INTERVAL_MS 1000
#define THERMOSTAT_DEFAULT_MIN_SETPOINT_C 0.0f
#define THERMOSTAT_DEFAULT_MAX_SETPOINT_C 40.0f
#define THERMOSTAT_MIN_HYSTERESIS_C 0.1f
#define THERMOSTAT_MIN_VALID_EPOCH 1577836800

enum {
    HVAC_TEMPERATURE_INDEX_FREEZE_PROTECTION = 0,
    HVAC_TEMPERATURE_INDEX_ECO = 1,
    HVAC_TEMPERATURE_INDEX_COMFORT = 2,
    HVAC_TEMPERATURE_INDEX_BOOST = 3,
    HVAC_TEMPERATURE_INDEX_HEAT_PROTECTION = 4,
    HVAC_TEMPERATURE_INDEX_HYSTERESIS = 5,
    HVAC_TEMPERATURE_INDEX_BELOW_ALARM = 6,
    HVAC_TEMPERATURE_INDEX_ABOVE_ALARM = 7,
    HVAC_TEMPERATURE_INDEX_AUX_MIN_SETPOINT = 8,
    HVAC_TEMPERATURE_INDEX_AUX_MAX_SETPOINT = 9,
    HVAC_TEMPERATURE_INDEX_ROOM_MIN = 10,
    HVAC_TEMPERATURE_INDEX_ROOM_MAX = 11,
    HVAC_TEMPERATURE_INDEX_AUX_MIN = 12,
    HVAC_TEMPERATURE_INDEX_AUX_MAX = 13,
    HVAC_TEMPERATURE_INDEX_HYSTERESIS_MIN = 14,
    HVAC_TEMPERATURE_INDEX_HYSTERESIS_MAX = 15,
    HVAC_TEMPERATURE_INDEX_HEAT_COOL_OFFSET_MIN = 16,
    HVAC_TEMPERATURE_INDEX_HEAT_COOL_OFFSET_MAX = 17,
    HVAC_TEMPERATURE_INDEX_AUX_HYSTERESIS = 18,
};

struct thermostat_nvs_state {
    TChannelConfig_HVAC           hvac_config;
    TChannelConfig_WeeklySchedule schedule;
    float                         manual_setpoint_c;
    bool                          hvac_config_valid;
    bool                          schedule_valid;
    bool                          weekly_schedule;
    bool                          manual_enabled;
};

struct thermostat_channel_data {
    thermometer_t              *fallback_thermometer;
    relay_t                    *relay;
    struct hvac_controller      controller;
    enum hvac_controller_mode   operation_mode;
    supla_channel_t            *supla_channel;
    supla_channel_t            *thermometer_channel;
    supla_channel_t            *aux_thermometer_channel;
    supla_channel_t            *heat_or_cold_source_channel;
    unsigned char               aux_thermometer_type;
    esp_timer_handle_t          timer;
    esp_timer_handle_t          countdown_timer;
    SemaphoreHandle_t           mutex;
    uint32_t                    poll_interval_ms;
    uint32_t                    seconds_left;
    struct thermostat_nvs_state nvs_state;
    bool                        sensor_error;
    bool                        main_sensor_error;
    bool                        clock_error;
};

static int thermostat_channel_id(const struct thermostat_channel_data *data)
{
    return supla_channel_get_assigned_number(data->supla_channel);
}

static bool is_thermometer_channel(supla_channel_t *channel)
{
    supla_channel_config_t config;

    if (!channel || supla_channel_get_config(channel, &config) != SUPLA_RESULT_TRUE)
        return false;

    switch (config.type) {
    case SUPLA_CHANNELTYPE_THERMOMETER:
    case SUPLA_CHANNELTYPE_THERMOMETERDS18B20:
    case SUPLA_CHANNELTYPE_DHT11:
    case SUPLA_CHANNELTYPE_DHT21:
    case SUPLA_CHANNELTYPE_DHT22:
    case SUPLA_CHANNELTYPE_AM2301:
    case SUPLA_CHANNELTYPE_AM2302:
    case SUPLA_CHANNELTYPE_HUMIDITYANDTEMPSENSOR:
        return true;
    default:
        return false;
    }
}

static supla_channel_t *find_thermometer_channel(supla_channel_t *channel,
                                                 unsigned char    channel_number)
{
    supla_dev_t *device = supla_channel_get_assigned_device(channel);
    if (!device)
        return NULL;

    supla_channel_t *thermometer_channel = supla_dev_get_channel_by_num(device, channel_number);
    return is_thermometer_channel(thermometer_channel) ? thermometer_channel : NULL;
}

static supla_channel_t *find_heat_or_cold_source_channel(supla_channel_t *channel,
                                                         unsigned char    channel_number)
{
    supla_dev_t *device = supla_channel_get_assigned_device(channel);
    if (!device)
        return NULL;

    supla_channel_t *source_channel = supla_dev_get_channel_by_num(device, channel_number);
    return hvac_source_channel_is_valid(source_channel) ? source_channel : NULL;
}

static bool is_initialized_thermometer(const thermometer_t *thermometer)
{
    return thermometer && thermometer->initialized && thermometer->backend &&
           thermometer->backend->read_measurements;
}

static bool is_initialized_relay(const relay_t *relay)
{
    return relay && relay->initialized && relay->backend && relay->backend->set_state &&
           relay->backend->get_state;
}

static int16_t temperature_to_protocol(float temperature_c)
{
    float scaled = temperature_c * 100.0f;
    return (int16_t)(scaled + (scaled < 0.0f ? -0.5f : 0.5f));
}

static float temperature_from_protocol(int16_t temperature)
{
    return temperature / 100.0f;
}

static int thermostat_options_from_hvac_config(struct thermostat_channel_data *data,
                                               const TChannelConfig_HVAC      *hvac_config,
                                               struct hvac_controller_options *options)
{
    if (!hvac_config || !options)
        return ESP_ERR_INVALID_ARG;

    if (hvac_config->AntiFreezeAndOverheatProtectionEnabled > 1 ||
        hvac_config->AuxMinMaxSetpointEnabled > 1 ||
        hvac_config->TemperatureSetpointChangeSwitchesToManualMode > 1)
        return ESP_ERR_INVALID_ARG;
    if (hvac_config->UseSeparateHeatCoolOutputs)
        return ESP_ERR_NOT_SUPPORTED;

    if (hvac_config->UsedAlgorithm != SUPLA_HVAC_ALGORITHM_NOT_SET &&
        !(hvac_config->AvailableAlgorithms & hvac_config->UsedAlgorithm))
        return ESP_ERR_INVALID_ARG;

    if (hvac_config->UsedAlgorithm == SUPLA_HVAC_ALGORITHM_NOT_SET ||
        hvac_config->UsedAlgorithm == SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_MIDDLE) {
        options->algorithm = HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_MIDDLE;
    } else if (hvac_config->UsedAlgorithm == SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_AT_MOST) {
        options->algorithm = HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST;
    } else {
        ESP_LOGE(TAG, "ch[%d]: unsupported HVAC algorithm: %u", thermostat_channel_id(data),
                 hvac_config->UsedAlgorithm);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (hvac_config->TemperatureControlType ==
        SUPLA_HVAC_TEMPERATURE_CONTROL_TYPE_AUX_HEATER_COOLER_TEMPERATURE) {
        options->temperature_source = HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY;
    } else if (hvac_config->TemperatureControlType ==
                   SUPLA_HVAC_TEMPERATURE_CONTROL_TYPE_NOT_SUPPORTED ||
               hvac_config->TemperatureControlType ==
                   SUPLA_HVAC_TEMPERATURE_CONTROL_TYPE_ROOM_TEMPERATURE) {
        options->temperature_source = HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM;
    } else {
        ESP_LOGE(TAG, "ch[%d]: unsupported HVAC temperature control type: %u",
                 thermostat_channel_id(data), hvac_config->TemperatureControlType);
        return ESP_ERR_NOT_SUPPORTED;
    }

    if (hvac_config->MinOnTimeS > 600 || hvac_config->MinOffTimeS > 600)
        return ESP_ERR_INVALID_ARG;
    options->min_on_time_ms = (uint32_t)hvac_config->MinOnTimeS * 1000;
    options->min_off_time_ms = (uint32_t)hvac_config->MinOffTimeS * 1000;

    switch (hvac_config->OutputValueOnError) {
    case -100:
        options->output_on_error = HVAC_CONTROLLER_OUTPUT_COOLING;
        break;
    case 0:
        options->output_on_error = HVAC_CONTROLLER_OUTPUT_OFF;
        break;
    case 100:
        options->output_on_error = HVAC_CONTROLLER_OUTPUT_HEATING;
        break;
    default:
        ESP_LOGE(TAG, "ch[%d]: unsupported HVAC output-on-error value: %d",
                 thermostat_channel_id(data), hvac_config->OutputValueOnError);
        return ESP_ERR_INVALID_ARG;
    }

    options->freeze_protection_enabled =
        hvac_config->AntiFreezeAndOverheatProtectionEnabled &&
        (hvac_config->Temperatures.Index & TEMPERATURE_FREEZE_PROTECTION);
    if (options->freeze_protection_enabled)
        options->freeze_protection_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_FREEZE_PROTECTION]);

    options->heat_protection_enabled =
        hvac_config->AntiFreezeAndOverheatProtectionEnabled &&
        (hvac_config->Temperatures.Index & TEMPERATURE_HEAT_PROTECTION);
    if (options->heat_protection_enabled)
        options->heat_protection_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HEAT_PROTECTION]);

    options->eco_setpoint_enabled = hvac_config->Temperatures.Index & TEMPERATURE_ECO;
    if (options->eco_setpoint_enabled)
        options->eco_setpoint_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ECO]);
    options->comfort_setpoint_enabled = hvac_config->Temperatures.Index & TEMPERATURE_COMFORT;
    if (options->comfort_setpoint_enabled)
        options->comfort_setpoint_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_COMFORT]);
    options->boost_setpoint_enabled = hvac_config->Temperatures.Index & TEMPERATURE_BOOST;
    if (options->boost_setpoint_enabled)
        options->boost_setpoint_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_BOOST]);
    options->below_alarm_enabled = hvac_config->Temperatures.Index & TEMPERATURE_BELOW_ALARM;
    if (options->below_alarm_enabled)
        options->below_alarm_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_BELOW_ALARM]);
    options->above_alarm_enabled = hvac_config->Temperatures.Index & TEMPERATURE_ABOVE_ALARM;
    if (options->above_alarm_enabled)
        options->above_alarm_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ABOVE_ALARM]);
    if (hvac_config->Temperatures.Index & TEMPERATURE_HEAT_COOL_OFFSET_MIN)
        options->min_heat_cool_offset_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HEAT_COOL_OFFSET_MIN]);
    if (hvac_config->Temperatures.Index & TEMPERATURE_HEAT_COOL_OFFSET_MAX)
        options->max_heat_cool_offset_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HEAT_COOL_OFFSET_MAX]);

    if (hvac_config->Temperatures.Index & TEMPERATURE_AUX_HISTERESIS)
        options->aux_hysteresis_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_HYSTERESIS]);
    else
        options->aux_hysteresis_c = 0.0f;

    if (hvac_config->Temperatures.Index & TEMPERATURE_AUX_MIN)
        options->aux_min_temperature_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MIN]);
    else
        options->aux_min_temperature_c = HVAC_CONTROLLER_MIN_SETPOINT_C;
    if (hvac_config->Temperatures.Index & TEMPERATURE_AUX_MAX)
        options->aux_max_temperature_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MAX]);
    else
        options->aux_max_temperature_c = HVAC_CONTROLLER_MAX_SETPOINT_C;

    options->aux_min_max_enabled = hvac_config->AuxMinMaxSetpointEnabled != 0;
    if (options->aux_min_max_enabled) {
        if (!(hvac_config->Temperatures.Index & TEMPERATURE_AUX_MIN_SETPOINT) ||
            !(hvac_config->Temperatures.Index & TEMPERATURE_AUX_MAX_SETPOINT))
            return ESP_ERR_INVALID_ARG;
        options->aux_min_setpoint_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MIN_SETPOINT]);
        options->aux_max_setpoint_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MAX_SETPOINT]);
    }

    return ESP_OK;
}

static int thermostat_apply_hvac_config(struct thermostat_channel_data *data,
                                        const TChannelConfig_HVAC      *hvac_config)
{
    struct hvac_controller         updated_controller = data->controller;
    struct hvac_controller_options options = data->controller.options;
    enum hvac_controller_mode      operation_mode;
    int                            rc;

    if (hvac_config->Subfunction == SUPLA_HVAC_SUBFUNCTION_COOL) {
        operation_mode = HVAC_CONTROLLER_MODE_COOL;
    } else if (hvac_config->Subfunction == SUPLA_HVAC_SUBFUNCTION_HEAT) {
        operation_mode = HVAC_CONTROLLER_MODE_HEAT;
    } else if (hvac_config->Subfunction == SUPLA_HVAC_SUBFUNCTION_NOT_SET) {
        operation_mode = data->operation_mode;
    } else {
        return ESP_ERR_NOT_SUPPORTED;
    }

    rc = thermostat_options_from_hvac_config(data, hvac_config, &options);
    if (rc != ESP_OK)
        return rc;
    options.supported_modes = HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL;
    if (operation_mode == HVAC_CONTROLLER_MODE_COOL && options.freeze_protection_enabled) {
        ESP_LOGW(TAG, "ch[%d]: ignoring freeze protection for cooling subfunction",
                 thermostat_channel_id(data));
        options.freeze_protection_enabled = false;
    }
    if ((options.temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ||
         options.aux_min_max_enabled) &&
        !data->aux_thermometer_channel)
        return ESP_ERR_INVALID_STATE;

    rc = hvac_controller_set_mode(&updated_controller, HVAC_CONTROLLER_MODE_OFF);
    if (rc != 0)
        return ESP_ERR_INVALID_STATE;
    if (hvac_config->Temperatures.Index & TEMPERATURE_HISTERESIS) {
        options.hysteresis_c = temperature_from_protocol(
            hvac_config->Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HYSTERESIS]);
        if (!isfinite(options.hysteresis_c) || options.hysteresis_c < THERMOSTAT_MIN_HYSTERESIS_C ||
            options.hysteresis_c > 20.0f)
            return ESP_ERR_INVALID_ARG;
    }

    rc = hvac_controller_set_options(&updated_controller, &options);
    if (rc != 0)
        return ESP_ERR_INVALID_ARG;

    data->controller = updated_controller;
    data->operation_mode = operation_mode;
    return ESP_OK;
}

static int schedule_program_id(const TChannelConfig_WeeklySchedule *schedule, int weekday, int hour,
                               int minute)
{
    unsigned int quarter =
        (unsigned int)weekday * 96 + (unsigned int)hour * 4 + (unsigned int)minute / 15;
    unsigned char value = schedule->Quarters[quarter / 2];

    return quarter % 2 ? (value >> 4) & 0x0f : value & 0x0f;
}

static bool thermostat_setpoint_is_valid(float setpoint_c, float min_setpoint_c,
                                         float max_setpoint_c)
{
    return isfinite(setpoint_c) && setpoint_c >= min_setpoint_c && setpoint_c <= max_setpoint_c;
}

static int validate_schedule(const TChannelConfig_WeeklySchedule *schedule, float min_setpoint_c,
                             float max_setpoint_c, enum hvac_controller_mode operation_mode)
{
    bool          used[SUPLA_WEEKLY_SCHEDULE_PROGRAMS_MAX_SIZE] = {};
    unsigned int  quarter;
    unsigned char mode = operation_mode == HVAC_CONTROLLER_MODE_COOL ? SUPLA_HVAC_MODE_COOL :
                                                                       SUPLA_HVAC_MODE_HEAT;

    for (quarter = 0; quarter < SUPLA_WEEKLY_SCHEDULE_VALUES_SIZE; ++quarter) {
        unsigned char packed = schedule->Quarters[quarter / 2];
        unsigned int  program_id = quarter % 2 ? (packed >> 4) & 0x0f : packed & 0x0f;
        if (program_id > SUPLA_WEEKLY_SCHEDULE_PROGRAMS_MAX_SIZE)
            return ESP_ERR_INVALID_ARG;
        if (program_id)
            used[program_id - 1] = true;
    }

    for (quarter = 0; quarter < SUPLA_WEEKLY_SCHEDULE_PROGRAMS_MAX_SIZE; ++quarter) {
        if (!used[quarter])
            continue;
        const TWeeklyScheduleProgram *program = &schedule->Program[quarter];
        if (program->Mode != SUPLA_HVAC_MODE_OFF && program->Mode != mode)
            return ESP_ERR_INVALID_ARG;
        if (program->Mode == mode) {
            float setpoint = operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                 program->SetpointTemperatureCool / 100.0f :
                                 program->SetpointTemperatureHeat / 100.0f;
            if (!thermostat_setpoint_is_valid(setpoint, min_setpoint_c, max_setpoint_c))
                return ESP_ERR_INVALID_ARG;
        }
    }
    return ESP_OK;
}

static bool get_local_time(struct tm *local_time)
{
    time_t now = time(NULL);
    return now >= (time_t)THERMOSTAT_MIN_VALID_EPOCH && localtime_r(&now, local_time) != NULL;
}

static esp_err_t thermostat_nvs_state_store(supla_channel_t                *channel,
                                            struct thermostat_channel_data *data)
{
    esp_err_t rc =
        supla_esp_nvs_channel_state_store(channel, &data->nvs_state, sizeof(data->nvs_state));
    if (rc != ESP_OK)
        ESP_LOGE(TAG, "ch[%d]: failed to persist thermostat state: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    return rc;
}

static int thermostat_publish_countdown(supla_channel_t                *channel,
                                        struct thermostat_channel_data *data)
{
    TTimerState_ExtendedValue timer_state = {};

    timer_state.RemainingTimeS = data->seconds_left;
    return supla_channel_set_timer_state_extvalue(channel, &timer_state) == SUPLA_RESULT_TRUE ?
               ESP_OK :
               ESP_FAIL;
}

static int thermostat_set_countdown(supla_channel_t *channel, struct thermostat_channel_data *data,
                                    uint32_t duration_seconds)
{
    esp_err_t rc = esp_timer_stop(data->countdown_timer);

    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "ch[%d]: failed to stop thermostat countdown: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }

    data->seconds_left = 0;
    if (duration_seconds > 0) {
        data->seconds_left = duration_seconds;
        rc = esp_timer_start_periodic(data->countdown_timer,
                                      THERMOSTAT_COUNTDOWN_INTERVAL_MS * 1000);
        if (rc != ESP_OK) {
            data->seconds_left = 0;
            ESP_LOGE(TAG, "ch[%d]: failed to start thermostat countdown: %s",
                     supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
            thermostat_publish_countdown(channel, data);
            return rc;
        }
        ESP_LOGI(TAG, "Starting thermostat countdown for %u seconds", duration_seconds);
    }

    return thermostat_publish_countdown(channel, data);
}

static bool thermostat_nvs_state_is_valid(const struct thermostat_nvs_state *state,
                                          float min_setpoint_c, float max_setpoint_c)
{
    float hysteresis_c;

    if (!thermostat_setpoint_is_valid(state->manual_setpoint_c, min_setpoint_c, max_setpoint_c))
        return false;

    if (state->schedule_valid &&
        validate_schedule(&state->schedule, min_setpoint_c, max_setpoint_c,
                          state->hvac_config.Subfunction == SUPLA_HVAC_SUBFUNCTION_COOL ?
                              HVAC_CONTROLLER_MODE_COOL :
                              HVAC_CONTROLLER_MODE_HEAT) != ESP_OK)
        return false;

    if (state->hvac_config_valid &&
        (state->hvac_config.Temperatures.Index & TEMPERATURE_HISTERESIS)) {
        hysteresis_c =
            state->hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HYSTERESIS] / 100.0f;
        if (!isfinite(hysteresis_c) || hysteresis_c < THERMOSTAT_MIN_HYSTERESIS_C ||
            hysteresis_c > 20.0f)
            return false;
    }

    return true;
}

static int thermostat_read_temperature(struct thermostat_channel_data *data, float *temperature_c,
                                       int *primary_error)
{
    int rc;

    if (primary_error)
        *primary_error = 0;
    rc = supla_thermometer_channel_get_local(data->thermometer_channel, temperature_c, NULL);
    if (rc != ESP_OK && primary_error)
        *primary_error = rc;
    if (rc == ESP_OK || !data->fallback_thermometer)
        return rc;

    return thermometer_read(data->fallback_thermometer, temperature_c);
}

static int thermostat_read_temperature_c(void *context, float *temperature_c)
{
    return thermostat_read_temperature(context, temperature_c, NULL);
}

static int thermostat_read_aux_temperature_c(void *context, float *temperature_c)
{
    struct thermostat_channel_data *data = context;
    if (!data->aux_thermometer_channel)
        return ESP_ERR_NOT_SUPPORTED;
    return supla_thermometer_channel_get_local(data->aux_thermometer_channel, temperature_c, NULL);
}

static int thermostat_set_output(void *context, enum hvac_controller_output output)
{
    struct thermostat_channel_data *data = context;
    int                             rc;

    switch (output) {
    case HVAC_CONTROLLER_OUTPUT_OFF:
        rc = relay_off(data->relay);
        break;
    case HVAC_CONTROLLER_OUTPUT_HEATING:
    case HVAC_CONTROLLER_OUTPUT_COOLING:
        rc = relay_on(data->relay);
        break;
    default:
        return ESP_ERR_INVALID_ARG;
    }

    if (rc == ESP_OK) {
        int channel_id = supla_channel_get_assigned_number(data->supla_channel);
        switch (output) {
        case HVAC_CONTROLLER_OUTPUT_OFF:
            ESP_LOGI(TAG, "ch[%d]: output disabled", channel_id);
            break;
        case HVAC_CONTROLLER_OUTPUT_HEATING:
            ESP_LOGI(TAG, "ch[%d]: heating enabled, setpoint %.2f C", channel_id,
                     (double)data->controller.heating_setpoint_c);
            break;
        case HVAC_CONTROLLER_OUTPUT_COOLING:
            ESP_LOGI(TAG, "ch[%d]: cooling enabled, setpoint %.2f C", channel_id,
                     (double)data->controller.cooling_setpoint_c);
            break;
        default:
            break;
        }
    }

    return rc;
}

static int update_channel_value(supla_channel_t *channel, struct thermostat_channel_data *data)
{
    struct tm     local_time;
    THVACValue    value = {};
    float         measured_temperature_c = NAN;
    float         measured_aux_temperature_c = NAN;
    float         target_setpoint = data->nvs_state.manual_setpoint_c;
    unsigned char target_supla_mode = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                          SUPLA_HVAC_MODE_COOL :
                                          SUPLA_HVAC_MODE_HEAT;
    bool target_enabled = data->nvs_state.manual_enabled && !data->nvs_state.weekly_schedule;
    bool previous_main_sensor_error = data->main_sensor_error;
    bool main_sensor_error;
    int  primary_sensor_rc;
    int  sensor_rc;
    int  aux_sensor_rc = 0;
    bool aux_sensor_required;
    int  rc;

    sensor_rc = thermostat_read_temperature(data, &measured_temperature_c, &primary_sensor_rc);
    main_sensor_error = primary_sensor_rc != 0 || sensor_rc != 0 ||
                        !isfinite(measured_temperature_c);
    data->main_sensor_error = main_sensor_error;
    data->sensor_error = main_sensor_error;
    aux_sensor_required = data->controller.options.temperature_source ==
                              HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ||
                          data->controller.options.aux_min_max_enabled;
    if (aux_sensor_required) {
        aux_sensor_rc = data->aux_thermometer_channel ?
                            supla_thermometer_channel_get_local(data->aux_thermometer_channel,
                                                                &measured_aux_temperature_c, NULL) :
                            ESP_ERR_NOT_SUPPORTED;
        if (aux_sensor_rc != 0 || !isfinite(measured_aux_temperature_c))
            data->sensor_error = true;
    }
    if (main_sensor_error && !previous_main_sensor_error) {
        int channel_id = supla_channel_get_assigned_number(channel);
        if (primary_sensor_rc != 0 && sensor_rc == ESP_OK &&
            isfinite(measured_temperature_c)) {
            ESP_LOGW(TAG, "ch[%d]: main thermometer unavailable (%s); using fallback (%.2f C)",
                     channel_id, esp_err_to_name(primary_sensor_rc),
                     (double)measured_temperature_c);
        } else if (primary_sensor_rc != 0 && sensor_rc != ESP_OK) {
            if (data->fallback_thermometer)
                ESP_LOGE(TAG, "ch[%d]: main thermometer failed (%s); fallback failed (%s)",
                         channel_id, esp_err_to_name(primary_sensor_rc),
                         esp_err_to_name(sensor_rc));
            else
                ESP_LOGE(TAG, "ch[%d]: main thermometer failed (%s); no fallback configured",
                         channel_id, esp_err_to_name(primary_sensor_rc));
        } else if (sensor_rc != ESP_OK) {
            ESP_LOGE(TAG, "ch[%d]: thermometer read failed: %s", channel_id,
                     esp_err_to_name(sensor_rc));
        } else {
            ESP_LOGE(TAG, "ch[%d]: thermometer returned an invalid temperature", channel_id);
        }
    } else if (!main_sensor_error && previous_main_sensor_error) {
        ESP_LOGI(TAG, "ch[%d]: main thermometer read recovered",
                 supla_channel_get_assigned_number(channel));
    }
    data->clock_error = false;
    if (data->nvs_state.weekly_schedule) {
        if (!data->nvs_state.schedule_valid || !get_local_time(&local_time)) {
            data->clock_error = true;
            target_enabled = false;
        } else {
            int program_id = schedule_program_id(&data->nvs_state.schedule, local_time.tm_wday,
                                                 local_time.tm_hour, local_time.tm_min);
            if (program_id > 0) {
                const TWeeklyScheduleProgram *program =
                    &data->nvs_state.schedule.Program[program_id - 1];
                target_enabled = program->Mode == target_supla_mode;
                if (target_enabled) {
                    target_setpoint = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                          program->SetpointTemperatureCool / 100.0f :
                                          program->SetpointTemperatureHeat / 100.0f;
                }
            } else {
                target_enabled = false;
            }
        }
    }

    rc = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
             hvac_controller_set_cooling_setpoint(&data->controller, target_setpoint) :
             hvac_controller_set_heating_setpoint(&data->controller, target_setpoint);
    if (rc != 0)
        return ESP_ERR_INVALID_ARG;

    rc = hvac_controller_set_mode(&data->controller,
                                  target_enabled ? data->operation_mode : HVAC_CONTROLLER_MODE_OFF);
    if (rc != 0)
        return ESP_ERR_INVALID_ARG;
    if (aux_sensor_required && (aux_sensor_rc != 0 || !isfinite(measured_aux_temperature_c)))
        ESP_LOGE(TAG, "ch[%d]: aux thermometer read failed or returned an invalid temperature: %d",
                 supla_channel_get_assigned_number(channel), aux_sensor_rc);

    rc = hvac_controller_update_with_temperatures(&data->controller, measured_temperature_c,
                                                  measured_aux_temperature_c);
    if (rc != 0)
        ESP_LOGE(TAG, "ch[%d]: HVAC controller update failed: %d",
                 supla_channel_get_assigned_number(channel), rc);

    value.IsOn = target_enabled ? 1 : 0;
    value.Mode = target_enabled ? target_supla_mode : SUPLA_HVAC_MODE_OFF;
    value.Flags = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                      SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_COOL_SET :
                      SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_HEAT_SET;
    if (data->operation_mode == HVAC_CONTROLLER_MODE_COOL) {
        value.SetpointTemperatureCool = temperature_to_protocol(target_setpoint);
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_COOL;
    } else {
        value.SetpointTemperatureHeat = temperature_to_protocol(target_setpoint);
    }
    if (data->nvs_state.weekly_schedule)
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_WEEKLY_SCHEDULE;
    if (hvac_controller_is_heating(&data->controller))
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_HEATING;
    if (hvac_controller_is_cooling(&data->controller))
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_COOLING;
    if (data->controller.protection_active)
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_ANTIFREEZE_OVERHEAT_ACTIVE;
    if (data->controller.forced_off_by_sensor)
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_FORCED_OFF_BY_SENSOR;
    if (data->sensor_error)
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_THERMOMETER_ERROR;
    if (data->clock_error)
        value.Flags |= SUPLA_HVAC_VALUE_FLAG_CLOCK_ERROR;

    if (supla_channel_set_value(channel, &value, sizeof(value)) != SUPLA_RESULT_TRUE)
        return ESP_FAIL;
    if (data->sensor_error) {
        if (sensor_rc != 0)
            return sensor_rc;
        if (aux_sensor_rc != 0)
            return aux_sensor_rc;
        if (!isfinite(measured_temperature_c) ||
            (aux_sensor_required && !isfinite(measured_aux_temperature_c)))
            return ESP_ERR_INVALID_RESPONSE;
    }
    return rc == 0 ? ESP_OK : rc;
}

static void thermostat_timer(void *arg)
{
    supla_channel_t                *channel = arg;
    struct thermostat_channel_data *data = supla_channel_get_data(channel);

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) == pdTRUE) {
        update_channel_value(channel, data);
        xSemaphoreGive(data->mutex);
    }
}

static void thermostat_countdown_timer_event(void *arg)
{
    supla_channel_t                *channel = arg;
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    int                             rc;

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return;

    if (data->seconds_left > 1) {
        data->seconds_left--;
        rc = thermostat_publish_countdown(channel, data);
    } else {
        rc = thermostat_set_countdown(channel, data, 0);
        data->nvs_state.manual_enabled = false;
        data->nvs_state.weekly_schedule = false;
        rc = update_channel_value(channel, data) == ESP_OK ? rc : ESP_FAIL;
        if (thermostat_nvs_state_store(channel, data) != ESP_OK)
            rc = ESP_FAIL;
        ESP_LOGI(TAG, "Thermostat countdown expired; disabling operation");
    }

    if (rc != ESP_OK)
        ESP_LOGE(TAG, "ch[%d]: thermostat countdown update failed: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    xSemaphoreGive(data->mutex);
}

static int thermostat_channel_init(supla_channel_t *channel)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    struct thermostat_nvs_state     saved_state = { 0 };
    struct thermostat_nvs_state     default_state = data->nvs_state;
    esp_err_t rc = supla_esp_nvs_channel_state_restore(channel, &saved_state, sizeof(saved_state));

    if (rc == ESP_OK &&
        thermostat_nvs_state_is_valid(&saved_state, data->controller.options.min_setpoint_c,
                                      data->controller.options.max_setpoint_c)) {
        bool             restore_compatible = true;
        supla_channel_t *saved_main_thermometer = NULL;
        data->nvs_state = saved_state;
        if (saved_state.hvac_config_valid) {
            saved_main_thermometer =
                find_thermometer_channel(channel, saved_state.hvac_config.MainThermometerChannelNo);
            if (!saved_main_thermometer ||
                thermostat_apply_hvac_config(data, &saved_state.hvac_config) != ESP_OK) {
                ESP_LOGW(TAG, "ch[%d]: ignoring saved HVAC settings unsupported by this controller",
                         supla_channel_get_assigned_number(channel));
                restore_compatible = false;
            }
        }
        if (restore_compatible) {
            rc = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                     hvac_controller_set_cooling_setpoint(&data->controller,
                                                          saved_state.manual_setpoint_c) :
                     hvac_controller_set_heating_setpoint(&data->controller,
                                                          saved_state.manual_setpoint_c);
            if (rc != 0) {
                ESP_LOGE(TAG, "ch[%d]: failed to restore thermostat setpoint",
                         supla_channel_get_assigned_number(channel));
                return ESP_ERR_INVALID_STATE;
            }
            if (saved_main_thermometer)
                data->thermometer_channel = saved_main_thermometer;
            ESP_LOGI(TAG, "Restored thermostat configuration and schedule from NVS");
        } else {
            data->nvs_state = default_state;
            data->operation_mode = HVAC_CONTROLLER_MODE_HEAT;
        }
    } else if (rc == ESP_ERR_NVS_NOT_FOUND) {
        ESP_LOGI(TAG, "No saved thermostat state; using defaults");
    } else if (rc != ESP_OK) {
        ESP_LOGW(TAG, "ch[%d]: unable to restore thermostat state: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    } else {
        ESP_LOGW(TAG, "ch[%d]: ignoring invalid or incompatible thermostat state in NVS",
                 supla_channel_get_assigned_number(channel));
    }

    supla_channel_t *heat_or_cold_source_channel = data->heat_or_cold_source_channel;
    if (data->nvs_state.hvac_config_valid) {
        unsigned char source_is_set =
            data->nvs_state.hvac_config.HeatOrColdSourceSwitchIsSet;
        if (source_is_set == 1) {
            supla_channel_t *saved_source_channel = find_heat_or_cold_source_channel(
                channel, data->nvs_state.hvac_config.HeatOrColdSourceSwitchChannelNo);
            if (saved_source_channel)
                heat_or_cold_source_channel = saved_source_channel;
            else
                ESP_LOGW(TAG, "ch[%d]: saved HVAC source channel is unavailable; using default",
                         supla_channel_get_assigned_number(channel));
        } else if (source_is_set == 0) {
            heat_or_cold_source_channel = NULL;
        } else {
            ESP_LOGW(TAG, "ch[%d]: saved HVAC source assignment is invalid; using default",
                     supla_channel_get_assigned_number(channel));
        }
    }

    rc = hvac_source_channel_move_thermostat(NULL, heat_or_cold_source_channel, channel);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "ch[%d]: failed to attach thermostat to HVAC source: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }
    data->heat_or_cold_source_channel = heat_or_cold_source_channel;

    ESP_LOGI(TAG, "ch[%d]: main thermometer ch[%d], local fallback %s",
             supla_channel_get_assigned_number(channel),
             supla_channel_get_assigned_number(data->thermometer_channel),
             data->fallback_thermometer ? "configured" : "not configured");

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;
    rc = update_channel_value(channel, data);
    xSemaphoreGive(data->mutex);
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_ARG)
        ESP_LOGW(TAG, "ch[%d]: initial thermostat update failed: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));

    rc = esp_timer_start_periodic(data->timer, (uint64_t)data->poll_interval_ms * 1000);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "ch[%d]: failed to start thermostat timer: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }
    return SUPLA_RESULTCODE_TRUE;
}

static int thermostat_set_value(supla_channel_t *channel, TSD_SuplaChannelNewValue *new_value)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    const THVACValue               *value = (const THVACValue *)new_value->value;
    float                           setpoint;
    bool                            cool_mode = data->operation_mode == HVAC_CONTROLLER_MODE_COOL;
    uint64_t selected_setpoint_flag = cool_mode ? SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_COOL_SET :
                                                  SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_HEAT_SET;
    uint64_t other_setpoint_flag = cool_mode ? SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_HEAT_SET :
                                               SUPLA_HVAC_VALUE_FLAG_SETPOINT_TEMP_COOL_SET;
    unsigned char selected_mode = cool_mode ? SUPLA_HVAC_MODE_COOL : SUPLA_HVAC_MODE_HEAT;
    bool          setpoint_switches_to_manual;
    int           rc = SUPLA_RESULTCODE_TRUE;

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    setpoint_switches_to_manual =
        !data->nvs_state.hvac_config_valid ||
        data->nvs_state.hvac_config.TemperatureSetpointChangeSwitchesToManualMode != 0;

    switch (value->Mode) {
    case SUPLA_HVAC_MODE_NOT_SET:
    case SUPLA_HVAC_MODE_OFF:
    case SUPLA_HVAC_MODE_CMD_TURN_ON:
    case SUPLA_HVAC_MODE_CMD_WEEKLY_SCHEDULE:
    case SUPLA_HVAC_MODE_CMD_SWITCH_TO_MANUAL:
        break;
    case SUPLA_HVAC_MODE_HEAT:
    case SUPLA_HVAC_MODE_COOL:
        if (value->Mode != selected_mode) {
            xSemaphoreGive(data->mutex);
            ESP_LOGE(TAG, "ch[%d]: requested mode %u conflicts with configured subfunction %u",
                     supla_channel_get_assigned_number(channel), value->Mode, selected_mode);
            return ESP_ERR_INVALID_ARG;
        }
        break;
    default:
        xSemaphoreGive(data->mutex);
        ESP_LOGE(TAG, "ch[%d]: unsupported HVAC mode: %u",
                 supla_channel_get_assigned_number(channel), value->Mode);
        return ESP_ERR_INVALID_ARG;
    }

    if (value->Flags & other_setpoint_flag) {
        xSemaphoreGive(data->mutex);
        ESP_LOGE(TAG, "ch[%d]: received setpoint for the unconfigured thermostat subfunction",
                 supla_channel_get_assigned_number(channel));
        return ESP_ERR_INVALID_ARG;
    }

    if (value->Flags & selected_setpoint_flag) {
        setpoint = cool_mode ? value->SetpointTemperatureCool / 100.0f :
                               value->SetpointTemperatureHeat / 100.0f;
        if (!thermostat_setpoint_is_valid(setpoint, data->controller.options.min_setpoint_c,
                                          data->controller.options.max_setpoint_c) ||
            (cool_mode ? hvac_controller_set_cooling_setpoint(&data->controller, setpoint) :
                         hvac_controller_set_heating_setpoint(&data->controller, setpoint)) != 0) {
            xSemaphoreGive(data->mutex);
            ESP_LOGE(TAG, "ch[%d]: rejected invalid setpoint: %.2f C",
                     supla_channel_get_assigned_number(channel), (double)setpoint);
            return ESP_ERR_INVALID_ARG;
        }
        data->nvs_state.manual_setpoint_c = setpoint;
    }

    switch (value->Mode) {
    case SUPLA_HVAC_MODE_NOT_SET:
        if ((value->Flags & selected_setpoint_flag) && setpoint_switches_to_manual) {
            data->nvs_state.weekly_schedule = false;
            data->nvs_state.manual_enabled = true;
        }
        break;
    case SUPLA_HVAC_MODE_OFF:
        data->nvs_state.weekly_schedule = false;
        data->nvs_state.manual_enabled = false;
        break;
    case SUPLA_HVAC_MODE_HEAT:
    case SUPLA_HVAC_MODE_COOL:
        data->nvs_state.weekly_schedule = false;
        data->nvs_state.manual_enabled = true;
        break;
    case SUPLA_HVAC_MODE_CMD_TURN_ON:
        data->nvs_state.weekly_schedule = false;
        data->nvs_state.manual_enabled = true;
        break;
    case SUPLA_HVAC_MODE_CMD_WEEKLY_SCHEDULE:
        data->nvs_state.weekly_schedule = true;
        break;
    case SUPLA_HVAC_MODE_CMD_SWITCH_TO_MANUAL:
        data->nvs_state.weekly_schedule = false;
        data->nvs_state.manual_enabled = true;
        break;
    default:
        break;
    }

    rc = update_channel_value(channel, data);
    if (thermostat_nvs_state_store(channel, data) != ESP_OK && rc == ESP_OK)
        rc = ESP_FAIL;
    if (thermostat_set_countdown(channel, data, new_value->DurationSec) != ESP_OK && rc == ESP_OK)
        rc = ESP_FAIL;
    xSemaphoreGive(data->mutex);
    return rc == ESP_OK ? SUPLA_RESULTCODE_TRUE : rc;
}

static int thermostat_config_set(supla_channel_t *channel, TSDS_SetChannelConfig *config)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    supla_channel_config_t          thermometer_config;
    int thermometer_number = supla_channel_get_assigned_number(data->thermometer_channel);
    int aux_thermometer_number = 0;
    TChannelConfig_HVAC hvac_config = {};
    esp_err_t           store_rc;

    if (thermometer_number < 0 ||
        supla_channel_get_config(data->thermometer_channel, &thermometer_config) !=
            SUPLA_RESULT_TRUE ||
        !is_thermometer_channel(data->thermometer_channel)) {
        ESP_LOGE(TAG, "ch[%d]: thermometer channel must be added before the thermostat",
                 supla_channel_get_assigned_number(channel));
        return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
    }
    if (data->aux_thermometer_channel) {
        aux_thermometer_number = supla_channel_get_assigned_number(data->aux_thermometer_channel);
        if (aux_thermometer_number < 0 || aux_thermometer_number == thermometer_number ||
            !is_thermometer_channel(data->aux_thermometer_channel)) {
            ESP_LOGE(TAG, "ch[%d]: aux thermometer must be added before the thermostat",
                     supla_channel_get_assigned_number(channel));
            return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
        }
    }

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;
    if (data->nvs_state.hvac_config_valid)
        hvac_config = data->nvs_state.hvac_config;
    hvac_config.MainThermometerChannelNo = thermometer_number;
    hvac_config.AuxThermometerChannelNo = aux_thermometer_number;
    hvac_config.AuxThermometerType = data->aux_thermometer_type;
    hvac_config.HeatOrColdSourceSwitchChannelId = 0;
    hvac_config.ParameterFlags.HeatOrColdSourceSwitchReadonly = 0;
    hvac_config.ParameterFlags.HeatOrColdSourceSwitchHidden = 0;
    if (data->heat_or_cold_source_channel) {
        int source_number =
            supla_channel_get_assigned_number(data->heat_or_cold_source_channel);
        if (!hvac_source_channel_is_valid(data->heat_or_cold_source_channel) ||
            source_number < 0 || source_number > UINT8_MAX ||
            supla_channel_get_assigned_device(data->heat_or_cold_source_channel) !=
                supla_channel_get_assigned_device(channel)) {
            xSemaphoreGive(data->mutex);
            ESP_LOGE(TAG, "ch[%d]: invalid HVAC source channel assignment",
                     supla_channel_get_assigned_number(channel));
            return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
        }
        hvac_config.HeatOrColdSourceSwitchIsSet = 1;
        hvac_config.HeatOrColdSourceSwitchChannelNo = source_number;
    }
    hvac_config.AvailableAlgorithms = SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_MIDDLE |
                                      SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_AT_MOST;
    hvac_config.UsedAlgorithm = data->controller.options.algorithm ==
                                        HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST ?
                                    SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_AT_MOST :
                                    SUPLA_HVAC_ALGORITHM_ON_OFF_SETPOINT_MIDDLE;
    hvac_config.Subfunction = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                  SUPLA_HVAC_SUBFUNCTION_COOL :
                                  SUPLA_HVAC_SUBFUNCTION_HEAT;
    if (!data->nvs_state.hvac_config_valid)
        hvac_config.TemperatureSetpointChangeSwitchesToManualMode = 1;
    hvac_config.TemperatureControlType =
        data->controller.options.temperature_source ==
                HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ?
            SUPLA_HVAC_TEMPERATURE_CONTROL_TYPE_AUX_HEATER_COOLER_TEMPERATURE :
            SUPLA_HVAC_TEMPERATURE_CONTROL_TYPE_ROOM_TEMPERATURE;
    hvac_config.MinOnTimeS = (data->controller.options.min_on_time_ms + 999) / 1000;
    hvac_config.MinOffTimeS = (data->controller.options.min_off_time_ms + 999) / 1000;
    hvac_config.OutputValueOnError =
        data->controller.options.output_on_error == HVAC_CONTROLLER_OUTPUT_HEATING ?
            100 :
            (data->controller.options.output_on_error == HVAC_CONTROLLER_OUTPUT_COOLING ? -100 : 0);
    hvac_config.AntiFreezeAndOverheatProtectionEnabled =
        data->controller.options.freeze_protection_enabled ||
        data->controller.options.heat_protection_enabled;
    hvac_config.AuxMinMaxSetpointEnabled = data->controller.options.aux_min_max_enabled;
    hvac_config.UseSeparateHeatCoolOutputs = 0;
    // hvac_config.ParameterFlags.MainThermometerChannelNoReadonly = 1;
    hvac_config.Temperatures.Index |= TEMPERATURE_HISTERESIS | TEMPERATURE_ROOM_MIN |
                                      TEMPERATURE_ROOM_MAX | TEMPERATURE_HISTERESIS_MIN |
                                      TEMPERATURE_HISTERESIS_MAX;
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HYSTERESIS] =
        temperature_to_protocol(data->controller.options.hysteresis_c);
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ROOM_MIN] =
        temperature_to_protocol(data->controller.options.min_setpoint_c);
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ROOM_MAX] =
        temperature_to_protocol(data->controller.options.max_setpoint_c);
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HYSTERESIS_MIN] =
        temperature_to_protocol(THERMOSTAT_MIN_HYSTERESIS_C);
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HYSTERESIS_MAX] =
        temperature_to_protocol(20.0f);
    if (data->controller.options.freeze_protection_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_FREEZE_PROTECTION;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_FREEZE_PROTECTION] =
            temperature_to_protocol(data->controller.options.freeze_protection_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_FREEZE_PROTECTION;
    }
    if (data->controller.options.heat_protection_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_HEAT_PROTECTION;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_HEAT_PROTECTION] =
            temperature_to_protocol(data->controller.options.heat_protection_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_HEAT_PROTECTION;
    }
    if (data->controller.options.eco_setpoint_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_ECO;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ECO] =
            temperature_to_protocol(data->controller.options.eco_setpoint_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_ECO;
    }
    if (data->controller.options.comfort_setpoint_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_COMFORT;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_COMFORT] =
            temperature_to_protocol(data->controller.options.comfort_setpoint_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_COMFORT;
    }
    if (data->controller.options.boost_setpoint_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_BOOST;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_BOOST] =
            temperature_to_protocol(data->controller.options.boost_setpoint_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_BOOST;
    }
    if (data->controller.options.below_alarm_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_BELOW_ALARM;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_BELOW_ALARM] =
            temperature_to_protocol(data->controller.options.below_alarm_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_BELOW_ALARM;
    }
    if (data->controller.options.above_alarm_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_ABOVE_ALARM;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ABOVE_ALARM] =
            temperature_to_protocol(data->controller.options.above_alarm_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_ABOVE_ALARM;
    }
    if (data->controller.options.aux_hysteresis_c > 0.0f) {
        hvac_config.Temperatures.Index |= TEMPERATURE_AUX_HISTERESIS;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_HYSTERESIS] =
            temperature_to_protocol(data->controller.options.aux_hysteresis_c);
    } else {
        hvac_config.Temperatures.Index &= ~TEMPERATURE_AUX_HISTERESIS;
    }
    if (data->aux_thermometer_channel) {
        hvac_config.Temperatures.Index |= TEMPERATURE_AUX_MIN | TEMPERATURE_AUX_MAX;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MIN] =
            temperature_to_protocol(data->controller.options.aux_min_temperature_c);
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MAX] =
            temperature_to_protocol(data->controller.options.aux_max_temperature_c);
    } else {
        hvac_config.Temperatures.Index &= ~(TEMPERATURE_AUX_MIN | TEMPERATURE_AUX_MAX);
    }
    if (data->controller.options.aux_min_max_enabled) {
        hvac_config.Temperatures.Index |= TEMPERATURE_AUX_MIN_SETPOINT |
                                          TEMPERATURE_AUX_MAX_SETPOINT;
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MIN_SETPOINT] =
            temperature_to_protocol(data->controller.options.aux_min_setpoint_c);
        hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_AUX_MAX_SETPOINT] =
            temperature_to_protocol(data->controller.options.aux_max_setpoint_c);
    } else {
        hvac_config.Temperatures.Index &=
            ~(TEMPERATURE_AUX_MIN_SETPOINT | TEMPERATURE_AUX_MAX_SETPOINT);
    }
    data->nvs_state.hvac_config = hvac_config;
    data->nvs_state.hvac_config_valid = true;
    store_rc = thermostat_nvs_state_store(channel, data);
    xSemaphoreGive(data->mutex);

    config->ConfigType = SUPLA_CONFIG_TYPE_DEFAULT;
    config->ConfigSize = sizeof(hvac_config);
    memcpy(config->Config, &hvac_config, sizeof(hvac_config));
    if (store_rc != ESP_OK)
        ESP_LOGE(
            TAG,
            "ch[%d]: HVAC configuration was not persisted; defaults will be used after restart",
            supla_channel_get_assigned_number(channel));
    return SUPLA_RESULTCODE_TRUE;
}

static int thermostat_config_recv(supla_channel_t *channel, TSD_ChannelConfig *config)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    TChannelConfig_HVAC             hvac_config;
    supla_channel_t                *main_thermometer;
    enum hvac_controller_mode       previous_operation_mode;
    int                             rc = ESP_OK;
    esp_err_t                       persist_rc;

    if (config->ConfigType != SUPLA_CONFIG_TYPE_DEFAULT)
        return SUPLA_RESULTCODE_TRUE;
    if (config->ConfigSize == 0) {
        ESP_LOGD(TAG, "ch[%d]: no HVAC configuration received; keeping thermostat defaults",
                 supla_channel_get_assigned_number(channel));
        return SUPLA_RESULTCODE_TRUE;
    }
    if (config->ConfigSize < sizeof(hvac_config)) {
        ESP_LOGE(TAG, "ch[%d]: received incomplete HVAC configuration",
                 supla_channel_get_assigned_number(channel));
        return ESP_ERR_INVALID_SIZE;
    }

    memcpy(&hvac_config, config->Config, sizeof(hvac_config));
    main_thermometer = find_thermometer_channel(channel, hvac_config.MainThermometerChannelNo);
    if (!main_thermometer) {
        ESP_LOGE(TAG, "ch[%d]: invalid main thermometer channel %u",
                 supla_channel_get_assigned_number(channel), hvac_config.MainThermometerChannelNo);
        return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
    }

    if (hvac_config.HeatOrColdSourceSwitchIsSet > 1) {
        ESP_LOGE(TAG, "ch[%d]: invalid HVAC source assignment flag",
                 supla_channel_get_assigned_number(channel));
        return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
    }
    supla_channel_t *heat_or_cold_source_channel = NULL;
    if (hvac_config.HeatOrColdSourceSwitchIsSet) {
        heat_or_cold_source_channel = find_heat_or_cold_source_channel(
            channel, hvac_config.HeatOrColdSourceSwitchChannelNo);
        if (!heat_or_cold_source_channel) {
            ESP_LOGE(TAG, "ch[%d]: invalid HVAC source channel %u",
                     supla_channel_get_assigned_number(channel),
                     hvac_config.HeatOrColdSourceSwitchChannelNo);
            return SUPLA_RESULTCODE_CHANNEL_CONFLICT;
        }
    }

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;
    previous_operation_mode = data->operation_mode;
    hvac_config.Temperatures.Index |= TEMPERATURE_ROOM_MIN | TEMPERATURE_ROOM_MAX;
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ROOM_MIN] =
        temperature_to_protocol(data->controller.options.min_setpoint_c);
    hvac_config.Temperatures.Temperature[HVAC_TEMPERATURE_INDEX_ROOM_MAX] =
        temperature_to_protocol(data->controller.options.max_setpoint_c);
    if (hvac_config.Subfunction == SUPLA_HVAC_SUBFUNCTION_NOT_SET)
        hvac_config.Subfunction = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                      SUPLA_HVAC_SUBFUNCTION_COOL :
                                      SUPLA_HVAC_SUBFUNCTION_HEAT;
    supla_channel_t *previous_source_channel = data->heat_or_cold_source_channel;
    rc = hvac_source_channel_move_thermostat(previous_source_channel,
                                             heat_or_cold_source_channel, channel);
    if (rc != ESP_OK) {
        xSemaphoreGive(data->mutex);
        ESP_LOGE(TAG, "ch[%d]: failed to update HVAC source assignment: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }
    rc = thermostat_apply_hvac_config(data, &hvac_config);
    if (rc != ESP_OK) {
        esp_err_t rollback_rc = hvac_source_channel_move_thermostat(
            heat_or_cold_source_channel, previous_source_channel, channel);
        xSemaphoreGive(data->mutex);
        if (rollback_rc != ESP_OK)
            ESP_LOGE(TAG, "ch[%d]: failed to restore HVAC source assignment: %s",
                     supla_channel_get_assigned_number(channel), esp_err_to_name(rollback_rc));
        ESP_LOGE(TAG, "ch[%d]: rejected unsupported or invalid HVAC controller configuration: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }
    data->thermometer_channel = main_thermometer;
    data->heat_or_cold_source_channel = heat_or_cold_source_channel;
    ESP_LOGI(TAG, "ch[%d]: selected main thermometer ch[%d]",
             supla_channel_get_assigned_number(channel),
             supla_channel_get_assigned_number(main_thermometer));

    if (previous_operation_mode != data->operation_mode)
        data->nvs_state.schedule_valid = false;
    data->nvs_state.hvac_config = hvac_config;
    data->nvs_state.hvac_config_valid = true;
    persist_rc = thermostat_nvs_state_store(channel, data);
    rc = persist_rc == ESP_OK ? update_channel_value(channel, data) : persist_rc;
    xSemaphoreGive(data->mutex);

    if (rc != 0) {
        ESP_LOGE(TAG, "ch[%d]: failed to apply received HVAC configuration: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
        return rc;
    }
    return SUPLA_RESULTCODE_TRUE;
}

static int thermostat_schedule_recv(supla_channel_t *channel, TSD_ChannelConfig *config)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    int                             channel_id = supla_channel_get_assigned_number(channel);
    int                             rc;

    TChannelConfig_WeeklySchedule *schedule;
    unsigned char expected_config_type = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                             SUPLA_CONFIG_TYPE_ALT_WEEKLY_SCHEDULE :
                                             SUPLA_CONFIG_TYPE_WEEKLY_SCHEDULE;

    ESP_LOGI(TAG, "ch[%d]: received schedule config: type=%d size=%d", channel_id,
             config->ConfigType, config->ConfigSize);
    if (config->ConfigType != expected_config_type)
        return SUPLA_RESULTCODE_TRUE;
    if (config->ConfigSize == 0) {
        ESP_LOGI(TAG, "ch[%d]: no weekly schedule configured", channel_id);
        if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
            return ESP_FAIL;
        data->nvs_state.schedule_valid = false;
        data->nvs_state.weekly_schedule = false;
        rc = thermostat_nvs_state_store(channel, data);
        if (rc == ESP_OK)
            rc = update_channel_value(channel, data);
        xSemaphoreGive(data->mutex);
        return rc == ESP_OK ? SUPLA_RESULTCODE_TRUE : rc;
    }
    if (config->ConfigSize < sizeof(*schedule)) {
        ESP_LOGE(TAG, "ch[%d]: received incomplete thermostat schedule", channel_id);
        return ESP_ERR_INVALID_SIZE;
    }

    schedule = malloc(sizeof(*schedule));
    if (!schedule)
        return ESP_ERR_NO_MEM;

    memcpy(schedule, config->Config, sizeof(*schedule));
    rc = validate_schedule(schedule, data->controller.options.min_setpoint_c,
                           data->controller.options.max_setpoint_c, data->operation_mode);
    if (rc != ESP_OK) {
        ESP_LOGE(TAG, "ch[%d]: received invalid thermostat schedule", channel_id);
        free(schedule);
        return rc;
    }

    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE) {
        free(schedule);
        return ESP_FAIL;
    }
    data->nvs_state.schedule = *schedule;
    data->nvs_state.schedule_valid = true;
    ESP_LOGI(TAG, "ch[%d]: thermostat weekly schedule accepted", channel_id);
    free(schedule);
    rc = thermostat_nvs_state_store(channel, data);
    if (rc == ESP_OK)
        rc = update_channel_value(channel, data);
    xSemaphoreGive(data->mutex);
    return rc == ESP_OK ? SUPLA_RESULTCODE_TRUE : rc;
}

static int thermostat_schedule_set(supla_channel_t *channel, TSDS_SetChannelConfig *config)
{
    struct thermostat_channel_data *data = supla_channel_get_data(channel);
    esp_err_t                       rc = ESP_OK;
    unsigned char expected_config_type = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
                                             SUPLA_CONFIG_TYPE_ALT_WEEKLY_SCHEDULE :
                                             SUPLA_CONFIG_TYPE_WEEKLY_SCHEDULE;

    if (config->ConfigType != expected_config_type)
        return SUPLA_RESULT_FALSE;
    if (xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    if (!data->nvs_state.schedule_valid) {
        memset(&data->nvs_state.schedule, 0, sizeof(data->nvs_state.schedule));
        for (unsigned int program = 0; program < SUPLA_WEEKLY_SCHEDULE_PROGRAMS_MAX_SIZE;
             ++program) {
            data->nvs_state.schedule.Program[program].Mode =
                data->operation_mode == HVAC_CONTROLLER_MODE_COOL ? SUPLA_HVAC_MODE_COOL :
                                                                    SUPLA_HVAC_MODE_HEAT;
            float setpoint_c = (program + 1) * 5 + 5;
            if (setpoint_c < data->controller.options.min_setpoint_c)
                setpoint_c = data->controller.options.min_setpoint_c;
            else if (setpoint_c > data->controller.options.max_setpoint_c)
                setpoint_c = data->controller.options.max_setpoint_c;
            if (data->operation_mode == HVAC_CONTROLLER_MODE_COOL)
                data->nvs_state.schedule.Program[program].SetpointTemperatureCool =
                    temperature_to_protocol(setpoint_c);
            else
                data->nvs_state.schedule.Program[program].SetpointTemperatureHeat =
                    temperature_to_protocol(setpoint_c);
        }
        data->nvs_state.schedule_valid = true;
    }

    config->ConfigSize = sizeof(data->nvs_state.schedule);
    memcpy(config->Config, &data->nvs_state.schedule, sizeof(data->nvs_state.schedule));
    rc = thermostat_nvs_state_store(channel, data);
    xSemaphoreGive(data->mutex);
    if (rc != ESP_OK)
        return rc;

    ESP_LOGI(TAG, "Providing default OFF schedule");
    return SUPLA_RESULT_TRUE;
}

supla_channel_t *supla_thermostat_channel_create(const struct thermostat_channel_config *config)
{
    const supla_channel_config_t channel_config = {
        .type = SUPLA_CHANNELTYPE_HVAC,
        .supported_functions = SUPLA_BIT_FUNC_HVAC_THERMOSTAT |
                               SUPLA_BIT_FUNC_HVAC_DOMESTIC_HOT_WATER,
        .default_function = SUPLA_CHANNELFNC_HVAC_THERMOSTAT,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE | SUPLA_CHANNEL_FLAG_COUNTDOWN_TIMER_SUPPORTED,
        .on_channel_init = thermostat_channel_init,
        .on_set_value = thermostat_set_value,
        .on_config_set = thermostat_config_set,
        .on_config_recv = thermostat_config_recv,
        .on_sched_recv = thermostat_schedule_recv,
        .on_sched_set = thermostat_schedule_set,
    };
    struct thermostat_channel_data *data;
    struct hvac_controller_config   controller_config;
    struct hvac_controller_options  controller_options;
    struct hvac_controller_hal      controller_hal;
    esp_timer_create_args_t         timer_args = {
                .name = "thermostat",
                .dispatch_method = ESP_TIMER_TASK,
                .callback = thermostat_timer,
    };
    esp_timer_create_args_t countdown_timer_args = {
        .name = "thermostat-off",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = thermostat_countdown_timer_event,
    };
    uint32_t         poll_interval_ms;
    supla_channel_t *channel;

    if (!config) {
        ESP_LOGE(TAG, "Invalid thermostat channel configuration");
        return NULL;
    }

    controller_options = config->controller_options;
    if (controller_options.min_setpoint_c == 0.0f && controller_options.max_setpoint_c == 0.0f) {
        controller_options.min_setpoint_c = THERMOSTAT_DEFAULT_MIN_SETPOINT_C;
        controller_options.max_setpoint_c = THERMOSTAT_DEFAULT_MAX_SETPOINT_C;
    }
    if (controller_options.supported_modes == 0)
        controller_options.supported_modes = HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL;

    if ((config->fallback_thermometer &&
         !is_initialized_thermometer(config->fallback_thermometer)) ||
        !is_initialized_relay(config->relay) ||
        !is_thermometer_channel(config->thermometer_channel) ||
        (config->heat_or_cold_source_channel &&
         (!hvac_source_channel_is_valid(config->heat_or_cold_source_channel) ||
          !supla_channel_get_assigned_device(config->heat_or_cold_source_channel) ||
          supla_channel_get_assigned_device(config->heat_or_cold_source_channel) !=
              supla_channel_get_assigned_device(config->thermometer_channel))) ||
        !isfinite(controller_options.min_setpoint_c) ||
        !isfinite(controller_options.max_setpoint_c) ||
        controller_options.min_setpoint_c < HVAC_CONTROLLER_MIN_SETPOINT_C ||
        controller_options.max_setpoint_c > HVAC_CONTROLLER_MAX_SETPOINT_C ||
        controller_options.min_setpoint_c >= controller_options.max_setpoint_c ||
        controller_options.supported_modes != HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL ||
        ((controller_options.temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ||
          controller_options.aux_min_max_enabled) &&
         !config->aux_thermometer_channel) ||
        !thermostat_setpoint_is_valid(config->setpoint_c, controller_options.min_setpoint_c,
                                      controller_options.max_setpoint_c) ||
        (config->aux_thermometer_channel &&
         (!is_thermometer_channel(config->aux_thermometer_channel) ||
          config->aux_thermometer_channel == config->thermometer_channel ||
          config->aux_thermometer_type == SUPLA_HVAC_AUX_THERMOMETER_TYPE_NOT_SET ||
          config->aux_thermometer_type > SUPLA_HVAC_AUX_THERMOMETER_TYPE_GENERIC_COOLER)) ||
        (!config->aux_thermometer_channel &&
         config->aux_thermometer_type != SUPLA_HVAC_AUX_THERMOMETER_TYPE_NOT_SET) ||
        (controller_options.hysteresis_c != 0.0f &&
         (!isfinite(controller_options.hysteresis_c) ||
          controller_options.hysteresis_c < THERMOSTAT_MIN_HYSTERESIS_C ||
          controller_options.hysteresis_c > 20.0f))) {
        ESP_LOGE(TAG, "Invalid thermostat channel configuration");
        return NULL;
    }

    channel = supla_channel_create(&channel_config);
    if (!channel)
        return NULL;

    data = calloc(1, sizeof(*data));
    if (!data) {
        supla_channel_free(channel);
        return NULL;
    }

    data->mutex = xSemaphoreCreateMutex();
    if (!data->mutex) {
        free(data);
        supla_channel_free(channel);
        return NULL;
    }

    data->fallback_thermometer = config->fallback_thermometer;
    data->relay = config->relay;
    data->supla_channel = channel;
    data->thermometer_channel = config->thermometer_channel;
    data->aux_thermometer_channel = config->aux_thermometer_channel;
    data->heat_or_cold_source_channel = config->heat_or_cold_source_channel;
    data->aux_thermometer_type = config->aux_thermometer_type;
    data->operation_mode = HVAC_CONTROLLER_MODE_HEAT;

    data->nvs_state.manual_setpoint_c = config->setpoint_c;
    data->nvs_state.manual_enabled = false;
    controller_config.mode = HVAC_CONTROLLER_MODE_OFF;
    controller_config.heating_setpoint_c = config->setpoint_c;
    controller_config.cooling_setpoint_c = config->setpoint_c;
    controller_config.options = controller_options;
    controller_hal.context = data;
    controller_hal.read_temperature_c = thermostat_read_temperature_c;
    controller_hal.set_output = thermostat_set_output;
    controller_hal.read_aux_temperature_c =
        config->aux_thermometer_channel ? thermostat_read_aux_temperature_c : NULL;

    if (hvac_controller_init(&data->controller, &controller_hal, &controller_config) != 0) {
        ESP_LOGE(TAG, "Failed to initialize thermostat controller");
        vSemaphoreDelete(data->mutex);
        free(data);
        supla_channel_free(channel);
        return NULL;
    }
    data->nvs_state.manual_setpoint_c = config->setpoint_c;

    supla_channel_set_data(channel, data);
    poll_interval_ms = config->poll_interval_ms ? config->poll_interval_ms :
                                                  THERMOSTAT_DEFAULT_POLL_INTERVAL_MS;
    timer_args.arg = channel;

    if (esp_timer_create(&timer_args, &data->timer) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create thermostat timer");
        vSemaphoreDelete(data->mutex);
        free(data);
        supla_channel_free(channel);
        return NULL;
    }
    countdown_timer_args.arg = channel;
    if (esp_timer_create(&countdown_timer_args, &data->countdown_timer) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to create thermostat countdown timer");
        esp_timer_delete(data->timer);
        vSemaphoreDelete(data->mutex);
        free(data);
        supla_channel_free(channel);
        return NULL;
    }
    data->poll_interval_ms = poll_interval_ms;
    return channel;
}

int supla_thermostat_channel_delete(supla_channel_t *channel)
{
    struct thermostat_channel_data *data;
    esp_err_t                       rc;

    if (!channel)
        return ESP_ERR_INVALID_ARG;

    data = supla_channel_get_data(channel);
    if (!data)
        return supla_channel_free(channel);

    if (data->heat_or_cold_source_channel && supla_channel_get_assigned_device(channel)) {
        rc = hvac_source_channel_move_thermostat(
            data->heat_or_cold_source_channel, NULL, channel);
        if (rc != ESP_OK) {
            ESP_LOGE(TAG, "ch[%d]: failed to detach from HVAC source: %s",
                     supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
            return rc;
        }
        data->heat_or_cold_source_channel = NULL;
    }

    rc = esp_timer_stop(data->timer);
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE)
        ESP_LOGE(TAG, "ch[%d]: failed to stop thermostat timer: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    rc = esp_timer_delete(data->timer);
    if (rc != ESP_OK)
        ESP_LOGE(TAG, "ch[%d]: failed to delete thermostat timer: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    rc = esp_timer_stop(data->countdown_timer);
    if (rc != ESP_OK && rc != ESP_ERR_INVALID_STATE)
        ESP_LOGE(TAG, "ch[%d]: failed to stop thermostat countdown: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    rc = esp_timer_delete(data->countdown_timer);
    if (rc != ESP_OK)
        ESP_LOGE(TAG, "ch[%d]: failed to delete thermostat countdown timer: %s",
                 supla_channel_get_assigned_number(channel), esp_err_to_name(rc));
    vSemaphoreDelete(data->mutex);
    free(data);
    return supla_channel_free(channel);
}

int supla_thermostat_channel_set_setpoint(supla_channel_t *channel, float setpoint_c)
{
    struct thermostat_channel_data *data;
    int                             rc;

    if (!channel || !isfinite(setpoint_c))
        return ESP_ERR_INVALID_ARG;

    data = supla_channel_get_data(channel);
    if (!data || xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    if (!thermostat_setpoint_is_valid(setpoint_c, data->controller.options.min_setpoint_c,
                                      data->controller.options.max_setpoint_c)) {
        xSemaphoreGive(data->mutex);
        return ESP_ERR_INVALID_ARG;
    }

    rc = data->operation_mode == HVAC_CONTROLLER_MODE_COOL ?
             hvac_controller_set_cooling_setpoint(&data->controller, setpoint_c) :
             hvac_controller_set_heating_setpoint(&data->controller, setpoint_c);
    if (rc == 0) {
        data->nvs_state.manual_setpoint_c = setpoint_c;
        data->nvs_state.manual_enabled = true;
        data->nvs_state.weekly_schedule = false;
        rc = update_channel_value(channel, data);
        if (thermostat_nvs_state_store(channel, data) != ESP_OK && rc == ESP_OK)
            rc = ESP_FAIL;
        if (thermostat_set_countdown(channel, data, 0) != ESP_OK && rc == ESP_OK)
            rc = ESP_FAIL;
    } else
        rc = ESP_ERR_INVALID_ARG;
    xSemaphoreGive(data->mutex);
    return rc;
}

int supla_thermostat_channel_set_enabled(supla_channel_t *channel, bool enabled)
{
    struct thermostat_channel_data *data;
    int                             rc;

    if (!channel)
        return ESP_ERR_INVALID_ARG;

    data = supla_channel_get_data(channel);
    if (!data || xSemaphoreTake(data->mutex, portMAX_DELAY) != pdTRUE)
        return ESP_FAIL;

    data->nvs_state.manual_enabled = enabled;
    data->nvs_state.weekly_schedule = false;
    rc = update_channel_value(channel, data);
    if (thermostat_nvs_state_store(channel, data) != ESP_OK && rc == ESP_OK)
        rc = ESP_FAIL;
    if (thermostat_set_countdown(channel, data, 0) != ESP_OK && rc == ESP_OK)
        rc = ESP_FAIL;
    xSemaphoreGive(data->mutex);
    return rc;
}
