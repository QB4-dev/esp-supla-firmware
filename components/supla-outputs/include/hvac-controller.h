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

/** Default controller hysteresis in degrees Celsius. */
#define HVAC_CONTROLLER_DEFAULT_HYSTERESIS_C 0.5f

/** Lowest accepted heating or cooling setpoint in degrees Celsius. */
#define HVAC_CONTROLLER_MIN_SETPOINT_C (-50.0f)

/** Highest accepted heating or cooling setpoint in degrees Celsius. */
#define HVAC_CONTROLLER_MAX_SETPOINT_C 100.0f

/** @brief Operating mode requested by a channel adapter. */
enum hvac_controller_mode {
    HVAC_CONTROLLER_MODE_OFF,      /**< All controller outputs are disabled. */
    HVAC_CONTROLLER_MODE_HEAT,     /**< Control the heating output. */
    HVAC_CONTROLLER_MODE_COOL,     /**< Control the cooling output. */
    HVAC_CONTROLLER_MODE_HEAT_COOL /**< Control heating and cooling outputs. */
};

/** @brief Output state selected by the controller. */
enum hvac_controller_output {
    HVAC_CONTROLLER_OUTPUT_OFF,     /**< Turn all outputs off. */
    HVAC_CONTROLLER_OUTPUT_HEATING, /**< Enable heating and disable cooling. */
    HVAC_CONTROLLER_OUTPUT_COOLING  /**< Enable cooling and disable heating. */
};

/** @brief Supported on/off temperature-control algorithms. */
enum hvac_controller_algorithm {
    /**
     * Switch around the setpoint: heat below setpoint minus half the
     * hysteresis, cool above setpoint plus half the hysteresis.
     */
    HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_MIDDLE,
    /**
     * Heat switches on below setpoint minus hysteresis; cooling switches on
     * above setpoint plus hysteresis.
     */
    HVAC_CONTROLLER_ALGORITHM_ON_OFF_SETPOINT_AT_MOST,
};

/** @brief Temperature sensor used for the primary control loop. */
enum hvac_controller_temperature_source {
    HVAC_CONTROLLER_TEMPERATURE_SOURCE_ROOM,      /**< Use the main temperature reading. */
    HVAC_CONTROLLER_TEMPERATURE_SOURCE_AUXILIARY, /**< Use the auxiliary temperature reading. */
};

/** Capability bit for heating mode in supported_modes. */
#define HVAC_CONTROLLER_MODE_CAPABILITY_HEAT (1U << 0)

/** Capability bit for cooling mode in supported_modes. */
#define HVAC_CONTROLLER_MODE_CAPABILITY_COOL (1U << 1)

/** Capability bits for a controller supporting both heating and cooling. */
#define HVAC_CONTROLLER_MODE_CAPABILITY_HEAT_COOL \
    (HVAC_CONTROLLER_MODE_CAPABILITY_HEAT | HVAC_CONTROLLER_MODE_CAPABILITY_COOL)

/**
 * @brief Hardware callbacks required by the controller.
 *
 * Temperature callbacks return 0 on success and a non-zero error code on
 * failure. Only the callbacks required by the selected options need to be
 * provided. The controller reads its monotonic clock internally.
 */
struct hvac_controller_hal {
    void *context; /**< Context passed to each callback. */

    /**
     * @brief Read the main room temperature.
     *
     * @param context Callback context.
     * @param temperature_c Output temperature in degrees Celsius.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*read_temperature_c)(void *context, float *temperature_c);

    /**
     * @brief Read the auxiliary temperature.
     *
     * Required when the auxiliary sensor is the control source or auxiliary
     * minimum/maximum limits are enabled.
     *
     * @param context Callback context.
     * @param temperature_c Output temperature in degrees Celsius.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*read_aux_temperature_c)(void *context, float *temperature_c);

    /**
     * @brief Apply an output state.
     *
     * The implementation must select exactly one output or turn all outputs
     * off. Return 0 on success, or a non-zero error code on failure.
     *
     * @param context Callback context.
     * @param output Output state requested by the controller.
     * @return 0 on success, or a non-zero error code on failure.
     */
    int (*set_output)(void *context, enum hvac_controller_output output);
};

/**
 * @brief Protocol-neutral runtime settings for the HVAC controller.
 *
 * Channel adapters translate protocol-specific configuration into these
 * options. Temperature values are in degrees Celsius and durations are in
 * milliseconds. A zero hysteresis selects
 * HVAC_CONTROLLER_DEFAULT_HYSTERESIS_C. When both setpoint bounds are zero,
 * the controller uses HVAC_CONTROLLER_MIN_SETPOINT_C and
 * HVAC_CONTROLLER_MAX_SETPOINT_C.
 */
