/**
 * @brief Board input sampling and typed event dispatch
 * @note  All hardware reads and consumer callbacks run in _board_input_task.
 */

#include <stdbool.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#if CONFIG_MAIN_PROJECT_TASK_AFFINITY_CPU0 || \
    CONFIG_MAIN_PROJECT_TASK_AFFINITY_CPU1
    #include "freertos/idf_additions.h"
#endif
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_err.h"

#include "board_init.h"
#include "board_input_common.h"
#include "board_key.h"
#include "bsp_hal.h"

#define DBG_TAG "board_input"
#include "mt_log.h"

#define BOARD_INPUT_POLL_MS               (20U)
#define BOARD_INPUT_ERROR_BACKOFF_MS      (1000U)
#define BOARD_INPUT_ERROR_LOG_MS          (10000U)
#define BOARD_INPUT_TASK_STACK_SIZE       (3072U)
#define BOARD_INPUT_TASK_PRIORITY         (5U)
#define BOARD_INPUT_STOP_TIMEOUT_MS       (200U)

typedef struct board_input_poll_state
{
    TickType_t next_power_sample;
    TickType_t last_error_log;
    bool error_was_logged;
    bool power_sample_failed;
} board_input_poll_state_t;

static bool s_pins_owned;
#ifdef CONFIG_IDF_TARGET_ESP32S31
    static TaskHandle_t s_key_isr_task;
#endif
static TaskHandle_t s_input_task = NULL;
static SemaphoreHandle_t s_task_stopped = NULL;
static SemaphoreHandle_t s_task_paused = NULL;
static SemaphoreHandle_t s_task_resumed = NULL;
static atomic_bool s_stop_requested;
static atomic_bool s_pause_requested;
static atomic_uint s_pause_generation;
static atomic_uint s_pause_request_generation;
static atomic_uint s_paused_generation;
static atomic_uint s_resumed_generation;
static bool s_initialized = false;
static bool s_quiesced = false;
static bool s_resume_pending = false;
static unsigned s_quiesced_generation = 0;

static bsp_input_cb_t s_input_cb = NULL;
static void *s_input_user_data = NULL;
/* Protected by s_handler_lock. Ownership lasts through the CLICK after UP,
 * and never survives unregistration, even for an identical callback. */
static bool s_handler_received_down[BSP_KEY_COUNT];
static uint32_t s_callbacks_active = 0;
static portMUX_TYPE s_handler_lock = portMUX_INITIALIZER_UNLOCKED;

static board_key_state_t s_home_state;
static board_key_state_t s_power_state;

static unsigned _board_input_next_pause_generation(void)
{
    unsigned generation = atomic_fetch_add(&s_pause_generation, 1U) + 1U;
    if (generation == 0)
    {
        generation = atomic_fetch_add(&s_pause_generation, 1U) + 1U;
    }
    return generation;
}

static bool _board_input_wait_for_generation(SemaphoreHandle_t semaphore,
        atomic_uint *ack_generation,
        unsigned expected_generation,
        uint32_t timeout_ms)
{
    bool acknowledged = false;
    TickType_t timeout_ticks = pdMS_TO_TICKS(timeout_ms);
    if (timeout_ticks == 0)
    {
        timeout_ticks = 1;
    }
    const TickType_t started_at = xTaskGetTickCount();

    while (!acknowledged)
    {
        const TickType_t elapsed = xTaskGetTickCount() - started_at;
        if (elapsed >= timeout_ticks)
        {
            break;
        }

        const TickType_t remaining = timeout_ticks - elapsed;
        if (xSemaphoreTake(semaphore, remaining) != pdTRUE)
        {
            break;
        }
        acknowledged = atomic_load(ack_generation) == expected_generation;
    }
    return acknowledged;
}

static void _board_input_notify(bsp_key_t key, bsp_key_event_t event)
{
    bsp_input_cb_t callback = NULL;
    void *user_data = NULL;

    taskENTER_CRITICAL(&s_handler_lock);
    if (event == BSP_KEY_EVENT_DOWN)
    {
        s_handler_received_down[key] = s_input_cb != NULL;
    }
    if (s_handler_received_down[key])
    {
        callback = s_input_cb;
        user_data = s_input_user_data;
    }
    if (callback != NULL)
    {
        s_callbacks_active++;
    }
    taskEXIT_CRITICAL(&s_handler_lock);

    if (callback != NULL)
    {
        callback(key, event, user_data);
        taskENTER_CRITICAL(&s_handler_lock);
        s_callbacks_active--;
        taskEXIT_CRITICAL(&s_handler_lock);
    }
}

