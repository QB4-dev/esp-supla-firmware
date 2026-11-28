/*
 * Copyright (c) 2026 <qb4.dev@gmail.com>
 *
 * SPDX-License-Identifier: LGPL-2.1-or-later
 */

#ifndef SUPLA_HVAC_CONTROLLER_H_
#define SUPLA_HVAC_CONTROLLER_H_

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Channel adapters resolve manual or scheduled settings into controller modes. */
#define HVAC_CONTROLLER_DEFAULT_HYSTERESIS_C 0.5f
#define HVAC_CONTROLLER_MIN_SETPOINT_C (-50.0f)
#define HVAC_CONTROLLER_MAX_SETPOINT_C 100.0f

enum hvac_controller_mode {
    HVAC_CONTROLLER_MODE_OFF,
    HVAC_CONTROLLER_MODE_HEAT,
    HVAC_CONTROLLER_MODE_COOL,
    HVAC_CONTROLLER_MODE_HEAT_COOL,
};

enum hvac_controller_output {
    HVAC_CONTROLLER_OUTPUT_OFF,
    HVAC_CONTROLLER_OUTPUT_HEATING,
    HVAC_CONTROLLER_OUTPUT_COOLING,
};

enum hvac_controller_algorithm {
    /* Switch around setpoint +/- half the hysteresis. */
    HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_MIDDLE,
    /* Heat switches on below setpoint-hysteresis; cool switches on above it. */
    HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST,
};

enum hvac_controller_temperature_source {
    HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM,
    HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY,
};

#define HVAC_CONTROLLER_MODE_CAPABILITY_HEAT (1U << 0)
#define HVAC_CONTROLLER_MODE_CAPABILITY_COOL (1U << 1)
#define HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL \
    (HVAC_CONTROLLER_MODE_CAPABILITY_HEAT | HVAC_CONTROLLER_MODE_CAPABILITY_COOL)

/**
 * The output callback must select exactly one output, or turn all outputs off.
 */
struct hvac_controller_hal {
    void *context;
    int (*read_temperature_c)(void *context, float *temperature_c);
    /* Required when auxiliary control or auxiliary limits are enabled. */
    int (*read_aux_temperature_c)(void *context, float *temperature_c);
    int (*set_output)(void *context, enum hvac_controller_output output);
};

/**
 * Protocol-neutral runtime settings. The SUPLA adapter translates
 * TChannelConfig_HVAC into these values; protocol-only channel IDs and UI flags
 * remain in the adapter.
 */
struct hvac_controller_options {
    unsigned int supported_modes; /**< HVAC_CONTROLLER_MODE_CAPABILITY_*; 0 means all modes. */
    /* Only the two ON/OFF algorithms below are implemented; PID is not advertised. */
    enum hvac_controller_algorithm algorithm;
    enum hvac_controller_temperature_source temperature_source;
    float hysteresis_c;
    float min_setpoint_c;
    float max_setpoint_c;
    float aux_hysteresis_c; /**< 0 uses hysteresis_c. */
    float aux_min_temperature_c;
    float aux_max_temperature_c;
    float eco_setpoint_c;
    float comfort_setpoint_c;
    float boost_setpoint_c;
    float below_alarm_c;
    float above_alarm_c;
    float min_heat_cool_offset_c;
    float max_heat_cool_offset_c;
    uint32_t min_on_time_ms;
    uint32_t min_off_time_ms;
    enum hvac_controller_output output_on_error; /**< Defaults to OFF. */
    bool freeze_protection_enabled;
    float freeze_protection_c;
    bool heat_protection_enabled;
    float heat_protection_c;
    bool eco_setpoint_enabled;
    bool comfort_setpoint_enabled;
    bool boost_setpoint_enabled;
    bool below_alarm_enabled;
    bool above_alarm_enabled;
    bool aux_min_max_enabled;
    float aux_min_setpoint_c;
    float aux_max_setpoint_c;
};

struct hvac_controller_config {
    enum hvac_controller_mode mode;
    float heating_setpoint_c;
    float cooling_setpoint_c;
    struct hvac_controller_options options;
};

struct hvac_controller {
    struct hvac_controller_hal hal;
    enum hvac_controller_mode  mode;
    enum hvac_controller_output output;
    float                      heating_setpoint_c;
    float                      cooling_setpoint_c;
    struct hvac_controller_options options;
    uint64_t                   output_changed_at_ms;
    bool                       protection_active;
    bool                       forced_off_by_sensor;
    bool                       below_alarm_active;
    bool                       above_alarm_active;
    bool                       output_state_known;
};

int  hvac_controller_init(struct hvac_controller *controller, const struct hvac_controller_hal *hal,
                          const struct hvac_controller_config *config);
int  hvac_controller_set_mode(struct hvac_controller *controller, enum hvac_controller_mode mode);
int  hvac_controller_set_setpoints(struct hvac_controller *controller, float heating_setpoint_c,
                                   float cooling_setpoint_c);
int  hvac_controller_set_heating_setpoint(struct hvac_controller *controller, float setpoint_c);
int  hvac_controller_set_cooling_setpoint(struct hvac_controller *controller, float setpoint_c);
int  hvac_controller_set_hysteresis(struct hvac_controller *controller, float hysteresis_c);
int  hvac_controller_set_options(struct hvac_controller *controller,
                                 const struct hvac_controller_options *options);
int  hvac_controller_update(struct hvac_controller *controller);
int  hvac_controller_update_with_temperature(struct hvac_controller *controller, float temperature_c);
int  hvac_controller_update_with_temperatures(struct hvac_controller *controller,
                                              float room_temperature_c,
                                              float auxiliary_temperature_c);
bool hvac_controller_is_heating(const struct hvac_controller *controller);
bool hvac_controller_is_cooling(const struct hvac_controller *controller);

#ifdef __cplusplus
}
#endif

#endif /* SUPLA_HVAC_CONTROLLER_H_ */
