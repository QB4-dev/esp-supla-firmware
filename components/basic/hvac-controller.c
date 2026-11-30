/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#include "include/hvac-controller.h"
#include <esp_timer.h>
#include <math.h>
#include <string.h>

#define HVAC_CONTROLLER_INVALID_ARGUMENT (-1)
#define HVAC_CONTROLLER_INVALID_TEMPERATURE (-2)

static bool valid_mode(enum hvac_controller_mode mode)
{
    return mode == HVAC_CONTROLLER_MODE_OFF || mode == HVAC_CONTROLLER_MODE_HEAT ||
           mode == HVAC_CONTROLLER_MODE_COOL || mode == HVAC_CONTROLLER_MODE_HEAT_COOL;
}

static unsigned int mode_capability(enum hvac_controller_mode mode)
{
    switch (mode) {
    case HVAC_CONTROLLER_MODE_HEAT:
        return HVAC_CONTROLLER_MODE_CAPABILITY_HEAT;
    case HVAC_CONTROLLER_MODE_COOL:
        return HVAC_CONTROLLER_MODE_CAPABILITY_COOL;
    case HVAC_CONTROLLER_MODE_HEAT_COOL:
        return HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL;
    default:
        return 0;
    }
}

static uint64_t controller_time_ms(void)
{
    return (uint64_t)(esp_timer_get_time() / 1000);
}

static bool mode_is_supported(const struct hvac_controller_options *options,
                              enum hvac_controller_mode mode)
{
    unsigned int capability = mode_capability(mode);
    return !capability || !options->supported_modes ||
           (options->supported_modes & capability) == capability;
}

static bool valid_setpoint(float setpoint_c, const struct hvac_controller_options *options)
{
    return isfinite(setpoint_c) && setpoint_c >= options->min_setpoint_c &&
           setpoint_c <= options->max_setpoint_c;
}

static bool valid_heat_cool_setpoints(float heating_setpoint_c, float cooling_setpoint_c,
                                      const struct hvac_controller_options *options)
{
    float offset_c = cooling_setpoint_c - heating_setpoint_c;
    return heating_setpoint_c < cooling_setpoint_c &&
           offset_c >= options->min_heat_cool_offset_c &&
           offset_c <= options->max_heat_cool_offset_c;
}