static bool _board_input_handle_pause(void)
{
    bool handled = atomic_load(&s_pause_requested);
    if (handled)
    {
        const unsigned generation = atomic_load(&s_pause_request_generation);
        atomic_store(&s_paused_generation, generation);
        (void)xSemaphoreGive(s_task_paused);
        while (atomic_load(&s_pause_requested) &&
                atomic_load(&s_pause_request_generation) == generation &&
                !atomic_load(&s_stop_requested))
        {
            (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        }

        if (!atomic_load(&s_stop_requested))
        {
            memset(&s_home_state, 0, sizeof(s_home_state));
            /* A pause cannot complete a release debounce. Keep the pending
             * UP and require three fresh samples after the sampling gap. */
            if (s_power_state.stable_active && s_power_state.interrupted)
            {
                board_key_interrupt(&s_power_state);
            }
            else
            {
                memset(&s_power_state, 0, sizeof(s_power_state));
            }
            atomic_store(&s_resumed_generation, generation);
            (void)xSemaphoreGive(s_task_resumed);
        }
    }
    return handled;
}

static void _board_input_sample_power(board_input_poll_state_t *poll,
                                      TickType_t now)
{
    if (!poll->power_sample_failed || (int32_t)(now - poll->next_power_sample) >= 0)
    {
        bool power_active = false;
        const esp_err_t result = board_input_read_power(&power_active);
        if (result == ESP_OK)
        {
            board_key_sample(&s_power_state, BSP_KEY_POWER, power_active, now, _board_input_notify);
            if (poll->power_sample_failed)
            {
                LOG_I("power key sampling recovered");
            }
            poll->power_sample_failed = false;
            poll->error_was_logged = false;
        }
        else
        {
            board_key_interrupt(&s_power_state);
            poll->power_sample_failed = true;
            poll->next_power_sample =
                now + pdMS_TO_TICKS(BOARD_INPUT_ERROR_BACKOFF_MS);
            if (!poll->error_was_logged ||
                    (now - poll->last_error_log) >=
                    pdMS_TO_TICKS(BOARD_INPUT_ERROR_LOG_MS))
            {
                LOG_W("power key sample failed, backing off: %s",
                      esp_err_to_name(result));
                poll->last_error_log = now;
                poll->error_was_logged = true;
            }
        }
    }
}

static void _board_input_sample_keys(board_input_poll_state_t *poll)
{
    const TickType_t now = xTaskGetTickCount();
    const bool home_active = gpio_get_level(BOARD_INPUT_HOME_GPIO) == 0;
    board_key_sample(&s_home_state, BSP_KEY_HOME, home_active, now, _board_input_notify);
    _board_input_sample_power(poll, now);
}

#ifdef CONFIG_IDF_TARGET_ESP32S31
static void IRAM_ATTR _board_input_key_isr(void *argument)
{
    const gpio_num_t gpio = (gpio_num_t)(intptr_t)argument;
    BaseType_t wake = pdFALSE;
    gpio_intr_disable(gpio);
    taskENTER_CRITICAL_ISR(&s_handler_lock);
    if (s_key_isr_task)
    {
        vTaskNotifyGiveFromISR(s_key_isr_task, &wake);
    }
    taskEXIT_CRITICAL_ISR(&s_handler_lock);
    if (wake)
    {
        portYIELD_FROM_ISR();
    }
}

static bool _board_input_install_key_irqs(void)
{
    const gpio_num_t pins[] = {BOARD_INPUT_HOME_GPIO, BOARD_POWER_KEY_GPIO};
    for (unsigned i = 0; i < 2; ++i)
    {
        const gpio_num_t pin = pins[i];
        if (gpio_set_intr_type(pin, GPIO_INTR_LOW_LEVEL) != ESP_OK ||
                gpio_isr_handler_add(pin, _board_input_key_isr, (void *)(intptr_t)pin) != ESP_OK)
        {
            if (i)
            {
                gpio_isr_handler_remove(pins[0]);
            }
            LOG_W("key IRQ unavailable, polling");
            return false;
        }
        gpio_intr_disable(pin);
    }
    return true;
}
#endif

static void _board_input_task(void *argument)
{
    (void)argument;
    board_input_poll_state_t poll = {0};

#ifdef CONFIG_IDF_TARGET_ESP32S31
    bool irqs = false;
    bool attempted = false;
#endif

    while (!atomic_load(&s_stop_requested))
    {
        if (_board_input_handle_pause())
        {
            poll = (board_input_poll_state_t)
            {
                0
            };
        }
        else
        {
            _board_input_sample_keys(&poll);
#ifdef CONFIG_IDF_TARGET_ESP32S31
            /* Touch installs the shared GPIO service before the application
             * registers for input. Poll until then, including startup holds. */
            if (!attempted)
            {
                taskENTER_CRITICAL(&s_handler_lock);
                attempted = s_input_cb != NULL;
                taskEXIT_CRITICAL(&s_handler_lock);
                if (attempted)
                {
                    irqs = _board_input_install_key_irqs();
                    taskENTER_CRITICAL(&s_handler_lock);
                    s_key_isr_task = xTaskGetCurrentTaskHandle();
                    taskEXIT_CRITICAL(&s_handler_lock);
                }
            }
            if (irqs &&
                    !s_home_state.candidate_active &&
                    !s_home_state.stable_active &&
                    !s_power_state.candidate_active &&
                    !s_power_state.stable_active &&
                    !poll.power_sample_failed)
            {
                gpio_intr_enable(BOARD_INPUT_HOME_GPIO);
                gpio_intr_enable(BOARD_POWER_KEY_GPIO);
                (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
                gpio_intr_disable(BOARD_INPUT_HOME_GPIO);
                gpio_intr_disable(BOARD_POWER_KEY_GPIO);
            }
            else
#endif
            {
                (void)ulTaskNotifyTake(pdTRUE,
                                       pdMS_TO_TICKS(BOARD_INPUT_POLL_MS));
            }
        }
    }

#ifdef CONFIG_IDF_TARGET_ESP32S31
    taskENTER_CRITICAL(&s_handler_lock);
    s_key_isr_task = NULL;
    taskEXIT_CRITICAL(&s_handler_lock);
    if (irqs)
    {
        gpio_isr_handler_remove(BOARD_INPUT_HOME_GPIO);
        gpio_isr_handler_remove(BOARD_POWER_KEY_GPIO);
    }
#endif
    (void)xSemaphoreGive(s_task_stopped);
    /* The owner joins and deletes the task. A timed-out stop retains a valid handle. */
    vTaskSuspend(NULL);
}

static esp_err_t _board_input_register_handler(bsp_input_cb_t callback,
        void *user_data)
{
    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (callback == NULL)
    {
        return result;
    }

    taskENTER_CRITICAL(&s_handler_lock);
    if (s_input_cb != NULL || s_callbacks_active != 0)
    {
        result = ESP_ERR_INVALID_STATE;
    }
    else
    {
        s_input_cb = callback;
        s_input_user_data = user_data;
        result = ESP_OK;
    }
    taskEXIT_CRITICAL(&s_handler_lock);
    return result;
}

static esp_err_t _board_input_unregister_handler(void)
{
    esp_err_t result = ESP_OK;
    const bool called_from_input_task =
        xTaskGetCurrentTaskHandle() == s_input_task;
    taskENTER_CRITICAL(&s_handler_lock);
    uint32_t callbacks_active = s_callbacks_active;
    if (called_from_input_task && callbacks_active != 0)
    {
        result = ESP_ERR_INVALID_STATE;
    }
    else
    {
        s_input_cb = NULL;
        s_input_user_data = NULL;
        memset(s_handler_received_down, 0, sizeof(s_handler_received_down));
    }
    taskEXIT_CRITICAL(&s_handler_lock);

    if (result != ESP_OK)
    {
        return result;
    }
    while (callbacks_active != 0)
    {
        vTaskDelay(1);
        taskENTER_CRITICAL(&s_handler_lock);
        callbacks_active = s_callbacks_active;
        taskEXIT_CRITICAL(&s_handler_lock);
    }
    return result;
}

static esp_err_t _board_input_prepare_sleep(uint32_t timeout_ms)
{
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (!s_initialized || s_input_task == NULL || timeout_ms == 0 ||
            xTaskGetCurrentTaskHandle() == s_input_task)
    {
        return result;
    }

    result = ESP_OK;
    if (s_quiesced)
    {
        if (!s_resume_pending)
        {
            return result;
        }
        if (atomic_load(&s_resumed_generation) != s_quiesced_generation &&
                !_board_input_wait_for_generation(s_task_resumed,
                        &s_resumed_generation,
                        s_quiesced_generation,
                        timeout_ms))
        {
            return ESP_ERR_TIMEOUT;
        }
        s_quiesced = false;
        s_resume_pending = false;
    }

    (void)xSemaphoreTake(s_task_paused, 0);
    (void)xSemaphoreTake(s_task_resumed, 0);
    const unsigned generation = _board_input_next_pause_generation();
    atomic_store(&s_pause_request_generation, generation);
    atomic_store(&s_pause_requested, true);
    xTaskNotifyGive(s_input_task);
    if (!_board_input_wait_for_generation(s_task_paused,
                                          &s_paused_generation,
                                          generation,
                                          timeout_ms))
    {
        atomic_store(&s_pause_requested, false);
        xTaskNotifyGive(s_input_task);
        return ESP_ERR_TIMEOUT;
    }

    s_quiesced = true;
    s_quiesced_generation = generation;
    return result;
}

static esp_err_t _board_input_complete_sleep(uint32_t timeout_ms)
{
    esp_err_t result = ESP_ERR_INVALID_STATE;
    if (!s_initialized || s_input_task == NULL || timeout_ms == 0 ||
            xTaskGetCurrentTaskHandle() == s_input_task)
    {
        return result;
    }

    result = ESP_OK;
    if (!s_quiesced)
    {
        return result;
    }

    const unsigned generation = s_quiesced_generation;
    if (atomic_load(&s_resumed_generation) == generation)
    {
        s_quiesced = false;
        s_resume_pending = false;
        return result;
    }
    if (!s_resume_pending)
    {
        atomic_store(&s_pause_requested, false);
        s_resume_pending = true;
        xTaskNotifyGive(s_input_task);
    }
    if (!_board_input_wait_for_generation(s_task_resumed,
                                          &s_resumed_generation,
                                          generation,
                                          timeout_ms))
    {
        return ESP_ERR_TIMEOUT;
    }

    s_quiesced = false;
    s_resume_pending = false;
    return result;
}

static const bsp_input_ops_t s_input_ops =
{
    .register_handler = _board_input_register_handler,
    .unregister_handler = _board_input_unregister_handler,
    .prepare_sleep = _board_input_prepare_sleep,
    .complete_sleep = _board_input_complete_sleep,
};

static void _board_input_delete_sync_objects(void)
{
    if (s_task_stopped != NULL)
    {
        vSemaphoreDelete(s_task_stopped);
        s_task_stopped = NULL;
    }
    if (s_task_paused != NULL)
    {
        vSemaphoreDelete(s_task_paused);
        s_task_paused = NULL;
    }
    if (s_task_resumed != NULL)
    {
        vSemaphoreDelete(s_task_resumed);
        s_task_resumed = NULL;
    }
}

static esp_err_t _board_input_create_sync_objects(void)
{
    esp_err_t result = ESP_OK;
    s_task_stopped = xSemaphoreCreateBinary();
    s_task_paused = xSemaphoreCreateBinary();
    s_task_resumed = xSemaphoreCreateBinary();
    if (s_task_stopped == NULL || s_task_paused == NULL ||
            s_task_resumed == NULL)
    {
        _board_input_delete_sync_objects();
        result = ESP_ERR_NO_MEM;
    }
    return result;
}

static void _board_input_prepare_runtime_state(void)
{
    s_input_task = NULL;
    atomic_store(&s_stop_requested, false);
    atomic_store(&s_pause_requested, false);
    atomic_store(&s_pause_generation, 0);
    atomic_store(&s_pause_request_generation, 0);
    atomic_store(&s_paused_generation, 0);
    atomic_store(&s_resumed_generation, 0);
    s_quiesced = false;
    s_resume_pending = false;
    s_quiesced_generation = 0;
    taskENTER_CRITICAL(&s_handler_lock);
    s_callbacks_active = 0;
    taskEXIT_CRITICAL(&s_handler_lock);
    memset(&s_home_state, 0, sizeof(s_home_state));
    memset(&s_power_state, 0, sizeof(s_power_state));
}

static void _board_input_clear_runtime_state(void)
{
    s_input_task = NULL;
    atomic_store(&s_stop_requested, false);
    atomic_store(&s_pause_requested, false);
    atomic_store(&s_pause_generation, 0);
    atomic_store(&s_pause_request_generation, 0);
    atomic_store(&s_paused_generation, 0);
    atomic_store(&s_resumed_generation, 0);
    s_quiesced = false;
    s_resume_pending = false;
    s_quiesced_generation = 0;
    s_initialized = false;
    taskENTER_CRITICAL(&s_handler_lock);
    s_callbacks_active = 0;
    taskEXIT_CRITICAL(&s_handler_lock);
    memset(&s_home_state, 0, sizeof(s_home_state));
    memset(&s_power_state, 0, sizeof(s_power_state));
}

static esp_err_t _board_input_create_task(void)
{
    const BaseType_t task_result = xTaskCreatePinnedToCore(
                                       _board_input_task, "board_input",
                                       BOARD_INPUT_TASK_STACK_SIZE, NULL,
                                       BOARD_INPUT_TASK_PRIORITY,
                                       &s_input_task,
                                       CONFIG_MAIN_PROJECT_TASK_CORE_ID);
    esp_err_t result = ESP_OK;
    if (task_result != pdPASS)
    {
        s_input_task = NULL;
        result = ESP_ERR_NO_MEM;
    }
#if CONFIG_MAIN_PROJECT_TASK_AFFINITY_CPU0 || \
    CONFIG_MAIN_PROJECT_TASK_AFFINITY_CPU1
    if (task_result == pdPASS)
    {
        LOG_I("task affinity name=board_input core=%d",
              (int)xTaskGetCoreID(s_input_task));
    }
#endif
    return result;
}

static esp_err_t _board_input_stop_task(void)
{
    esp_err_t result = ESP_OK;
    if (s_input_task != NULL)
    {
        if (xSemaphoreTake(s_task_stopped, 0) != pdTRUE)
        {
            atomic_store(&s_stop_requested, true);
            atomic_store(&s_pause_requested, false);
            s_quiesced = false;
            xTaskNotifyGive(s_input_task);
            if (xSemaphoreTake(
                        s_task_stopped,
                        pdMS_TO_TICKS(BOARD_INPUT_STOP_TIMEOUT_MS)) != pdTRUE)
            {
                result = ESP_ERR_TIMEOUT;
            }
        }

        if (result == ESP_OK)
        {
            vTaskDelete(s_input_task);
            s_input_task = NULL;
        }
    }
    return result;
}

static esp_err_t _board_input_reset_pins(void)
{
    if (!s_pins_owned)
    {
        return ESP_OK;
    }
    esp_err_t result = gpio_reset_pin(BOARD_INPUT_HOME_GPIO);
#ifdef BOARD_POWER_KEY_GPIO
    if (result == ESP_OK)
    {
        result = gpio_reset_pin(BOARD_POWER_KEY_GPIO);
    }
#endif
    s_pins_owned = result != ESP_OK;
    return result;
}

esp_err_t board_input_start(void)
{
    esp_err_t result = ESP_ERR_INVALID_ARG;
    if (s_initialized)
    {
        return ESP_OK;
    }
    if (s_input_task != NULL || s_task_stopped != NULL ||
            s_task_paused != NULL || s_task_resumed != NULL)
    {
        return ESP_ERR_INVALID_STATE;
    }

    const gpio_config_t home_config =
    {
        .pin_bit_mask = BOARD_INPUT_PIN_MASK,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    result = gpio_config(&home_config);
    if (result != ESP_OK)
    {
        return result;
    }

    s_pins_owned = true;
#ifdef BOARD_POWER_KEY_EXTERNAL_BIAS
    result = gpio_pullup_dis(BOARD_POWER_KEY_GPIO);
#endif
#ifdef BOARD_INPUT_CHECK_STAGE
    if (result == ESP_OK)
    {
        result = BOARD_INPUT_CHECK_STAGE();
    }
#endif
    if (result == ESP_OK)
    {
        result = _board_input_create_sync_objects();
    }
    if (result == ESP_OK)
    {
        _board_input_prepare_runtime_state();
        result = _board_input_create_task();
    }

    if (result == ESP_OK)
    {
        result = bsp_hal_register_input(&s_input_ops);
    }
    if (result != ESP_OK)
    {
        if (s_input_task != NULL)
        {
            (void)board_input_deinit();
        }
        else
        {
            _board_input_delete_sync_objects();
            _board_input_clear_runtime_state();
            (void)_board_input_reset_pins();
        }
    }
    else
    {
        s_initialized = true;
        LOG_I("input task ready");
    }
    return result;
}

esp_err_t board_input_deinit(void)
{
    esp_err_t result = ESP_OK;
    if (s_input_task != NULL && xTaskGetCurrentTaskHandle() == s_input_task)
    {
        return ESP_ERR_INVALID_STATE;
    }

    result = _board_input_unregister_handler();
    if (result != ESP_OK)
    {
        return result;
    }

    result = _board_input_stop_task();
    if (result != ESP_OK)
    {
        return result;
    }

    _board_input_delete_sync_objects();
    result = _board_input_reset_pins();
    _board_input_clear_runtime_state();
    return result;
}
