#include "board_media.h"
#include "freertos/idf_additions.h"
#include "freertos/semphr.h"
#include "nvs.h"

#include <assert.h>
#include <string.h>

static struct
{
    esp_err_t open_err;
    esp_err_t get_err;
    esp_err_t set_err;
    esp_err_t commit_err;
    uint8_t stored;
    uint8_t written;
    int creates;
    int gives;
    int takes;
    int task_deletes;
    int sem_deletes;
    int suspends;
    int open_calls;
    int close_calls;
    int get_calls;
    int set_calls;
    int commit_calls;
    int in_worker;
    int worker_finished;
    int given;
    int handle_open;
    bool fail_semaphore;
    bool create_fail;
    nvs_open_mode_t last_mode;
} s_guard;

static void _reset_case(void)
{
    memset(&s_guard, 0, sizeof(s_guard));
}

static void _check_clean(void)
{
    assert(s_guard.in_worker == 0);
    assert(s_guard.handle_open == 0);
    assert(s_guard.close_calls == (s_guard.open_err == ESP_OK ? s_guard.open_calls : 0));
}

SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    return s_guard.fail_semaphore ? NULL : &s_guard.given;
}

BaseType_t xSemaphoreTake(SemaphoreHandle_t sem, TickType_t ticks)
{
    assert(sem != NULL);
    assert(ticks == portMAX_DELAY);
    assert(!s_guard.in_worker);
    assert(s_guard.worker_finished);
    assert(s_guard.given == 1);
    s_guard.takes++;
    return pdTRUE;
}

BaseType_t xSemaphoreGive(SemaphoreHandle_t sem)
{
    assert(sem != NULL);
    assert(s_guard.in_worker);
    s_guard.given = 1;
    s_guard.gives++;
    return pdTRUE;
}

void vSemaphoreDelete(SemaphoreHandle_t sem)
{
    assert(sem != NULL);
    s_guard.sem_deletes++;
}