static bool valid_options(const struct hvac_controller *controller,
                          const struct hvac_controller_options *options)
{
    const unsigned int all_modes = HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL;
    bool needs_room_temperature =
        options && (options->temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM ||
                    options->freeze_protection_enabled || options->heat_protection_enabled ||
                    options->below_alarm_enabled || options->above_alarm_enabled);

    if (!options || (options->supported_modes & ~all_modes) ||
        options->algorithm < HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_MIDDLE ||
        options->algorithm > HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST ||
        options->temperature_source < HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM ||
        options->temperature_source > HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ||
        !isfinite(options->min_setpoint_c) || !isfinite(options->max_setpoint_c) ||
        !isfinite(options->hysteresis_c) || options->hysteresis_c <= 0.0f ||
        options->hysteresis_c > 20.0f ||
        options->min_setpoint_c < HVAC_CONTROLLER_MIN_SETPOINT_C ||
        options->max_setpoint_c > HVAC_CONTROLLER_MAX_SETPOINT_C ||
        options->min_setpoint_c >= options->max_setpoint_c ||
        !isfinite(options->aux_min_temperature_c) ||
        !isfinite(options->aux_max_temperature_c) ||
        options->aux_min_temperature_c < HVAC_CONTROLLER_MIN_SETPOINT_C ||
        options->aux_max_temperature_c > HVAC_CONTROLLER_MAX_SETPOINT_C ||
        options->aux_min_temperature_c >= options->aux_max_temperature_c ||
        !isfinite(options->min_heat_cool_offset_c) ||
        !isfinite(options->max_heat_cool_offset_c) ||
        options->min_heat_cool_offset_c < 0.0f ||
        options->max_heat_cool_offset_c <= options->min_heat_cool_offset_c ||
        options->max_heat_cool_offset_c >
            HVAC_CONTROLLER_MAX_SETPOINT_C - HVAC_CONTROLLER_MIN_SETPOINT_C ||
        (options->aux_hysteresis_c != 0.0f &&
         (!isfinite(options->aux_hysteresis_c) || options->aux_hysteresis_c <= 0.0f ||
          options->aux_hysteresis_c > 20.0f)) ||
        options->min_on_time_ms > 600000 || options->min_off_time_ms > 600000 ||
        (needs_room_temperature && (!controller || !controller->hal.read_temperature_c)) ||
        options->output_on_error < HVAC_CONTROLLER_OUTPUT_OFF ||
        options->output_on_error > HVAC_CONTROLLER_OUTPUT_COOLING ||
        (options->temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY &&
         (!controller || !controller->hal.read_aux_temperature_c)) ||
        (options->aux_min_max_enabled &&
         (!controller || !controller->hal.read_aux_temperature_c ||
          !isfinite(options->aux_min_setpoint_c) || !isfinite(options->aux_max_setpoint_c) ||
          options->aux_min_setpoint_c < options->aux_min_temperature_c ||
          options->aux_max_setpoint_c > options->aux_max_temperature_c ||
          options->aux_min_setpoint_c >= options->aux_max_setpoint_c)) ||
        (options->freeze_protection_enabled &&
         (!isfinite(options->freeze_protection_c) ||
          options->freeze_protection_c < options->min_setpoint_c ||
          options->freeze_protection_c > options->max_setpoint_c)) ||
        (options->heat_protection_enabled &&
         (!isfinite(options->heat_protection_c) ||
          options->heat_protection_c < options->min_setpoint_c ||
          options->heat_protection_c > options->max_setpoint_c)) ||
        (options->eco_setpoint_enabled &&
         !valid_setpoint(options->eco_setpoint_c, options)) ||
        (options->comfort_setpoint_enabled &&
         !valid_setpoint(options->comfort_setpoint_c, options)) ||
        (options->boost_setpoint_enabled &&
         !valid_setpoint(options->boost_setpoint_c, options)) ||
        (options->below_alarm_enabled &&
         !valid_setpoint(options->below_alarm_c, options)) ||
        (options->above_alarm_enabled &&
         !valid_setpoint(options->above_alarm_c, options)))
        return false;

    if ((options->freeze_protection_enabled &&
         options->supported_modes &&
         !(options->supported_modes & HVAC_CONTROLLER_MODE_CAPABILITY_HEAT)) ||
        (options->output_on_error == HVAC_CONTROLLER_OUTPUT_HEATING &&
         options->supported_modes &&
         !(options->supported_modes & HVAC_CONTROLLER_MODE_CAPABILITY_HEAT)) ||
        (options->output_on_error == HVAC_CONTROLLER_OUTPUT_COOLING &&
         options->supported_modes &&
         !(options->supported_modes & HVAC_CONTROLLER_MODE_CAPABILITY_COOL)))
        return false;

    return true;
}

static int set_output(struct hvac_controller *controller, enum hvac_controller_output output)
{
    int rc;

    if (controller->output_state_known && controller->output == output)
        return 0;

    rc = controller->hal.set_output(controller->hal.context, output);
    if (rc == 0) {
        controller->output = output;
        controller->output_state_known = true;
        controller->output_changed_at_ms = controller_time_ms();
    }
    return rc;
}

static int apply_output(struct hvac_controller *controller, enum hvac_controller_output output,
                        bool override_minimum_times)
{
    uint64_t now = controller_time_ms();
    int      rc;

    if (controller->output_state_known && controller->output == output)
        return 0;

    if (controller->output_state_known && controller->output != HVAC_CONTROLLER_OUTPUT_OFF) {
        if (!override_minimum_times &&
            now - controller->output_changed_at_ms <
                (uint64_t)controller->options.min_on_time_ms)
            return 0;
        rc = set_output(controller, HVAC_CONTROLLER_OUTPUT_OFF);
        if (rc != 0 || output == HVAC_CONTROLLER_OUTPUT_OFF)
            return rc;
        now = controller_time_ms();
    }

    if (output != HVAC_CONTROLLER_OUTPUT_OFF && !override_minimum_times &&
        controller->output_state_known && controller->output == HVAC_CONTROLLER_OUTPUT_OFF &&
        now - controller->output_changed_at_ms <
            (uint64_t)controller->options.min_off_time_ms)
        return 0;

    return set_output(controller, output);
}