struct hvac_controller_options {
    unsigned int supported_modes; /**< HVAC_CONTROLLER_MODE_CAPABILITY_* bitmask; 0 allows all modes. */
    /** Algorithm used for heating and cooling control; PID is not supported. */
    enum hvac_controller_algorithm algorithm;
    /** Sensor used for the primary control loop. */
    enum hvac_controller_temperature_source temperature_source;
    float hysteresis_c; /**< Control hysteresis in degrees Celsius; 0 selects the default. */
    float min_setpoint_c; /**< Lowest accepted setpoint; both bounds 0 select the controller-wide range. */
    float max_setpoint_c; /**< Highest accepted setpoint; both bounds 0 select the controller-wide range. */
    float aux_hysteresis_c; /**< Auxiliary control hysteresis; 0 uses hysteresis_c. */
    float aux_min_temperature_c; /**< Lowest allowed auxiliary temperature; both bounds 0 select the controller-wide range. */
    float aux_max_temperature_c; /**< Highest allowed auxiliary temperature; both bounds 0 select the controller-wide range. */
    float eco_setpoint_c; /**< Eco preset temperature, used when eco_setpoint_enabled is true. */
    float comfort_setpoint_c; /**< Comfort preset temperature, used when comfort_setpoint_enabled is true. */
    float boost_setpoint_c; /**< Boost preset temperature, used when boost_setpoint_enabled is true. */
    float below_alarm_c; /**< Main-sensor threshold below which below_alarm_active is set. */
    float above_alarm_c; /**< Main-sensor threshold above which above_alarm_active is set. */
    float min_heat_cool_offset_c; /**< Minimum cooling-minus-heating setpoint difference. */
    float max_heat_cool_offset_c; /**< Maximum cooling-minus-heating setpoint difference; both offsets 0 select the full setpoint span. */
    uint32_t min_on_time_ms; /**< Minimum time an active output remains on; maximum 600000 ms. */
    uint32_t min_off_time_ms; /**< Minimum time outputs remain off before switching on; maximum 600000 ms. */
    enum hvac_controller_output output_on_error; /**< Output selected after a required sensor read fails; defaults to OFF. */
    bool freeze_protection_enabled; /**< Enable room-temperature freeze protection in heating-capable modes. */
    float freeze_protection_c; /**< Freeze-protection setpoint in degrees Celsius. */
    bool heat_protection_enabled; /**< Enable high-temperature protection using the main sensor. */
    float heat_protection_c; /**< High-temperature protection threshold in degrees Celsius. */
    bool eco_setpoint_enabled; /**< Mark the eco preset as configured. */
    bool comfort_setpoint_enabled; /**< Mark the comfort preset as configured. */
    bool boost_setpoint_enabled; /**< Mark the boost preset as configured. */
    bool below_alarm_enabled; /**< Enable the below_alarm_active status flag. */
    bool above_alarm_enabled; /**< Enable the above_alarm_active status flag. */
    bool aux_min_max_enabled; /**< Enforce auxiliary limits as output safeguards. */
    float aux_min_setpoint_c; /**< Auxiliary lower safeguard threshold in degrees Celsius. */
    float aux_max_setpoint_c; /**< Auxiliary upper safeguard threshold in degrees Celsius. */
};

/** @brief Initial operating state and controller options. */
struct hvac_controller_config {
    enum hvac_controller_mode mode; /**< Initial operating mode. */
    float heating_setpoint_c; /**< Initial heating setpoint in degrees Celsius. */
    float cooling_setpoint_c; /**< Initial cooling setpoint in degrees Celsius. */
    struct hvac_controller_options options; /**< Controller options. */
};

/**
 * @brief HVAC controller instance and its current status.
 *
 * Initialize instances with hvac_controller_init() before calling other
 * controller functions. Status fields are updated by controller operations.
 */
struct hvac_controller {
    struct hvac_controller_hal hal; /**< Hardware callbacks. */
    enum hvac_controller_mode mode; /**< Current operating mode. */
    enum hvac_controller_output output; /**< Last successfully applied output state. */
    float heating_setpoint_c; /**< Current heating setpoint in degrees Celsius. */
    float cooling_setpoint_c; /**< Current cooling setpoint in degrees Celsius. */
    struct hvac_controller_options options; /**< Active controller options. */
    uint64_t output_changed_at_ms; /**< Monotonic time of the last successful output change. */
    bool protection_active; /**< True when freeze or heat protection overrides normal control. */
    bool forced_off_by_sensor; /**< True when an auxiliary limit forces an active output off. */
    bool below_alarm_active; /**< Current below-alarm state; evaluated against the main sensor. */
    bool above_alarm_active; /**< Current above-alarm state; evaluated against the main sensor. */
    bool output_state_known; /**< True after the hardware output has been applied successfully. */
};

/**
 * @brief Initialize the HVAC controller and turn its output off.
 *
 * Zero-valued setpoint bounds and hysteresis select the documented defaults.
 *
 * @param controller Controller instance to initialize.
 * @param hal Hardware callbacks; set_output must be provided.
 * @param config Initial mode, setpoints, and options.
 * @return 0 on success, a hardware callback error if turning outputs off fails,
 *         or -1 if an argument or option is invalid.
 */