BaseType_t xTaskCreatePinnedToCoreWithCaps(TaskFunction_t fn, const char *name,
        uint32_t stack_bytes, void *arg, uint32_t priority, TaskHandle_t *handle,
        BaseType_t core_id, uint32_t caps)
{
    assert(fn != NULL);
    assert(name != NULL);
    assert(stack_bytes > 0);
    assert(priority > 0);
    assert(handle != NULL);
    assert(core_id == 0);
    assert(caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    s_guard.creates++;
    if (s_guard.create_fail)
    {
        return pdFAIL;
    }
    s_guard.in_worker = 1;
    fn(arg);
    s_guard.in_worker = 0;
    s_guard.worker_finished = 1;
    *handle = (TaskHandle_t)&s_guard.creates;
    return pdPASS;
}

void vTaskDeleteWithCaps(TaskHandle_t handle)
{
    assert(handle != NULL);
    assert(s_guard.worker_finished);
    s_guard.task_deletes++;
}

void vTaskSuspend(TaskHandle_t handle)
{
    assert(handle == NULL);
    assert(s_guard.in_worker);
    assert(s_guard.given == 1);
    s_guard.suspends++;
}

esp_err_t nvs_open(const char *name, nvs_open_mode_t mode, nvs_handle_t *handle)
{
    assert(s_guard.in_worker);
    assert(strcmp(name, "mt_media") == 0);
    s_guard.open_calls++;
    s_guard.last_mode = mode;
    if (s_guard.open_err != ESP_OK)
    {
        return s_guard.open_err;
    }
    *handle = 7;
    s_guard.handle_open = 1;
    return ESP_OK;
}

void nvs_close(nvs_handle_t handle)
{
    assert(s_guard.in_worker);
    assert(handle == 7);
    assert(s_guard.handle_open == 1);
    s_guard.handle_open = 0;
    s_guard.close_calls++;
}

esp_err_t nvs_get_u8(nvs_handle_t handle, const char *key, uint8_t *out)
{
    assert(s_guard.in_worker);
    assert(handle == 7 && s_guard.handle_open);
    assert(strcmp(key, "initializing") == 0);
    s_guard.get_calls++;
    if (s_guard.get_err != ESP_OK)
    {
        return s_guard.get_err;
    }
    *out = s_guard.stored;
    return ESP_OK;
}

esp_err_t nvs_set_u8(nvs_handle_t handle, const char *key, uint8_t value)
{
    assert(s_guard.in_worker);
    assert(handle == 7 && s_guard.handle_open);
    assert(strcmp(key, "initializing") == 0);
    s_guard.set_calls++;
    if (s_guard.set_err != ESP_OK)
    {
        return s_guard.set_err;
    }
    s_guard.written = value;
    return ESP_OK;
}

esp_err_t nvs_commit(nvs_handle_t handle)
{
    assert(s_guard.in_worker);
    assert(handle == 7 && s_guard.handle_open);
    s_guard.commit_calls++;
    return s_guard.commit_err;
}

static void _check_ran_once(nvs_open_mode_t mode)
{
    assert(s_guard.creates == 1);
    assert(s_guard.gives == 1);
    assert(s_guard.takes == 1);
    assert(s_guard.suspends == 1);
    assert(s_guard.open_calls == 1);
    assert(s_guard.last_mode == mode);
    assert(s_guard.task_deletes == 1 && s_guard.sem_deletes == 1);
    _check_clean();
}

int main(void)
{
    _reset_case();
    s_guard.fail_semaphore = true;
    assert(board_nand_check_pending() == ESP_ERR_NO_MEM);
    assert(board_nand_set_pending(true) == ESP_ERR_NO_MEM);
    assert(!s_guard.creates && !s_guard.open_calls && !s_guard.sem_deletes);
    _check_clean();

    _reset_case();
    s_guard.open_err = ESP_ERR_NVS_NOT_FOUND;
    assert(board_nand_check_pending() == ESP_OK);
    assert(s_guard.get_calls == 0);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.get_err = ESP_ERR_NVS_NOT_FOUND;
    assert(board_nand_check_pending() == ESP_OK);
    assert(s_guard.get_calls == 1 && s_guard.set_calls == 0);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    assert(board_nand_check_pending() == ESP_OK);
    assert(s_guard.get_calls == 1);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.stored = 1;
    assert(board_nand_check_pending() == ESP_ERR_NOT_FOUND);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.stored = 0xFF;
    assert(board_nand_check_pending() == ESP_ERR_NOT_FOUND);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.open_err = ESP_FAIL;
    assert(board_nand_check_pending() == ESP_FAIL);
    assert(s_guard.get_calls == 0);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.get_err = ESP_FAIL;
    assert(board_nand_check_pending() == ESP_FAIL);
    _check_ran_once(NVS_READONLY);

    _reset_case();
    s_guard.create_fail = true;
    assert(board_nand_check_pending() == ESP_ERR_NO_MEM);
    assert(s_guard.open_calls == 0 && s_guard.takes == 0 && s_guard.task_deletes == 0);
    assert(s_guard.sem_deletes == 1);
    _check_clean();

    _reset_case();
    s_guard.create_fail = true;
    assert(board_nand_set_pending(true) == ESP_ERR_NO_MEM);
    assert(s_guard.open_calls == 0 && s_guard.takes == 0 && s_guard.task_deletes == 0);
    assert(s_guard.sem_deletes == 1);
    _check_clean();

    _reset_case();
    assert(board_nand_set_pending(true) == ESP_OK);
    assert(s_guard.written == 1 && s_guard.set_calls == 1 && s_guard.commit_calls == 1);
    _check_ran_once(NVS_READWRITE);

    _reset_case();
    assert(board_nand_set_pending(false) == ESP_OK);
    assert(s_guard.written == 0 && s_guard.set_calls == 1 && s_guard.commit_calls == 1);
    _check_ran_once(NVS_READWRITE);

    _reset_case();
    s_guard.open_err = ESP_ERR_NO_MEM;
    assert(board_nand_set_pending(true) == ESP_ERR_NO_MEM);
    assert(s_guard.set_calls == 0 && s_guard.commit_calls == 0);
    _check_ran_once(NVS_READWRITE);

    _reset_case();
    s_guard.set_err = ESP_FAIL;
    assert(board_nand_set_pending(true) == ESP_FAIL);
    assert(s_guard.set_calls == 1 && s_guard.commit_calls == 0);
    _check_ran_once(NVS_READWRITE);

    _reset_case();
    s_guard.commit_err = ESP_FAIL;
    assert(board_nand_set_pending(true) == ESP_FAIL);
    assert(s_guard.set_calls == 1 && s_guard.commit_calls == 1);
    _check_ran_once(NVS_READWRITE);

    return 0;
}