int hvac_controller_init(struct hvac_controller *controller, const struct hvac_controller_hal *hal,
                         const struct hvac_controller_config *config)
{
    struct hvac_controller_options options;

    if (!controller || !hal || !config || !hal->set_output)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    options = config->options;
    if (options.min_setpoint_c == 0.0f && options.max_setpoint_c == 0.0f) {
        options.min_setpoint_c = HVAC_CONTROLLER_MIN_SETPOINT_C;
        options.max_setpoint_c = HVAC_CONTROLLER_MAX_SETPOINT_C;
    }
    if (options.hysteresis_c == 0.0f)
        options.hysteresis_c = HVAC_CONTROLLER_DEFAULT_HYSTERESIS_C;
    if (options.aux_min_temperature_c == 0.0f && options.aux_max_temperature_c == 0.0f) {
        options.aux_min_temperature_c = HVAC_CONTROLLER_MIN_SETPOINT_C;
        options.aux_max_temperature_c = HVAC_CONTROLLER_MAX_SETPOINT_C;
    }
    if (options.min_heat_cool_offset_c == 0.0f &&
        options.max_heat_cool_offset_c == 0.0f)
        options.max_heat_cool_offset_c =
            HVAC_CONTROLLER_MAX_SETPOINT_C - HVAC_CONTROLLER_MIN_SETPOINT_C;

    controller->hal = *hal;
    if (!valid_options(controller, &options) || !valid_mode(config->mode) ||
        !mode_is_supported(&options, config->mode) ||
        !valid_setpoint(config->heating_setpoint_c, &options) ||
        !valid_setpoint(config->cooling_setpoint_c, &options) ||
        (config->mode == HVAC_CONTROLLER_MODE_HEAT_COOL &&
         !valid_heat_cool_setpoints(config->heating_setpoint_c, config->cooling_setpoint_c,
                                    &options)))
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    memset(controller, 0, sizeof(*controller));
    controller->hal = *hal;
    controller->options = options;
    controller->mode = config->mode;
    controller->heating_setpoint_c = config->heating_setpoint_c;
    controller->cooling_setpoint_c = config->cooling_setpoint_c;

    return apply_output(controller, HVAC_CONTROLLER_OUTPUT_OFF, true);
}

int hvac_controller_set_mode(struct hvac_controller *controller, enum hvac_controller_mode mode)
{
    if (!controller || !valid_mode(mode) || !mode_is_supported(&controller->options, mode) ||
        (mode == HVAC_CONTROLLER_MODE_HEAT_COOL &&
         !valid_heat_cool_setpoints(controller->heating_setpoint_c,
                                    controller->cooling_setpoint_c, &controller->options)))
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    controller->mode = mode;
    return 0;
}

int hvac_controller_set_setpoints(struct hvac_controller *controller, float heating_setpoint_c,
                                  float cooling_setpoint_c)
{
    if (!controller || !valid_setpoint(heating_setpoint_c, &controller->options) ||
        !valid_setpoint(cooling_setpoint_c, &controller->options) ||
        (controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL &&
         !valid_heat_cool_setpoints(heating_setpoint_c, cooling_setpoint_c,
                                    &controller->options)))
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    controller->heating_setpoint_c = heating_setpoint_c;
    controller->cooling_setpoint_c = cooling_setpoint_c;
    return 0;
}

int hvac_controller_set_heating_setpoint(struct hvac_controller *controller, float setpoint_c)
{
    if (!controller)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;
    return hvac_controller_set_setpoints(controller, setpoint_c, controller->cooling_setpoint_c);
}

int hvac_controller_set_cooling_setpoint(struct hvac_controller *controller, float setpoint_c)
{
    if (!controller)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;
    return hvac_controller_set_setpoints(controller, controller->heating_setpoint_c, setpoint_c);
}

int hvac_controller_set_hysteresis(struct hvac_controller *controller, float hysteresis_c)
{
    if (!controller || !isfinite(hysteresis_c) || hysteresis_c <= 0.0f || hysteresis_c > 20.0f)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;
    controller->options.hysteresis_c = hysteresis_c;
    return 0;
}

