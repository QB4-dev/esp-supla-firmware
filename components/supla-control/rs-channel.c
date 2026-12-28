/*
 * Copyright (c) 2025 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/rs-channel.h"
#include <stdlib.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <esp_log.h>
#include <esp_timer.h>

#define CHANNEL_SEMAPHORE_TAKE(mutex)                      \
    do {                                                   \
        if (!xSemaphoreTake(mutex, pdMS_TO_TICKS(1000))) { \
            ESP_LOGE(TAG, "can't take mutex");             \
            return ESP_ERR_TIMEOUT;                        \
        }                                                  \
    } while (0)

#define CHANNEL_SEMAPHORE_GIVE(mutex)          \
    do {                                       \
        if (!xSemaphoreGive(mutex)) {          \
            ESP_LOGE(TAG, "can't give mutex"); \
            return ESP_FAIL;                   \
        }                                      \
    } while (0)

#define RS_TIMER_INTERVAL 100   //ms
#define RS_REPORT_INTERVAL 500  //ms
#define RS_STORE_INTERVAL 10000 //ms

static const char *TAG = "RS-CH";

struct rs_nvs_state {
    int    active_func;
    int8_t stored_pos;
    union {
        TChannelConfig_RollerShutter rs_conf;
        TChannelConfig_FacadeBlind   blinds_conf;
    };
};

struct rs_channel_data {
    SemaphoreHandle_t      mutex;
    const rollershutter_t *shutter;
    rollershutter_motion_t state;
    rollershutter_motion_t last_state;
    bool                   calibration;
    float                  real_pos; // 0 - open; 100 - closed
    int8_t                 target_pos;
    TickType_t             report_tick;
    TickType_t             store_tick;
    esp_timer_handle_t     timer;
    struct rs_nvs_state    nvs_state;
};

static int supla_rs_channel_get_base_function(supla_channel_t *ch)
{
    int base_func = SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER;
    int active_func;

    supla_channel_get_active_function(ch, &active_func);
    switch (active_func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROOFWINDOW:
    case SUPLA_CHANNELFNC_TERRACE_AWNING:
    case SUPLA_CHANNELFNC_PROJECTOR_SCREEN:
    case SUPLA_CHANNELFNC_CURTAIN:
    case SUPLA_CHANNELFNC_CONTROLLINGTHEGARAGEDOOR:
        base_func = SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER;
        break;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND:
    case SUPLA_CHANNELFNC_VERTICAL_BLIND:
        base_func = SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND;
        break;
    default:
        break;
    }
    return base_func;
}

static int supla_rs_channel_get_opening_time(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    struct rs_nvs_state    *conf = &data->nvs_state;
    const int               base_func = supla_rs_channel_get_base_function(ch);

    switch (base_func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER:
        return conf->rs_conf.OpeningTimeMS;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND:
        return conf->blinds_conf.OpeningTimeMS;
    default:
        return 0;
    }
}

static int supla_rs_channel_get_closing_time(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    struct rs_nvs_state    *conf = &data->nvs_state;
    const int               base_func = supla_rs_channel_get_base_function(ch);

    switch (base_func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER:
        return conf->rs_conf.ClosingTimeMS;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND:
        return conf->blinds_conf.ClosingTimeMS;
    default:
        return 0;
    }
}

//static int supla_rs_channel_get_tilting_time(supla_channel_t *ch)
//{
//    struct rs_channel_data *data = supla_channel_get_data(ch);
//    struct rs_nvs_state    *conf = &data->nvs_state;
//    const int               base_func = supla_rs_channel_get_base_function(ch);
//
//    switch (base_func) {
//    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER:
//        return 0;
//    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND:
//        return conf->blinds_conf.TiltingTimeMS;
//    default:
//        return 0;
//    }
//}

static int supla_rs_channel_init(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    const int               ch_num = supla_channel_get_assigned_number(ch);
    esp_err_t               rc;

    supla_log(LOG_INFO, "ch[%d] rs_ch init", ch_num);
    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    data->real_pos = -1; //need calibration if not read correctly from nvs
    rc = supla_esp_nvs_channel_state_restore(ch, &data->nvs_state, sizeof(data->nvs_state));
    if (rc == ESP_OK) {
        supla_log(LOG_INFO, "ch[%d] rs_ch nvs read OK:func=%d pos=%d", ch_num,
                  data->nvs_state.active_func, data->nvs_state.stored_pos);

        supla_channel_set_active_function(ch, data->nvs_state.active_func);
        data->real_pos = data->nvs_state.stored_pos;
        data->target_pos = data->real_pos;
    }
    //enable calibration if position is unknown
    if (data->real_pos < 0) {
        supla_log(LOG_WARNING, "ch[%d] rs_ch needs calibration", ch_num);
        data->calibration = true;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return SUPLA_RESULTCODE_TRUE;
}

static int supla_rs_channel_internal_stop(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);

    if (data->state != ROLLERSHUTTER_STOPPED) {
        data->last_state = data->state;
        switch (data->last_state) {
        case ROLLERSHUTTER_CLOSING:
            //calibration completed
            if (data->calibration && data->target_pos == 100) {
                data->calibration = false;
                data->real_pos = 100;
            }
            break;
        case ROLLERSHUTTER_OPENING:
            //calibration completed
            if (data->calibration && data->target_pos == 0) {
                data->calibration = false;
                data->real_pos = 0;
            }
            break;
        default:
            break;
        }
    }

    data->state = ROLLERSHUTTER_STOPPED;
    data->target_pos = data->real_pos;
    return rollershutter_move(data->shutter, ROLLERSHUTTER_STOPPED);
}

static int supla_rs_set(supla_channel_t *ch, TSD_SuplaChannelNewValue *new_value)
{
    char task = new_value->value[0];
    char tilt = new_value->value[1];
    int  rc = ESP_ERR_NOT_SUPPORTED;

    uint32_t open = ((new_value->DurationMS >> 0) & 0xFFFF) * 100;
    uint32_t close = ((new_value->DurationMS >> 16) & 0xFFFF) * 100;

    supla_log(LOG_INFO, "rs set task=%d tilt=%d open=%dms close=%dms", task, tilt, open, close);

    switch (task) {
    case 0: // STOP
        rc = supla_rs_channel_move_stop(ch);
        break;
    case 1: //MOVE DOWN
        rc = supla_rs_channel_move_down(ch);
        break;
    case 2: //MOVE UP
        rc = supla_rs_channel_move_up(ch);
        break;
    case 3: //DOWN_OR_STOP
        rc = supla_rs_channel_move_down_or_stop(ch);
        break;
    case 4: //UP_OR_STOP
        rc = supla_rs_channel_move_up_or_stop(ch);
        break;
    case 5: // STEP_BY_STEP
        rc = supla_rs_channel_step_by_step(ch);
        break;
    default:
        if (task >= 10 && task <= 110)
            rc = supla_rs_channel_set_target_position(ch, task - 10);
        break;
    }
    if (rc != ESP_OK)
        ESP_LOGE(TAG, "Shutter task %d failed: %s", task, esp_err_to_name(rc));
    return rc == ESP_OK ? SUPLA_RESULT_TRUE : SUPLA_RESULT_FALSE;
}

static void report_position(supla_channel_t *ch, int8_t position, bool calibrating)
{
    int flags = calibrating ? RS_VALUE_FLAG_CALIBRATION_IN_PROGRESS : 0;
    if (supla_rs_channel_get_base_function(ch) == SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND) {
        TDSC_FacadeBlindValue value = { .position = position, .flags = flags };
        supla_channel_set_facadeblind_value(ch, &value);
    } else {
        TDSC_RollerShutterValue value = { .position = position, .flags = flags };
        supla_channel_set_roller_shutter_value(ch, &value);
    }
}

static void position_changed(void *arg, uint8_t position)
{
    report_position(arg, position, false);
}

static int supla_rs_tick(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    const int               ch_num = supla_channel_get_assigned_number(ch);
    int                     opening_time, closing_time;
    float                   diff;
    int8_t                  position;
    int                     output_rc = ESP_OK;
    TickType_t              ticks = xTaskGetTickCount();

    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    opening_time = supla_rs_channel_get_opening_time(ch);
    closing_time = supla_rs_channel_get_closing_time(ch);
    //tilting_time = supla_rs_channel_get_tilting_time(ch); TODO
    position = data->real_pos;

    if (position == data->target_pos) {
        data->state = ROLLERSHUTTER_STOPPED;
    } else if (position > data->target_pos) {
        data->state = ROLLERSHUTTER_OPENING;
    } else if (position < data->target_pos) {
        data->state = ROLLERSHUTTER_CLOSING;
    }

    switch (data->state) {
    case ROLLERSHUTTER_STOPPED:
    default:
        output_rc = rollershutter_move(data->shutter, ROLLERSHUTTER_STOPPED);
        break;
    case ROLLERSHUTTER_OPENING:
        diff = opening_time ? (100.0 * RS_TIMER_INTERVAL / opening_time) : 0;
        data->real_pos = (data->real_pos > 0) ? (data->real_pos - diff) : 0;
        if (diff && data->real_pos > data->target_pos) {
            output_rc = rollershutter_move(data->shutter, ROLLERSHUTTER_OPENING);
        } else {
            output_rc = supla_rs_channel_internal_stop(ch);
        }
        break;
    case ROLLERSHUTTER_CLOSING:
        diff = closing_time ? (100.0 * RS_TIMER_INTERVAL / closing_time) : 0;
        data->real_pos = (data->real_pos < 100) ? (data->real_pos + diff) : 100;
        if (diff && data->real_pos < data->target_pos) {
            output_rc = rollershutter_move(data->shutter, ROLLERSHUTTER_CLOSING);
        } else {
            output_rc = supla_rs_channel_internal_stop(ch);
        }
        break;
    }

    if (output_rc != ESP_OK)
        ESP_LOGE(TAG, "Failed to apply shutter motion: %s", esp_err_to_name(output_rc));

    if (ticks - data->report_tick > pdMS_TO_TICKS(RS_REPORT_INTERVAL)) {
        data->report_tick = ticks;

        if (data->state != ROLLERSHUTTER_STOPPED) {
            supla_log(LOG_INFO, "ch[%d] rs tick: %s position=%d target=%d last state=%d", ch_num,
                      data->state == ROLLERSHUTTER_STOPPED ? "IDLE" :
                      data->state == ROLLERSHUTTER_OPENING ? "OPENING" :
                      data->state == ROLLERSHUTTER_CLOSING ? "CLOSING" :
                                                             "??",
                      position, data->target_pos, data->last_state);
        }

        report_position(ch, data->calibration ? -1 : data->real_pos,
                        data->calibration && data->state != ROLLERSHUTTER_STOPPED);
    }

    if (ticks - data->store_tick > pdMS_TO_TICKS(RS_STORE_INTERVAL)) {
        data->store_tick = ticks;
        if (data->state == ROLLERSHUTTER_STOPPED && data->nvs_state.stored_pos != data->real_pos) {
            data->nvs_state.stored_pos = data->real_pos;
            supla_esp_nvs_channel_state_store(ch, &data->nvs_state, sizeof(data->nvs_state));
        }
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return output_rc;
}

static void rs_timer_event(void *ch)
{
    supla_rs_tick(ch);
}

static int supla_rs_config_to_srv(supla_channel_t *ch, TSDS_SetChannelConfig *config)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    struct rs_nvs_state    *nvs_conf = &data->nvs_state;
    int                     base_func;

    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    config->Func = nvs_conf->active_func;

    base_func = supla_rs_channel_get_base_function(ch);
    switch (base_func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_RollerShutter *rs_conf = &nvs_conf->rs_conf;
            supla_log(LOG_INFO, "ch[%d] send roller shutter config: open=%dms close=%dms",
                      config->ChannelNumber, rs_conf->OpeningTimeMS, rs_conf->ClosingTimeMS);

            config->ConfigSize = sizeof(nvs_conf->rs_conf);
            memcpy(&config->Config, &nvs_conf->rs_conf, sizeof(nvs_conf->rs_conf));
        }
    } break;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_FacadeBlind *blinds_conf = &nvs_conf->blinds_conf;
            supla_log(LOG_INFO, "ch[%d] send facade blind config: open=%dms close=%dms tilt=%dms",
                      config->ChannelNumber, blinds_conf->OpeningTimeMS, blinds_conf->ClosingTimeMS,
                      blinds_conf->TiltingTimeMS);

            config->ConfigSize = sizeof(nvs_conf->blinds_conf);
            memcpy(&config->Config, &nvs_conf->blinds_conf, sizeof(nvs_conf->blinds_conf));
        }
    } break;
    default:
        break;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return ESP_OK;
}

static int supla_rs_config_from_srv(supla_channel_t *ch, TSD_ChannelConfig *config)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    struct rs_nvs_state    *nvs = &data->nvs_state;
    int                     base_func;
    const int               ch_num = config->ChannelNumber;

    supla_log(LOG_INFO, "ch[%d] rs_ch got config from srv: fn=%d type=%d size=%d", ch_num,
              config->Func, config->ConfigType, config->ConfigSize);

    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    base_func = supla_rs_channel_get_base_function(ch);
    switch (base_func) {
    case SUPLA_CHANNELFNC_CONTROLLINGTHEROLLERSHUTTER: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_RollerShutter *rs_conf = (TChannelConfig_RollerShutter *)config->Config;
            supla_log(LOG_INFO, "roller shutter config: opening %dms closing %dms",
                      rs_conf->OpeningTimeMS, rs_conf->ClosingTimeMS);

            if (memcmp(rs_conf, &nvs->rs_conf, sizeof(nvs->rs_conf)) != 0) {
                supla_log(LOG_WARNING, "ch[%d] config altered - needs calibration", ch_num);
                nvs->active_func = config->Func;
                nvs->rs_conf = *rs_conf;
                data->calibration = true; //will need calibration
                supla_esp_nvs_channel_state_store(ch, &data->nvs_state, sizeof(data->nvs_state));
            }
        }
    } break;
    case SUPLA_CHANNELFNC_CONTROLLINGTHEFACADEBLIND: {
        if (config->ConfigType == SUPLA_CONFIG_TYPE_DEFAULT && config->ConfigSize > 0) {
            TChannelConfig_FacadeBlind *blinds_conf = (TChannelConfig_FacadeBlind *)config->Config;
            supla_log(LOG_INFO, "facade blind config: opening %dms closing %dms tilting %dms",
                      blinds_conf->OpeningTimeMS, blinds_conf->ClosingTimeMS,
                      blinds_conf->TiltingTimeMS);

            if (memcmp(blinds_conf, &nvs->blinds_conf, sizeof(nvs->blinds_conf)) != 0) {
                supla_log(LOG_WARNING, "ch[%d] config altered - needs calibration", ch_num);
                nvs->active_func = config->Func;
                nvs->blinds_conf = *blinds_conf;
                data->calibration = true; //will need calibration
                supla_esp_nvs_channel_state_store(ch, &data->nvs_state, sizeof(data->nvs_state));
            }
        }
    } break;
    default:
        break;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return ESP_OK;
}

static int supla_rs_on_calcfg_from_srv(supla_channel_t *ch, TSD_DeviceCalCfgRequest *calcfg)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    int                     rc = SUPLA_CALCFG_RESULT_FALSE;

    supla_log(LOG_INFO, "ch[%d] rs_ch got calcfg from srv: cmd=%d type=%d size=%d",
              calcfg->ChannelNumber, calcfg->Command, calcfg->DataType, calcfg->DataSize);

    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    switch (calcfg->Command) {
    case SUPLA_CALCFG_CMD_RECALIBRATE:
        data->calibration = true;
        rc = SUPLA_CALCFG_RESULT_IN_PROGRESS;
        break;
    default:
        break;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return rc;
}

supla_channel_t *supla_rs_channel_create(const struct rs_channel_config *config)
{
    supla_channel_config_t  supla_channel_config;
    esp_timer_create_args_t timer_args = {
        .name = "rs",
        .dispatch_method = ESP_TIMER_TASK,
        .callback = rs_timer_event,
    };
    struct rs_channel_data *data;
    supla_channel_t        *ch;
    int                     rc;

    if (!config || !config->shutter || !config->shutter->backend)
        return NULL;

    bool timed = !rollershutter_has_positioning(config->shutter);
    supla_channel_config = (supla_channel_config_t){
        .type = SUPLA_CHANNELTYPE_RELAY,
        .supported_functions = config->supported_functions,
        .sync_values_onchange = timed,
        .default_function = config->default_function,
        .flags = SUPLA_CHANNEL_FLAG_CHANNELSTATE,
        .on_set_value = supla_rs_set,
    };
    if (timed) {
        supla_channel_config.flags |= SUPLA_CHANNEL_FLAG_RS_SBS_AND_STOP_ACTIONS;
        supla_channel_config.on_channel_init = supla_rs_channel_init;
        supla_channel_config.on_calcfg_req = supla_rs_on_calcfg_from_srv;
        supla_channel_config.on_config_set = supla_rs_config_to_srv;
        supla_channel_config.on_config_recv = supla_rs_config_from_srv;
    }

    ch = supla_channel_create(&supla_channel_config);
    if (!ch)
        return NULL;

    data = calloc(1, sizeof(struct rs_channel_data));
    if (!data) {
        supla_channel_free(ch);
        return NULL;
    }

    data->shutter = config->shutter;
    supla_channel_set_data(ch, data);
    if (!timed) {
        rc = rollershutter_set_listener(data->shutter, position_changed, ch);
        if (rc != ESP_OK)
            goto fail;
        return ch;
    }
    data->mutex = xSemaphoreCreateMutex();
    if (!data->mutex) {
        rc = ESP_ERR_NO_MEM;
        goto fail;
    }
    data->real_pos = -1;
    data->target_pos = data->real_pos;
    rc = rollershutter_move(data->shutter, ROLLERSHUTTER_STOPPED);
    timer_args.arg = ch;
    if (rc == ESP_OK)
        rc = esp_timer_create(&timer_args, &data->timer);
    if (rc == ESP_OK)
        rc = esp_timer_start_periodic(data->timer, RS_TIMER_INTERVAL * 1000);
    if (rc == ESP_OK)
        return ch;
fail:
    ESP_LOGE(TAG, "Shutter initialization failed: %s", esp_err_to_name(rc));
    if (data->timer)
        esp_timer_delete(data->timer);
    if (data->mutex)
        vSemaphoreDelete(data->mutex);
    supla_channel_set_data(ch, NULL);
    free(data);
    supla_channel_free(ch);
    return NULL;
}

int supla_rs_channel_delete(supla_channel_t *ch)
{
    struct rs_channel_data *data;
    int                     output_rc;
    int                     timer_rc;

    if (!ch)
        return ESP_ERR_INVALID_ARG;

    data = supla_channel_get_data(ch);
    if (!data)
        return supla_channel_free(ch);

    if (data->timer) {
        timer_rc = esp_timer_stop(data->timer);
        if (timer_rc != ESP_OK && timer_rc != ESP_ERR_INVALID_STATE)
            return timer_rc;
        CHANNEL_SEMAPHORE_TAKE(data->mutex);
        output_rc = supla_rs_channel_internal_stop(ch);
        CHANNEL_SEMAPHORE_GIVE(data->mutex);
        timer_rc = esp_timer_delete(data->timer);
        if (timer_rc != ESP_OK)
            return timer_rc;
        vSemaphoreDelete(data->mutex);
    } else {
        output_rc = rollershutter_move(data->shutter, ROLLERSHUTTER_STOPPED);
        int rc = rollershutter_set_listener(data->shutter, NULL, NULL);
        if (rc != ESP_OK)
            return rc;
    }

    supla_channel_set_data(ch, NULL);
    free(data);
    int free_rc = supla_channel_free(ch);
    return output_rc != ESP_OK ? output_rc : free_rc;
}

static int move(supla_channel_t *ch, rollershutter_motion_t motion, bool or_stop)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    int                     rc = ESP_OK;

    // Position feedback alone cannot distinguish a moving drive from a stopped one.
    if (rollershutter_has_positioning(data->shutter))
        return or_stop ? ESP_ERR_NOT_SUPPORTED : rollershutter_move(data->shutter, motion);

    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    if (motion == ROLLERSHUTTER_STOPPED || (or_stop && data->state != ROLLERSHUTTER_STOPPED)) {
        rc = supla_rs_channel_internal_stop(ch);
    } else {
        data->state = motion;
        data->target_pos = motion == ROLLERSHUTTER_OPENING ? 0 : 100;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return rc;
}

int supla_rs_channel_move_stop(supla_channel_t *ch)
{
    return move(ch, ROLLERSHUTTER_STOPPED, false);
}

int supla_rs_channel_move_down(supla_channel_t *ch)
{
    return move(ch, ROLLERSHUTTER_CLOSING, false);
}

int supla_rs_channel_move_up(supla_channel_t *ch)
{
    return move(ch, ROLLERSHUTTER_OPENING, false);
}

int supla_rs_channel_move_down_or_stop(supla_channel_t *ch)
{
    return move(ch, ROLLERSHUTTER_CLOSING, true);
}

int supla_rs_channel_move_up_or_stop(supla_channel_t *ch)
{
    return move(ch, ROLLERSHUTTER_OPENING, true);
}

int supla_rs_channel_step_by_step(supla_channel_t *ch)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);
    int                     rc = ESP_OK;

    if (rollershutter_has_positioning(data->shutter))
        return ESP_ERR_NOT_SUPPORTED;
    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    if (data->state != ROLLERSHUTTER_STOPPED) {
        rc = supla_rs_channel_internal_stop(ch);
    } else if (data->last_state == ROLLERSHUTTER_OPENING) {
        data->state = ROLLERSHUTTER_CLOSING;
        data->target_pos = 100;
    } else if (data->last_state == ROLLERSHUTTER_CLOSING) {
        data->state = ROLLERSHUTTER_OPENING;
        data->target_pos = 0;
    } else if (data->real_pos < 50) {
        data->state = ROLLERSHUTTER_CLOSING;
        data->target_pos = 100;
    } else {
        data->state = ROLLERSHUTTER_OPENING;
        data->target_pos = 0;
    }
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return rc;
}

int supla_rs_channel_set_target_position(supla_channel_t *ch, int8_t target)
{
    struct rs_channel_data *data = supla_channel_get_data(ch);

    if (target < 0 || target > 100)
        return ESP_ERR_INVALID_ARG;
    if (rollershutter_has_positioning(data->shutter))
        return rollershutter_set_position(data->shutter, target);
    CHANNEL_SEMAPHORE_TAKE(data->mutex);
    data->target_pos = target;
    CHANNEL_SEMAPHORE_GIVE(data->mutex);
    return ESP_OK;
}
