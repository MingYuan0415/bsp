/* Exercise the actual input task. The test clock advances only when a sample
 * is requested. Synchronization gates hold reads and callbacks across timeouts. */
#include <assert.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <sched.h>
#include "board_init.h"
#include "board_input_common.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const bsp_input_ops_t *s_input;
static pthread_t s_worker;
static _Thread_local bool s_is_worker;
static void (*s_entry)(void *);
static sem_t s_notify, s_sampled, s_paused, s_blocked, s_continue;
static atomic_uint s_ticks, s_reads;
static atomic_bool s_block_read, s_block_resume, s_block_callback;
static bool s_power, s_home, s_fail, s_stale_ack, s_timeout;
static unsigned s_resets, s_sync_objects;
static bsp_key_event_t s_power_events[32], s_home_events[32];
static unsigned s_power_count, s_home_count;

static void _hold(void)
{
    assert(sem_post(&s_blocked) == 0);
    assert(sem_wait(&s_continue) == 0);
}

static void *_run(void *arg)
{
    s_is_worker = true;
    s_entry(arg);
    return NULL;
}

BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name, int stack,
                                   void *arg, int priority, TaskHandle_t *task, int core)
{
    assert(name && stack > 0 && priority > 0 && core == 0);
    s_entry = fn;
    *task = &s_worker;
    assert(pthread_create(&s_worker, NULL, _run, arg) == 0);
    return pdPASS;
}

TaskHandle_t xTaskGetCurrentTaskHandle(void)
{
    return s_is_worker ? &s_worker : NULL;
}

TickType_t xTaskGetTickCount(void)
{
    return atomic_load(&s_ticks);
}

void vTaskDelay(TickType_t ticks)
{
    assert(ticks == 1 && !s_is_worker);
    if (atomic_exchange(&s_block_callback, false))
    {
        assert(sem_post(&s_continue) == 0);
    }
    sched_yield();
}

void vTaskSuspend(TaskHandle_t task)
{
    assert(task == NULL && s_is_worker);
}

void vTaskDelete(TaskHandle_t task)
{
    assert(task == &s_worker && pthread_join(*task, NULL) == 0);
}

void xTaskNotifyGive(TaskHandle_t task)
{
    assert(task == &s_worker && sem_post(&s_notify) == 0);
}

uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks)
{
    assert(clear && s_is_worker);
    if (ticks != portMAX_DELAY)
    {
        assert(ticks == 20 && sem_post(&s_sampled) == 0);
    }
    else
    {
        assert(sem_post(&s_paused) == 0);
    }
    assert(sem_wait(&s_notify) == 0);
    while (sem_trywait(&s_notify) == 0)
    {
    }
    if (ticks == portMAX_DELAY && atomic_exchange(&s_block_resume, false))
    {
        _hold();
    }
    return 1;
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    sem_t *value = malloc(sizeof(*value));
    assert(value && sem_init(value, 0, 0) == 0);
    ++s_sync_objects;
    return value;
}

void vSemaphoreDelete(SemaphoreHandle_t semaphore)
{
    assert(sem_destroy(semaphore) == 0);
    free(semaphore);
    --s_sync_objects;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t semaphore)
{
    assert(sem_post(semaphore) == 0);
    return pdTRUE;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t semaphore, TickType_t ticks)
{
    if (!ticks)
    {
        return sem_trywait(semaphore) == 0;
    }
    if (s_stale_ack)
    {
        s_stale_ack = false;
        return pdTRUE;
    }
    if (s_timeout)
    {
        s_timeout = false;
        return 0;
    }
    return sem_wait(semaphore) == 0;
}

esp_err_t board_init_stage_gate(board_init_stage_t stage)
{
    assert(stage == BOARD_INIT_STAGE_INPUT_TASK);
    return ESP_OK;
}

esp_err_t bsp_hal_register_input(const bsp_input_ops_t *ops)
{
    s_input = ops;
    return ESP_OK;
}

const char *esp_err_to_name(esp_err_t error)
{
    assert(error == ESP_FAIL);
    return "failure";
}

int gpio_config(const gpio_config_t *config)
{
    assert(config->pin_bit_mask == BOARD_INPUT_PIN_MASK);
    return ESP_OK;
}

int gpio_reset_pin(gpio_num_t pin)
{
    assert(pin == BOARD_INPUT_HOME_GPIO || pin == BOARD_POWER_KEY_GPIO);
    ++s_resets;
    return ESP_OK;
}