int hvac_controller_init(struct hvac_controller *controller, const struct hvac_controller_hal *hal,
                         const struct hvac_controller_config *config);

/**
 * @brief Change the active operating mode.
 *
 * @param controller Initialized controller instance.
 * @param mode Requested mode; it must be enabled in supported_modes.
 * @return 0 on success, or -1 if the controller or mode is invalid.
 */
int hvac_controller_set_mode(struct hvac_controller *controller, enum hvac_controller_mode mode);

/**
 * @brief Set heating and cooling setpoints together.
 *
 * Both values must be within the configured setpoint range. In heat/cool mode,
 * their difference must also satisfy the configured offset limits.
 *
 * @param controller Initialized controller instance.
 * @param heating_setpoint_c Heating setpoint in degrees Celsius.
 * @param cooling_setpoint_c Cooling setpoint in degrees Celsius.
 * @return 0 on success, or -1 if the controller or either setpoint is invalid.
 */
int hvac_controller_set_setpoints(struct hvac_controller *controller, float heating_setpoint_c,
                                  float cooling_setpoint_c);

/**
 * @brief Set the heating setpoint.
 *
 * @param controller Initialized controller instance.
 * @param setpoint_c Heating setpoint in degrees Celsius.
 * @return 0 on success, or -1 if the controller or setpoint is invalid.
 */
int hvac_controller_set_heating_setpoint(struct hvac_controller *controller, float setpoint_c);

/**
 * @brief Set the cooling setpoint.
 *
 * @param controller Initialized controller instance.
 * @param setpoint_c Cooling setpoint in degrees Celsius.
 * @return 0 on success, or -1 if the controller or setpoint is invalid.
 */
int hvac_controller_set_cooling_setpoint(struct hvac_controller *controller, float setpoint_c);

/**
 * @brief Update the control hysteresis.
 *
 * @param controller Initialized controller instance.
 * @param hysteresis_c Hysteresis in degrees Celsius; must be greater than 0 and
 *                     no greater than 20.
 * @return 0 on success, or -1 if the controller or value is invalid.
 */
int hvac_controller_set_hysteresis(struct hvac_controller *controller, float hysteresis_c);

/**
 * @brief Replace the active controller options.
 *
 * The current mode and setpoints must remain valid under the new options.
 * Zero-valued setpoint bounds and hysteresis select the documented defaults.
 *
 * @param controller Initialized controller instance.
 * @param options New options to validate and apply.
 * @return 0 on success, or -1 if the controller or options are invalid.
 */
int hvac_controller_set_options(struct hvac_controller *controller,
                                const struct hvac_controller_options *options);

/**
 * @brief Read configured sensors and update the output.
 *
 * Required sensors are selected by the active options. Sensor read failures
 * apply output_on_error.
 *
 * @param controller Initialized controller instance.
 * @return 0 on success, the sensor or output callback error on failure, or -1
 *         if controller is NULL.
 */
int hvac_controller_update(struct hvac_controller *controller);

/**
 * @brief Update the controller using a main room-temperature reading.
 *
 * Use this convenience function only when auxiliary control and auxiliary
 * limits are disabled.
 *
 * @param controller Initialized controller instance.
 * @param temperature_c Main room temperature in degrees Celsius.
 * @return 0 on success, a hardware output callback error on failure, -1 if the
 *         controller is NULL, or -2 if a required temperature is invalid.
 */
int hvac_controller_update_with_temperature(struct hvac_controller *controller, float temperature_c);

/**
 * @brief Update the controller using explicit room and auxiliary readings.
 *
 * Pass NAN for a sensor reading when it is not required by the active options.
 *
 * @param controller Initialized controller instance.
 * @param room_temperature_c Main room temperature in degrees Celsius.
 * @param auxiliary_temperature_c Auxiliary temperature in degrees Celsius.
 * @return 0 on success, a hardware output callback error on failure, -1 if the
 *         controller is NULL, or -2 if a required temperature is invalid.
 */
int hvac_controller_update_with_temperatures(struct hvac_controller *controller,
                                             float room_temperature_c,
                                             float auxiliary_temperature_c);

/**
 * @brief Check whether the heating output is active.
 *
 * @param controller Controller instance.
 * @return true if heating is active; otherwise false.
 */
bool hvac_controller_is_heating(const struct hvac_controller *controller);

/**
 * @brief Check whether the cooling output is active.
 *
 * @param controller Controller instance.
 * @return true if cooling is active; otherwise false.
 */
bool hvac_controller_is_cooling(const struct hvac_controller *controller);

#ifdef __cplusplus
}
#endif

#endif /* SUPLA_HVAC_CONTROLLER_H_ */
