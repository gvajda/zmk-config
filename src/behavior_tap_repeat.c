/*
 * Key press that repeats only after a tap.
 *
 * SPDX-License-Identifier: MIT
 */

#define DT_DRV_COMPAT zmk_behavior_tap_repeat

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <drivers/behavior.h>

#include <zmk/behavior.h>
#include <zmk/event_manager.h>
#include <zmk/events/keycode_state_changed.h>
#include <zmk/matrix.h>

LOG_MODULE_DECLARE(zmk, CONFIG_ZMK_LOG_LEVEL);

struct tap_repeat_config {
    uint32_t repeat_ms;
    uint32_t release_after_ms;
};

struct tap_repeat_key {
    struct k_work_delayable release_work;
    uint32_t encoded;
    bool down;
};

static struct tap_repeat_key keys[ZMK_KEYMAP_LEN];

static struct {
    uint32_t position;
    uint32_t encoded;
    int64_t timestamp;
} last_press = {.position = UINT32_MAX};

#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)

static const struct behavior_parameter_value_metadata param_values[] = {
    {
        .display_name = "Key",
        .type = BEHAVIOR_PARAMETER_VALUE_TYPE_HID_USAGE,
    },
};

static const struct behavior_parameter_metadata_set param_metadata_set[] = {{
    .param1_values = param_values,
    .param1_values_len = ARRAY_SIZE(param_values),
}};

static const struct behavior_parameter_metadata metadata = {
    .sets_len = ARRAY_SIZE(param_metadata_set),
    .sets = param_metadata_set,
};

#endif

static int release_key(struct tap_repeat_key *key, int64_t timestamp) {
    if (!key->down) {
        return 0;
    }
    key->down = false;
    return raise_zmk_keycode_state_changed_from_encoded(key->encoded, false, timestamp);
}

static void release_work_handler(struct k_work *work) {
    struct k_work_delayable *dwork = k_work_delayable_from_work(work);
    release_key(CONTAINER_OF(dwork, struct tap_repeat_key, release_work), k_uptime_get());
}

static int on_tap_repeat_pressed(struct zmk_behavior_binding *binding,
                                 struct zmk_behavior_binding_event event) {
    const struct tap_repeat_config *cfg = zmk_behavior_get_binding(binding->behavior_dev)->config;

    if (event.position >= ZMK_KEYMAP_LEN) {
        return -EINVAL;
    }

    struct tap_repeat_key *key = &keys[event.position];
    bool repeat = last_press.position == event.position && last_press.encoded == binding->param1 &&
                  event.timestamp - last_press.timestamp < cfg->repeat_ms;

    last_press.position = event.position;
    last_press.encoded = binding->param1;
    last_press.timestamp = event.timestamp;

    LOG_DBG("position %d keycode 0x%02X repeat %d", event.position, binding->param1, repeat);
    key->encoded = binding->param1;
    key->down = true;
    if (!repeat) {
        k_work_schedule(&key->release_work, K_MSEC(cfg->release_after_ms));
    }
    return raise_zmk_keycode_state_changed_from_encoded(binding->param1, true, event.timestamp);
}

static int on_tap_repeat_released(struct zmk_behavior_binding *binding,
                                  struct zmk_behavior_binding_event event) {
    if (event.position >= ZMK_KEYMAP_LEN) {
        return -EINVAL;
    }

    struct tap_repeat_key *key = &keys[event.position];
    k_work_cancel_delayable(&key->release_work);
    return release_key(key, event.timestamp);
}

static int tap_repeat_init(const struct device *dev) {
    static bool ready;
    if (!ready) {
        for (int i = 0; i < ARRAY_SIZE(keys); i++) {
            k_work_init_delayable(&keys[i].release_work, release_work_handler);
        }
        ready = true;
    }
    return 0;
}

static const struct behavior_driver_api tap_repeat_driver_api = {
    .binding_pressed = on_tap_repeat_pressed,
    .binding_released = on_tap_repeat_released,
#if IS_ENABLED(CONFIG_ZMK_BEHAVIOR_METADATA)
    .parameter_metadata = &metadata,
#endif
};

#define TAP_REPEAT_INST(n)                                                                         \
    static const struct tap_repeat_config tap_repeat_config_##n = {                                \
        .repeat_ms = DT_INST_PROP(n, repeat_ms),                                                   \
        .release_after_ms = DT_INST_PROP(n, release_after_ms),                                     \
    };                                                                                             \
    BEHAVIOR_DT_INST_DEFINE(n, tap_repeat_init, NULL, NULL, &tap_repeat_config_##n, POST_KERNEL,   \
                            CONFIG_KERNEL_INIT_PRIORITY_DEFAULT, &tap_repeat_driver_api);

DT_INST_FOREACH_STATUS_OKAY(TAP_REPEAT_INST)
