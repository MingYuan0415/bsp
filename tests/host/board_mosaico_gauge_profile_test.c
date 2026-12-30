#include <assert.h>
#include <string.h>

#include "board_gauge.h"
#include "freertos/task.h"

typedef struct mock_gauge
{
    uint16_t opstatus;
    uint16_t batt;
    uint16_t design;
    uint16_t fcc;
    uint16_t id;
    /* Only model page 0x92. Staged data becomes visible at a valid commit. */
    uint8_t ram[256];
    uint16_t staged;
    uint16_t mac;
    unsigned control_index;
    unsigned elapsed;
    unsigned enter_time;
    unsigned last_fcc_ms;
    unsigned init_busy;
    unsigned fcc_reads;
    unsigned ctl_writes;
    unsigned mac_writes;
    unsigned nearfull_writes;
    unsigned cfg_enters;
    unsigned cfg_exits;
    unsigned reinits;
    unsigned seals;
    unsigned transfers;

    unsigned fail_at;
    uint16_t bad_checksum;
    uint16_t bad_echo;
    uint16_t bad_length;
    uint16_t commit_timeout;
    unsigned stale_fcc;
    bool reject_enter;
    bool corrupt_readback;
    bool wrong_design;
    bool fault_exit;
    bool fault_seal;
} mock_gauge_t;

static bool s_bus;
static bool s_device;
static mock_gauge_t s_mock;

static void _mock_reset(void)
{
    s_mock = (mock_gauge_t)
    {
        .opstatus = 0x26,
        .batt = 8,
        .design = 3000,
        .fcc = 3000,
        .id = 0x0220,
        .ram = {[0x6c] = 200, [0x9b] = 0x10, 0x2a, 0x0b, 0xb8, 0x0b, 0xb8},
    };
}

static uint16_t _mock_ram_word(unsigned addr)
{
    assert(addr >= 0x9200 && addr < 0x92ff);
    addr -= 0x9200;
    return (uint16_t)((s_mock.ram[addr] << 8) | s_mock.ram[addr + 1]);
}

static uint8_t _mock_sum(const uint8_t *buf, unsigned count)
{
    unsigned sum = 0;
    for (unsigned i = 0; i < count; ++i)
    {
        sum += buf[i];
    }
    return (uint8_t)(0xffU - sum);
}

static esp_err_t _mock_control(uint16_t command);

void vTaskDelay(TickType_t ticks)
{
    s_mock.elapsed += ticks;
    assert(s_mock.elapsed < 20000);
}

esp_err_t i2c_master_probe(i2c_master_bus_handle_t bus, uint16_t address, int timeout_ms)
{
    assert(bus == &s_bus && address == 0x55 && timeout_ms > 0);
    return ESP_OK;
}

esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t bus, const i2c_device_config_t *config,
                                    i2c_master_dev_handle_t *out)
{
    assert(bus == &s_bus && config->device_address == 0x55);
    s_device = true;
    *out = &s_device;
    return ESP_OK;
}

esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t device)
{
    assert(s_device && device == &s_device);
    s_device = false;
    return ESP_OK;
}

esp_err_t i2c_master_transmit(i2c_master_dev_handle_t device, const uint8_t *out, size_t out_size, int timeout_ms)
{
    assert(s_device && device == &s_device && timeout_ms > 0);
    assert(s_mock.transfers < 150 && out_size >= 3);
    if (++s_mock.transfers == s_mock.fail_at)
    {
        return ESP_ERR_TIMEOUT;
    }
    const uint16_t word = out[1] | (uint16_t)out[2] << 8;
    if (out[0] == 0x00)
    {
        assert(out_size == 3);
        return _mock_control(word);
    }
    if (out[0] == 0x3e && out_size == 3)
    {
        assert(word == 1 || word == 0x929a || word == 0x926b || word == 0x929d);
        assert(word == 1 || (s_mock.opstatus & 6) != 6);
        s_mock.mac = word;
        return ESP_OK;
    }
    assert((s_mock.opstatus & 0x406) == 0x402);
    if (out[0] == 0x3e)
    {
        static const uint8_t window[] = {0x3e, 0x6b, 0x92, 0, 5};
        static const uint8_t capacities[] = {0x3e, 0x9d, 0x92, 0, 65, 0, 65};
        assert(!s_mock.staged);
        if (word == 0x926b)
        {
            assert(out_size == sizeof(window) && memcmp(out, window, sizeof(window)) == 0);
            assert(_mock_ram_word(0x926b) == 200);
            ++s_mock.nearfull_writes;
        }
        else
        {
            assert(out_size == sizeof(capacities) && memcmp(out, capacities, sizeof(capacities)) == 0);
            assert(_mock_ram_word(0x926b) == 5 && _mock_ram_word(0x926d) == 0);
        }
        s_mock.staged = word;
        ++s_mock.mac_writes;
        return ESP_OK;
    }
    assert(out[0] == 0x60 && out_size == 3 && s_mock.staged);
    assert(word == (s_mock.staged == 0x926b ? 0x06fd : 0x084e));
    const uint16_t staged = s_mock.staged;
    s_mock.staged = 0;
    if (s_mock.commit_timeout == staged)
    {
        s_mock.commit_timeout = 0;
        return ESP_ERR_TIMEOUT;
    }
    if (staged == 0x926b)
    {
        s_mock.ram[0x6c] = 5;
    }
    else
    {
        s_mock.ram[0x9d] = s_mock.ram[0x9f] = 0;
        s_mock.ram[0x9e] = s_mock.ram[0xa0] = 65;
    }
    return ESP_OK;
}

esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t device,
                                      const uint8_t *out, size_t out_size,
                                      uint8_t *in, size_t in_size, int timeout_ms)
{
    assert(s_device && device == &s_device && timeout_ms > 0);
    assert(s_mock.transfers < 150 && out_size == 1);
    if (++s_mock.transfers == s_mock.fail_at)
    {
        return ESP_ERR_TIMEOUT;
    }
    if (out[0] == 0x3e)
    {
        assert(in_size == 2 || in_size == 36);
        memset(in, 0, in_size);
        in[0] = (uint8_t)s_mock.mac;
        in[1] = (uint8_t)(s_mock.mac >> 8);
        if (s_mock.mac == s_mock.bad_echo)
        {
            in[0] ^= 1;
        }
        if (in_size == 2)
        {
            return ESP_OK;
        }
        if (s_mock.mac == 1)
        {
            in[2] = (uint8_t)s_mock.id;
            in[3] = s_mock.id >> 8;
            in[35] = 6;
        }
        else
        {
            assert(s_mock.mac >= 0x9200 && s_mock.mac <= 0x92e0);
            memcpy(in + 2, s_mock.ram + (s_mock.mac - 0x9200), 32);
            in[35] = 36;
            if (s_mock.corrupt_readback && s_mock.mac == 0x929d)
            {
                in[2] ^= 1;
            }
        }
        in[34] = _mock_sum(in, in[35] - 2);
        if (s_mock.mac == s_mock.bad_checksum)
        {
            in[34] ^= 1;
        }
        if (s_mock.mac == s_mock.bad_length)
        {
            --in[35];
        }
        return ESP_OK;
    }
    assert(in_size == 2);
    uint16_t word = 0;
    switch (out[0])
    {
    case 0x3a:
        word = s_mock.opstatus;
        if (s_mock.init_busy)
        {
            word = 0;
            --s_mock.init_busy;
        }
        break;
    case 0x0a:
        word = s_mock.batt;
        break;
    case 0x3c:
        word = s_mock.wrong_design && s_mock.reinits ? 3000 : s_mock.design;
        break;
    case 0x12:
        if (s_mock.fcc_reads)
        {
            assert(s_mock.elapsed - s_mock.last_fcc_ms >= 500);
        }
        s_mock.last_fcc_ms = s_mock.elapsed;
        ++s_mock.fcc_reads;
        word = s_mock.fcc_reads <= s_mock.stale_fcc ? 3000 : s_mock.fcc;
        break;
    default:
        assert(false);
    }
    in[0] = (uint8_t)word;
    in[1] = (uint8_t)(word >> 8);
    return ESP_OK;
}

static esp_err_t _mock_control(uint16_t command)
{
    ++s_mock.ctl_writes;
    if (command == 0x90)
    {
        assert((s_mock.opstatus & 0x406) == 2);
        s_mock.enter_time = s_mock.elapsed;
        if (!s_mock.reject_enter)
        {
            s_mock.opstatus |= 0x400;
        }
        ++s_mock.cfg_enters;
    }
    else if (command == 0x91 || command == 0x92)
    {
        assert(!s_mock.cfg_enters || s_mock.reject_enter || (s_mock.opstatus & 0x400));
        assert(!s_mock.cfg_enters || s_mock.elapsed - s_mock.enter_time >= 2000);
        if (s_mock.fault_exit)
        {
            s_mock.fault_exit = false;
            return ESP_ERR_TIMEOUT;
        }
        s_mock.opstatus &= ~0x400U;
        s_mock.staged = 0;
        ++s_mock.cfg_exits;
        if (command == 0x91)
        {
            s_mock.design = _mock_ram_word(0x929f);
            s_mock.fcc = _mock_ram_word(0x929d);
            s_mock.init_busy = 1;
            ++s_mock.reinits;
        }
    }
    else if (command == 0x30)
    {
        assert(!(s_mock.opstatus & 0x400) && !s_mock.init_busy);
        s_mock.opstatus = (s_mock.opstatus & ~6U) | 6;
        s_mock.control_index = 0;
        ++s_mock.seals;
        if (s_mock.fault_seal)
        {
            return ESP_ERR_TIMEOUT;
        }
    }
    else
    {
        const unsigned sec = s_mock.opstatus & 6;
        assert(sec == 6 || sec == 4);
        const uint16_t expected = sec == 6 ? (s_mock.control_index ? 0x3672 : 0x0414) : 0xffff;
        assert(command == expected && !(s_mock.opstatus & 0x400));
        s_mock.control_index ^= 1;
        if (!s_mock.control_index)
        {
            s_mock.opstatus -= 2;
        }
    }
    return ESP_OK;
}