int gpio_pullup_dis(gpio_num_t pin)
{
    assert(pin == BOARD_POWER_KEY_GPIO);
    return ESP_OK;
}

int gpio_get_level(gpio_num_t pin)
{
    assert(pin == BOARD_INPUT_HOME_GPIO);
    return !s_home;
}

esp_err_t board_input_read_power(bool *active)
{
    ++s_reads;
    if (atomic_exchange(&s_block_read, false))
    {
        _hold();
    }
    *active = s_power;
    return s_fail ? ESP_FAIL : ESP_OK;
}

static void _event(bsp_key_t key, bsp_key_event_t event, void *user)
{
    assert(user == &s_worker && s_is_worker);
    if (s_block_callback)
    {
        assert(s_input->unregister_handler() == ESP_ERR_INVALID_STATE);
        assert(board_input_deinit() == ESP_ERR_INVALID_STATE);
        _hold();
    }
    if (key == BSP_KEY_POWER)
    {
        s_power_events[s_power_count++] = event;
    }
    else
    {
        s_home_events[s_home_count++] = event;
    }
}

static void _step(unsigned ticks)
{
    s_ticks += ticks;
    xTaskNotifyGive(&s_worker);
    assert(sem_wait(&s_sampled) == 0);
}

static void _samples(unsigned count)
{
    while (count--)
    {
        _step(20);
    }
}

static void _test_interruption(void)
{
    s_power = true;
    _samples(3);
    assert(s_power_count == 1 && s_power_events[0] == BSP_KEY_EVENT_DOWN);
    s_fail = true;
    _step(20);
    unsigned reads = s_reads;
    s_power = false;
    s_home = true;
    _samples(3);
    s_home = false;
    _samples(3);
    assert(s_home_count == 3 && s_home_events[2] == BSP_KEY_EVENT_CLICK);
    _step(879);
    assert(s_reads == reads && s_power_count == 1);
    s_fail = false;
    _step(1);
    _step(20);
    assert(s_reads == reads + 2 && s_power_count == 1);
    _step(20);
    assert(s_power_count == 2 && s_power_events[1] == BSP_KEY_EVENT_UP);

    /* A gap before DOWN cancels the candidate even if still held. */
    s_power = true;
    _samples(2);
    s_fail = true;
    _step(20);
    s_fail = false;
    _step(1000);
    _samples(60);
    s_power = false;
    _samples(3);
    assert(s_power_count == 2);
    s_power = true;
    _samples(3);
    s_fail = true;
    _step(20);
    _step(1000);
    s_fail = false;
    _step(1000);
    _samples(60);
    s_power = false;
    _samples(3);
    assert(s_power_count == 4 && s_power_events[3] == BSP_KEY_EVENT_UP);

    /* The first release sample falls exactly on the long-press boundary. */
    s_power = true;
    _samples(3);
    s_power = false;
    _step(1000);
    _samples(2);
    assert(s_power_count == 7 && s_power_events[6] == BSP_KEY_EVENT_CLICK);
}

static void _test_sleep_during_interruption(void)
{
    for (unsigned scenario = 0; scenario < 3; ++scenario)
    {
        const unsigned before = s_power_count;
        s_power = true;
        _samples(3);
        assert(s_power_count == before + 1 && s_power_events[before] == BSP_KEY_EVENT_DOWN);
        s_fail = true;
        _step(20);
        assert(s_input->prepare_sleep(500) == ESP_OK);
        assert(sem_wait(&s_paused) == 0);
        s_power = false;
        s_fail = false;
        assert(s_input->complete_sleep(500) == ESP_OK);
        assert(sem_wait(&s_sampled) == 0);
        if (scenario == 1)
        {
            /* One inactive sample on resume must not rearm a held key. */
            s_power = true;
            _samples(60);
            s_power = false;
            _step(20);
        }
        else if (scenario == 2)
        {
            /* Two releases before a second pause must not count afterwards. */
            _step(20);
            assert(s_input->prepare_sleep(500) == ESP_OK);
            assert(sem_wait(&s_paused) == 0);
            assert(s_input->complete_sleep(500) == ESP_OK);
            assert(sem_wait(&s_sampled) == 0);
        }
        _step(20);
        assert(s_power_count == before + 1);
        _step(20);
        assert(s_power_count == before + 2 && s_power_events[before + 1] == BSP_KEY_EVENT_UP);
    }
}