int hvac_controller_set_options(struct hvac_controller *controller,
                                const struct hvac_controller_options *options)
{
    struct hvac_controller_options normalized;

    if (!controller || !options)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    normalized = *options;
    if (normalized.min_setpoint_c == 0.0f && normalized.max_setpoint_c == 0.0f) {
        normalized.min_setpoint_c = HVAC_CONTROLLER_MIN_SETPOINT_C;
        normalized.max_setpoint_c = HVAC_CONTROLLER_MAX_SETPOINT_C;
    }
    if (normalized.hysteresis_c == 0.0f)
        normalized.hysteresis_c = HVAC_CONTROLLER_DEFAULT_HYSTERESIS_C;
    if (normalized.aux_min_temperature_c == 0.0f && normalized.aux_max_temperature_c == 0.0f) {
        normalized.aux_min_temperature_c = HVAC_CONTROLLER_MIN_SETPOINT_C;
        normalized.aux_max_temperature_c = HVAC_CONTROLLER_MAX_SETPOINT_C;
    }
    if (normalized.min_heat_cool_offset_c == 0.0f &&
        normalized.max_heat_cool_offset_c == 0.0f)
        normalized.max_heat_cool_offset_c =
            HVAC_CONTROLLER_MAX_SETPOINT_C - HVAC_CONTROLLER_MIN_SETPOINT_C;
    if (!valid_options(controller, &normalized) ||
        !valid_setpoint(controller->heating_setpoint_c, &normalized) ||
        !valid_setpoint(controller->cooling_setpoint_c, &normalized) ||
        !mode_is_supported(&normalized, controller->mode) ||
        (controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL &&
         !valid_heat_cool_setpoints(controller->heating_setpoint_c,
                                    controller->cooling_setpoint_c, &normalized)))
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    controller->options = normalized;
    return 0;
}

static enum hvac_controller_output control_output(const struct hvac_controller *controller,
                                                  enum hvac_controller_mode mode,
                                                  float temperature_c, float setpoint_c,
                                                  float hysteresis_c)
{
    bool at_most = controller->options.algorithm ==
                   HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST;
    float half_hysteresis = hysteresis_c / 2.0f;

    switch (mode) {
    case HVAC_CONTROLLER_MODE_HEAT:
        if (controller->output == HVAC_CONTROLLER_OUTPUT_HEATING)
            return temperature_c < setpoint_c + (at_most ? 0.0f : half_hysteresis) ?
                       HVAC_CONTROLLER_OUTPUT_HEATING :
                       HVAC_CONTROLLER_OUTPUT_OFF;
        return temperature_c <= setpoint_c - (at_most ? hysteresis_c : half_hysteresis) ?
                   HVAC_CONTROLLER_OUTPUT_HEATING :
                   HVAC_CONTROLLER_OUTPUT_OFF;
    case HVAC_CONTROLLER_MODE_COOL:
        if (controller->output == HVAC_CONTROLLER_OUTPUT_COOLING)
            return temperature_c > setpoint_c - (at_most ? 0.0f : half_hysteresis) ?
                       HVAC_CONTROLLER_OUTPUT_COOLING :
                       HVAC_CONTROLLER_OUTPUT_OFF;
        return temperature_c >= setpoint_c + (at_most ? hysteresis_c : half_hysteresis) ?
                   HVAC_CONTROLLER_OUTPUT_COOLING :
                   HVAC_CONTROLLER_OUTPUT_OFF;
    case HVAC_CONTROLLER_MODE_HEAT_COOL:
        if (controller->output == HVAC_CONTROLLER_OUTPUT_HEATING) {
            if (temperature_c >=
                controller->cooling_setpoint_c + (at_most ? hysteresis_c : half_hysteresis))
                return HVAC_CONTROLLER_OUTPUT_COOLING;
            if (temperature_c < controller->heating_setpoint_c +
                                   (at_most ? 0.0f : half_hysteresis))
                return HVAC_CONTROLLER_OUTPUT_HEATING;
        } else if (controller->output == HVAC_CONTROLLER_OUTPUT_COOLING) {
            if (temperature_c <=
                controller->heating_setpoint_c - (at_most ? hysteresis_c : half_hysteresis))
                return HVAC_CONTROLLER_OUTPUT_HEATING;
            if (temperature_c > controller->cooling_setpoint_c -
                                    (at_most ? 0.0f : half_hysteresis))
                return HVAC_CONTROLLER_OUTPUT_COOLING;
        } else if (temperature_c <=
                   controller->heating_setpoint_c -
                       (at_most ? hysteresis_c : half_hysteresis)) {
            return HVAC_CONTROLLER_OUTPUT_HEATING;
        } else if (temperature_c >=
                   controller->cooling_setpoint_c +
                       (at_most ? hysteresis_c : half_hysteresis)) {
            return HVAC_CONTROLLER_OUTPUT_COOLING;
        }
        break;
    case HVAC_CONTROLLER_MODE_OFF:
        break;
    }

    return HVAC_CONTROLLER_OUTPUT_OFF;
}