static void _mock_attach(void)
{
    assert(!s_device && board_gauge_init(&s_bus) == ESP_OK && s_device);
}

static void _mock_detach(void)
{
    assert(board_gauge_deinit() == ESP_OK && !s_device);
}

static void test_stock_profile_and_retained_learned_fcc(void)
{
    _mock_reset();
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.design == 65 && _mock_ram_word(0x929d) == 65);
    assert(_mock_ram_word(0x929f) == 65 && s_mock.reinits == 1);
    assert(s_mock.nearfull_writes == 1 && s_mock.mac_writes == 2);
    assert(s_mock.cfg_enters == 1 && s_mock.cfg_exits == 1);
    assert(s_mock.seals == 1 && (s_mock.opstatus & 0x406U) == 6);
    _mock_detach();

    _mock_reset();
    s_mock.design = 65;
    s_mock.fcc = 61;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.fcc == 61 && s_mock.ctl_writes == 0 && s_mock.mac_writes == 0);
    assert(s_mock.cfg_enters == 0 && s_mock.elapsed < 10);
    _mock_detach();
}

static void test_interim_profile_skips_nearfull_window(void)
{
    _mock_reset();
    s_mock.ram[0x9b] = 0x0d;
    s_mock.ram[0x9c] = 0x11;
    s_mock.ram[0x6c] = 5;
    s_mock.design = s_mock.fcc = 80;
    s_mock.ram[0x9d] = s_mock.ram[0x9f] = 0;
    s_mock.ram[0x9e] = s_mock.ram[0xa0] = 80;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.design == 65 && s_mock.nearfull_writes == 0 && _mock_ram_word(0x926b) == 5);
    _mock_detach();
}

static void test_delayed_fcc_after_reinit(void)
{
    _mock_reset();
    s_mock.stale_fcc = 2;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.fcc_reads == 3 && s_mock.reinits == 1 && s_mock.mac_writes == 2);
    _mock_detach();

    _mock_reset();
    s_mock.stale_fcc = 5;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE);
    assert(s_mock.fcc_reads == 4 && s_mock.seals == 1 && s_mock.reinits == 1);
    vTaskDelay(500);
    int32_t value = 0;
    assert(board_gauge_read_metric(BSP_GAUGE_FULL_MAH, &value) == ESP_OK && value == 3000);
    assert(board_gauge_read_metric(BSP_GAUGE_DESIGN_MAH, &value) == ESP_ERR_INVALID_RESPONSE);
    vTaskDelay(500);
    assert(board_gauge_read_metric(BSP_GAUGE_FULL_MAH, &value) == ESP_OK && value == 65);
    assert(board_gauge_read_metric(BSP_GAUGE_DESIGN_MAH, &value) == ESP_OK && value == 65);
    assert(s_mock.mac_writes == 2);
    _mock_detach();
}

static void test_rejected_states_never_enter_config(void)
{
    _mock_reset();
    s_mock.design = 120;
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK && s_mock.cfg_enters == 0);
    _mock_detach();

    _mock_reset();
    s_mock.batt = 0;
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK && s_mock.cfg_enters == 0);
    _mock_detach();

    _mock_reset();
    s_mock.ram[0x9a] = 0xee;
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK && s_mock.cfg_enters == 0);
    assert(s_mock.seals == 1);
    _mock_reset();
    s_mock.opstatus = 0x24;
    s_mock.ram[0x9c] ^= 1;
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED && !s_mock.ctl_writes);
    _mock_detach();
}

static void test_invalid_source_or_response(void)
{
    _mock_attach();
    _mock_reset();
    s_mock.id = 0x2200;
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED && !s_mock.ctl_writes);
    _mock_reset();
    s_mock.bad_checksum = 1;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE && !s_mock.ctl_writes);
    _mock_reset();
    s_mock.bad_echo = 0x929a;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE && !s_mock.cfg_enters);
    assert(s_mock.seals == 1);
    _mock_reset();
    s_mock.bad_length = 0x926b;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE && !s_mock.cfg_enters);
    _mock_reset();
    s_mock.bad_checksum = 0x926b;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE && !s_mock.cfg_enters);
    _mock_reset();
    s_mock.ram[0x6e] = 2;
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED && !s_mock.cfg_enters);
    _mock_reset();
    s_mock.ram[0xa0] ^= 1;
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED && !s_mock.cfg_enters);
    _mock_reset();
    s_mock.opstatus = 0xffff;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE && !s_mock.ctl_writes);
    _mock_detach();
}