static void _test_handler_lifetime(void)
{
    const unsigned home = s_home_count;
    const unsigned power = s_power_count;
    assert(s_input->unregister_handler() == ESP_OK);
    s_power = s_home = true;
    _samples(3);
    assert(s_input->register_handler(_event, &s_worker) == ESP_OK);
    s_power = s_home = false;
    _samples(3);
    assert(s_power_count == power && s_home_count == home);

    s_home = s_power = true;
    _samples(3);
    assert(s_power_count == power + 1 && s_home_count == home + 1);
    s_fail = true;
    _step(20);
    /* Even the same callback and context constitute a new registration. */
    assert(s_input->unregister_handler() == ESP_OK);
    assert(s_input->register_handler(_event, &s_worker) == ESP_OK);
    s_fail = false;
    _samples(60);
    s_power = s_home = false;
    _samples(3);
    assert(s_power_count == power + 1 && s_home_count == home + 1);
    s_power = s_home = true;
    _samples(3);
    s_power = s_home = false;
    _samples(3);
    assert(s_power_count == power + 4 && s_power_events[power + 3] == BSP_KEY_EVENT_CLICK);
    assert(s_home_count == home + 4 && s_home_events[home + 3] == BSP_KEY_EVENT_CLICK);
}

static void _test_handshakes(void)
{
    s_fail = true;
    _step(20);
    s_fail = false;
    const unsigned before = s_reads;
    for (unsigned i = 0; i < 1000; ++i)
    {
        assert(s_input->prepare_sleep(500) == ESP_OK);
        assert(s_input->prepare_sleep(500) == ESP_OK);
        assert(sem_wait(&s_paused) == 0);
        assert(s_input->complete_sleep(500) == ESP_OK);
        assert(sem_wait(&s_sampled) == 0);
    }
    assert(s_reads == before + 1000);
    s_block_read = true;
    xTaskNotifyGive(&s_worker);
    assert(sem_wait(&s_blocked) == 0);
    s_stale_ack = s_timeout = true;
    assert(s_input->prepare_sleep(50) == ESP_ERR_TIMEOUT && !s_timeout);
    sem_post(&s_continue);
    /* The blocked sample completes, then the queued cancel wakes it once. */
    assert(sem_wait(&s_sampled) == 0 && sem_wait(&s_sampled) == 0);
    assert(s_input->prepare_sleep(500) == ESP_OK);
    assert(sem_wait(&s_paused) == 0);
    s_block_resume = true;
    s_timeout = true;
    assert(s_input->complete_sleep(50) == ESP_ERR_TIMEOUT);
    assert(sem_wait(&s_blocked) == 0);
    sem_post(&s_continue);
    assert(s_input->complete_sleep(500) == ESP_OK);
    assert(sem_wait(&s_sampled) == 0);
}

int main(void)
{
    sem_t *gates[] = {&s_sampled, &s_notify, &s_blocked, &s_continue, &s_paused};
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i)
    {
        assert(sem_init(gates[i], 0, 0) == 0);
    }
    s_ticks = UINT32_MAX - 150U;
    assert(board_input_start() == ESP_OK);
    assert(sem_wait(&s_sampled) == 0);
    assert(s_input->register_handler(_event, &s_worker) == ESP_OK);
    _test_interruption();
    _test_sleep_during_interruption();
    _test_handler_lifetime();
    _test_handshakes();
    const unsigned before = s_power_count;
    s_power = true;
    _samples(2);
    s_block_callback = true;
    xTaskNotifyGive(&s_worker);
    assert(sem_wait(&s_blocked) == 0);
    assert(s_input->unregister_handler() == ESP_OK && !s_block_callback);
    assert(sem_wait(&s_sampled) == 0);
    s_power = false;
    _samples(3);
    assert(s_power_count == before + 1);
    s_block_read = true;
    xTaskNotifyGive(&s_worker);
    assert(sem_wait(&s_blocked) == 0);
    s_timeout = true;
    assert(board_input_deinit() == ESP_ERR_TIMEOUT && !s_resets && s_sync_objects == 3);
    sem_post(&s_continue);
    assert(board_input_deinit() == ESP_OK && s_resets == 2 && !s_sync_objects);
    for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i)
    {
        assert(sem_destroy(gates[i]) == 0);
    }
    return 0;
}