static int apply_error_output(struct hvac_controller *controller, int error)
{
    int rc = apply_output(controller, controller->options.output_on_error, true);
    return rc != 0 ? rc : error;
}

int hvac_controller_update_with_temperatures(struct hvac_controller *controller,
                                             float room_temperature_c,
                                             float auxiliary_temperature_c)
{
    enum hvac_controller_output target_output;
    enum hvac_controller_output protection_output = HVAC_CONTROLLER_OUTPUT_OFF;
    float                       control_temperature_c;
    float                       control_hysteresis_c =
        controller ? controller->options.hysteresis_c : 0.0f;
    bool                        protection_active = false;
    bool                        override_minimum_times = false;

    if (!controller)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;

    controller->protection_active = false;
    controller->forced_off_by_sensor = false;
    controller->below_alarm_active =
        controller->options.below_alarm_enabled && isfinite(room_temperature_c) &&
        room_temperature_c < controller->options.below_alarm_c;
    controller->above_alarm_active =
        controller->options.above_alarm_enabled && isfinite(room_temperature_c) &&
        room_temperature_c > controller->options.above_alarm_c;
    if (controller->mode == HVAC_CONTROLLER_MODE_OFF)
        return apply_output(controller, HVAC_CONTROLLER_OUTPUT_OFF, true);

    if (controller->options.temperature_source ==
        HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY) {
        control_temperature_c = auxiliary_temperature_c;
        if (controller->options.aux_hysteresis_c > 0.0f)
            control_hysteresis_c = controller->options.aux_hysteresis_c;
    } else {
        control_temperature_c = room_temperature_c;
    }

    if (!isfinite(control_temperature_c) ||
        ((controller->options.freeze_protection_enabled ||
          controller->options.heat_protection_enabled ||
          controller->options.below_alarm_enabled ||
          controller->options.above_alarm_enabled) &&
         !isfinite(room_temperature_c)) ||
        (controller->options.aux_min_max_enabled && !isfinite(auxiliary_temperature_c)))
        return apply_error_output(controller, HVAC_CONTROLLER_INVALID_TEMPERATURE);

    target_output = control_output(controller, controller->mode, control_temperature_c,
                                   controller->mode == HVAC_CONTROLLER_MODE_COOL ?
                                       controller->cooling_setpoint_c :
                                       controller->heating_setpoint_c,
                                   control_hysteresis_c);

    if (controller->options.freeze_protection_enabled &&
        (controller->mode == HVAC_CONTROLLER_MODE_HEAT ||
         controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL)) {
        protection_output =
            control_output(controller, HVAC_CONTROLLER_MODE_HEAT, room_temperature_c,
                           controller->options.freeze_protection_c,
                           controller->options.hysteresis_c);
        protection_active = protection_output == HVAC_CONTROLLER_OUTPUT_HEATING;
    }
    if (controller->options.heat_protection_enabled &&
        (controller->mode == HVAC_CONTROLLER_MODE_COOL ||
         controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL)) {
        enum hvac_controller_output heat_protection_output =
            control_output(controller, HVAC_CONTROLLER_MODE_COOL, room_temperature_c,
                           controller->options.heat_protection_c,
                           controller->options.hysteresis_c);
        if (heat_protection_output != HVAC_CONTROLLER_OUTPUT_OFF) {
            protection_output = heat_protection_output;
            protection_active = true;
        }
    } else if (controller->options.heat_protection_enabled &&
               controller->mode == HVAC_CONTROLLER_MODE_HEAT) {
        float offset = controller->options.algorithm ==
                               HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST ?
                           0.0f :
                           controller->options.hysteresis_c / 2.0f;
        float cutoff = controller->output == HVAC_CONTROLLER_OUTPUT_HEATING ?
                           controller->options.heat_protection_c + offset :
                           controller->options.heat_protection_c - offset;
        if (room_temperature_c >= cutoff) {
            protection_active = true;
            protection_output = HVAC_CONTROLLER_OUTPUT_OFF;
        }
    }
    controller->protection_active = protection_active;
    if (protection_active) {
        target_output = protection_output;
        override_minimum_times = true;
    }

    if (controller->options.aux_min_max_enabled) {
        if ((controller->mode == HVAC_CONTROLLER_MODE_HEAT ||
             controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL) &&
            auxiliary_temperature_c < controller->options.aux_min_setpoint_c &&
            !protection_active) {
            target_output = HVAC_CONTROLLER_OUTPUT_HEATING;
            override_minimum_times = true;
        } else if ((controller->mode == HVAC_CONTROLLER_MODE_HEAT ||
                    controller->mode == HVAC_CONTROLLER_MODE_HEAT_COOL) &&
                   auxiliary_temperature_c >= controller->options.aux_max_setpoint_c &&
                   (target_output == HVAC_CONTROLLER_OUTPUT_HEATING ||
                    controller->output == HVAC_CONTROLLER_OUTPUT_HEATING)) {
            target_output = HVAC_CONTROLLER_OUTPUT_OFF;
            override_minimum_times = true;
            controller->forced_off_by_sensor = true;
        } else if (controller->mode == HVAC_CONTROLLER_MODE_COOL &&
                   auxiliary_temperature_c > controller->options.aux_max_setpoint_c &&
                   !protection_active) {
            target_output = HVAC_CONTROLLER_OUTPUT_COOLING;
            override_minimum_times = true;
        } else if (controller->mode == HVAC_CONTROLLER_MODE_COOL &&
                   auxiliary_temperature_c <= controller->options.aux_min_setpoint_c &&
                   (target_output == HVAC_CONTROLLER_OUTPUT_COOLING ||
                    controller->output == HVAC_CONTROLLER_OUTPUT_COOLING)) {
            target_output = HVAC_CONTROLLER_OUTPUT_OFF;
            override_minimum_times = true;
            controller->forced_off_by_sensor = true;
        }
    }

    return apply_output(controller, target_output, override_minimum_times);
}