static void test_gauge_initialization(void)
{
    _mock_attach();
    _mock_reset();
    s_mock.init_busy = 2;
    assert(board_gauge_configure_capacity() == ESP_OK && s_mock.design == 65);
    _mock_reset();
    s_mock.opstatus = 0x06;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT && !s_mock.ctl_writes);
    _mock_reset();
    s_mock.opstatus = 0x426;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_STATE && !s_mock.ctl_writes);
    _mock_detach();
}

static void test_commit_timeout_recovers_on_retry(void)
{
    _mock_attach();
    _mock_reset();
    s_mock.commit_timeout = 0x926b;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT);
    assert(s_mock.design == 3000 && !s_mock.reinits && s_mock.cfg_exits == 1 && s_mock.seals == 1);
    assert(_mock_ram_word(0x926b) == 200 && s_mock.mac_writes == 1);

    _mock_reset();
    s_mock.commit_timeout = 0x929d;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT);
    assert((s_mock.opstatus & 0x400U) == 0 && (s_mock.opstatus & 0x0fU) == 6);
    assert(s_mock.design == 3000 && _mock_ram_word(0x926b) == 5);
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.design == 65 && s_mock.nearfull_writes == 1 && (s_mock.opstatus & 0x400U) == 0);
    _mock_detach();
}

static void test_config_cleanup_and_readback(void)
{
    _mock_attach();
    _mock_reset();
    s_mock.reject_enter = true;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT);
    assert(!s_mock.mac_writes && s_mock.cfg_exits == 1 && s_mock.seals == 1);

    _mock_reset();
    s_mock.corrupt_readback = true;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE);
    assert(s_mock.cfg_exits == 1 && s_mock.seals == 1);
    _mock_reset();
    s_mock.wrong_design = true;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE);
    assert(s_mock.cfg_exits == 1 && s_mock.seals == 1);

    _mock_reset();
    s_mock.opstatus = 0x24;
    s_mock.fault_exit = true;
    s_mock.fault_seal = true;
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.seals == 1 && s_mock.cfg_exits == 1 && s_mock.design == 65);

    _mock_detach();
}

static void test_host_reset_during_update(void)
{
    _mock_attach();
    /* The near-full window was committed but capacities are still old. */
    _mock_reset();
    s_mock.opstatus = 0x422;
    s_mock.ram[0x6c] = 5;
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.seals == 1 && s_mock.cfg_enters == 1 && s_mock.cfg_exits == 2);
    assert(!s_mock.nearfull_writes && s_mock.mac_writes == 1 && s_mock.design == 65);

    /* A host reset between the final commit and exit leaves the gauge in
     * update mode with the old standard words until reinitialization. */
    _mock_reset();
    s_mock.opstatus = 0x422;
    s_mock.ram[0x6c] = 5;
    s_mock.ram[0x9d] = s_mock.ram[0x9f] = 0;
    s_mock.ram[0x9e] = s_mock.ram[0xa0] = 65;
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.reinits == 1 && s_mock.seals == 1 && !s_mock.mac_writes && s_mock.design == 65);
    _mock_detach();
}

static void test_timeout_at_each_transfer(void)
{
    _mock_reset();
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    const unsigned total = s_mock.transfers;
    _mock_detach();
    for (unsigned i = 1; i <= total; ++i)
    {
        _mock_reset();
        s_mock.fail_at = i;
        _mock_attach();
        const esp_err_t err = board_gauge_configure_capacity();
        assert(s_mock.transfers >= i && (s_mock.opstatus & 0x406) == 6);
        assert(err == ESP_ERR_TIMEOUT || (err == ESP_OK && s_mock.design == 65 && s_mock.fcc == 65));
        _mock_detach();

        /* Simulate a host reboot, keeping the gauge and its RAM powered. */
        _mock_attach();
        assert(board_gauge_configure_capacity() == ESP_OK);
        assert(s_mock.design == 65 && s_mock.fcc == 65 && (s_mock.opstatus & 0x406) == 6);
        _mock_detach();
    }
}

int main(void)
{
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_FOUND);
    test_stock_profile_and_retained_learned_fcc();
    test_interim_profile_skips_nearfull_window();
    test_delayed_fcc_after_reinit();
    test_rejected_states_never_enter_config();
    test_invalid_source_or_response();
    test_gauge_initialization();
    test_commit_timeout_recovers_on_retry();
    test_config_cleanup_and_readback();
    test_host_reset_during_update();
    test_timeout_at_each_transfer();
    return 0;
}