int hvac_controller_update_with_temperature(struct hvac_controller *controller, float temperature_c)
{
    return hvac_controller_update_with_temperatures(controller, temperature_c, NAN);
}

int hvac_controller_update(struct hvac_controller *controller)
{
    float room_temperature_c = NAN;
    float auxiliary_temperature_c = NAN;
    bool  needs_room_temperature;
    bool  needs_auxiliary_temperature;
    int   rc;

    if (!controller)
        return HVAC_CONTROLLER_INVALID_ARGUMENT;
    needs_room_temperature =
        controller->options.temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM ||
        controller->options.freeze_protection_enabled ||
        controller->options.heat_protection_enabled ||
        controller->options.below_alarm_enabled || controller->options.above_alarm_enabled;
    needs_auxiliary_temperature =
        controller->options.temperature_source == HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY ||
        controller->options.aux_min_max_enabled;
    if (controller->mode == HVAC_CONTROLLER_MODE_OFF && !controller->options.below_alarm_enabled &&
        !controller->options.above_alarm_enabled)
        return apply_output(controller, HVAC_CONTROLLER_OUTPUT_OFF, true);

    if (needs_room_temperature) {
        rc = controller->hal.read_temperature_c(controller->hal.context, &room_temperature_c);
        if (rc != 0)
            return apply_error_output(controller, rc);
    }

    if (needs_auxiliary_temperature) {
        rc = controller->hal.read_aux_temperature_c(controller->hal.context,
                                                     &auxiliary_temperature_c);
        if (rc != 0)
            return apply_error_output(controller, rc);
    }

    return hvac_controller_update_with_temperatures(controller, room_temperature_c,
                                                    auxiliary_temperature_c);
}

bool hvac_controller_is_heating(const struct hvac_controller *controller)
{
    return controller && controller->output_state_known &&
           controller->output == HVAC_CONTROLLER_OUTPUT_HEATING;
}

bool hvac_controller_is_cooling(const struct hvac_controller *controller)
{
    return controller && controller->output_state_known &&
           controller->output == HVAC_CONTROLLER_OUTPUT_COOLING;
}
