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
    uint16_t staged_addr;
    uint8_t staged_sum;
    unsigned staged_len;
    uint8_t staged[31];
    unsigned write_index;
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
    uint16_t corrupt_readback;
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

static void _mock_profile(uint16_t config, uint16_t design, uint16_t fcc, uint8_t window)
{
    _mock_reset();
    s_mock.design = design;
    s_mock.fcc = fcc;
    s_mock.ram[0x6c] = window;
    s_mock.ram[0x9b] = (uint8_t)(config >> 8);
    s_mock.ram[0x9c] = (uint8_t)config;
    s_mock.ram[0x9d] = (uint8_t)(fcc >> 8);
    s_mock.ram[0x9e] = (uint8_t)fcc;
    s_mock.ram[0x9f] = (uint8_t)(design >> 8);
    s_mock.ram[0xa0] = (uint8_t)design;
}

static const struct
{
    uint16_t addr;
    uint8_t len;
} s_profile_writes[] =
{
    {0x9201, 2},
    {0x9228, 6},
    {0x926b, 2},
    {0x92b4, 31},
    {0x929b, 6},
};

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
        assert(word == 1 || word == 0x929a || word == 0x926b || word == s_mock.staged_addr);
        assert(word == 1 || (s_mock.opstatus & 6) != 6);
        s_mock.mac = word;
        return ESP_OK;
    }
    assert((s_mock.opstatus & 0x406) == 0x402);
    if (out[0] == 0x3e)
    {
        assert(s_mock.staged_len == 0);
        assert(s_mock.write_index < sizeof(s_profile_writes) / sizeof(s_profile_writes[0]));
        const unsigned len = s_profile_writes[s_mock.write_index].len;
        assert(word == s_profile_writes[s_mock.write_index].addr);
        assert(out_size == len + 3 && len <= sizeof(s_mock.staged));
        s_mock.staged_addr = word;
        s_mock.staged_sum = _mock_sum(out + 1, len + 2);
        s_mock.staged_len = len;
        memcpy(s_mock.staged, out + 3, len);
        if (word == 0x926b)
        {
            ++s_mock.nearfull_writes;
        }
        ++s_mock.mac_writes;
        return ESP_OK;
    }
    assert(out[0] == 0x60 && out_size == 3 && s_mock.staged_len);
    assert(out[2] == s_mock.staged_len + 4);
    assert(out[1] == s_mock.staged_sum);
    const uint16_t staged = s_mock.staged_addr;
    const unsigned len = s_mock.staged_len;
    s_mock.staged_len = 0;
    if (s_mock.commit_timeout == staged)
    {
        s_mock.commit_timeout = 0;
        return ESP_ERR_TIMEOUT;
    }
    memcpy(s_mock.ram + (staged - 0x9200), s_mock.staged, len);
    ++s_mock.write_index;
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
            if (s_mock.corrupt_readback == s_mock.mac && (s_mock.opstatus & 0x400))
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
        s_mock.write_index = 0;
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
        s_mock.staged_len = 0;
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
    s_mock.fcc_reads = 0;
    assert(!s_device && board_gauge_init(&s_bus) == ESP_OK && s_device);
}

static void _mock_detach(void)
{
    assert(board_gauge_deinit() == ESP_OK && !s_device);
}

static void _assert_new_profile(void)
{
    static const uint16_t dod[] = {4191, 4065, 3971, 3902, 3842, 3794, 3755, 3726, 3695, 3653, 3357};
    assert(_mock_ram_word(0x9201) == 10);
    assert(_mock_ram_word(0x9228) == 10 && _mock_ram_word(0x922a) == 10 && _mock_ram_word(0x922c) == 5);
    assert(_mock_ram_word(0x926b) == 6 && _mock_ram_word(0x926d) == 0);
    assert(_mock_ram_word(0x92b4) == 3300 && s_mock.ram[0xb6] == 1);
    assert(_mock_ram_word(0x92b7) == 3466 && s_mock.ram[0xb9] == 1);
    assert(_mock_ram_word(0x92ba) == 3552 && s_mock.ram[0xbc] == 1);
    for (unsigned i = 0; i < sizeof(dod) / sizeof(dod[0]); ++i)
    {
        assert(_mock_ram_word(0x92bd + 2 * i) == dod[i]);
    }
    assert(_mock_ram_word(0x929b) == 0x0d33);
    assert(_mock_ram_word(0x929d) == 75 && _mock_ram_word(0x929f) == 65);
    assert(s_mock.ram[0x9a] == 0);
}

static void test_stock_profile_and_retained_learned_fcc(void)
{
    _mock_reset();
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.design == 65 && s_mock.fcc == 75 && s_mock.reinits == 1);
    assert(s_mock.mac_writes == 5 && s_mock.nearfull_writes == 1);
    assert(s_mock.cfg_enters == 1 && s_mock.cfg_exits == 1);
    assert(s_mock.seals == 1 && (s_mock.opstatus & 0x406U) == 6);
    _mock_detach();

    _mock_profile(0x0d33, 65, 61, 6);
    s_mock.stale_fcc = 2;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    assert(s_mock.design == 65 && s_mock.fcc == 61);
    assert(s_mock.mac_writes == 0 && s_mock.cfg_enters == 0);
    assert(_mock_ram_word(0x929d) == 61 && s_mock.fcc_reads == 3);
    assert(s_mock.seals == 1 && (s_mock.opstatus & 0x406U) == 6);
    _mock_detach();

    /* A good RAM seed must not hide a persistently wrong live FCC. */
    _mock_profile(0x0d33, 65, 75, 6);
    s_mock.fcc = 100;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.design == 65 && s_mock.fcc == 75 && s_mock.mac_writes == 5);
    assert(s_mock.cfg_enters == 1 && s_mock.reinits == 1);
    _mock_detach();
}

static void test_old_profile_migration(void)
{
    static const struct
    {
        uint16_t config;
        uint16_t design;
        uint16_t fcc;
        uint8_t window;
    } cases[] =
    {
        {0x102a, 3000, 3000, 5},
        {0x0d11, 80, 80, 5},
        {0x0d11, 80, 80, 6},
        {0x102a, 65, 100, 5},
        {0x0d11, 65, 100, 5},
        {0x102a, 65, 65, 6},
        {0x0d33, 65, 100, 6},
        {0x0d33, 65, 0, 6},
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i)
    {
        _mock_profile(cases[i].config, cases[i].design, cases[i].fcc, cases[i].window);
        _mock_attach();
        assert(board_gauge_configure_capacity() == ESP_OK);
        _assert_new_profile();
        assert(s_mock.design == 65 && s_mock.fcc == 75 && s_mock.reinits == 1);
        assert(s_mock.mac_writes == 5 && s_mock.nearfull_writes == 1);
        assert(s_mock.cfg_enters == 1 && s_mock.cfg_exits == 1);
        assert(s_mock.seals == 1 && (s_mock.opstatus & 0x406U) == 6);
        _mock_detach();
    }
}

static void test_delayed_fcc_after_reinit(void)
{
    _mock_reset();
    s_mock.stale_fcc = 2;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.fcc_reads == 3 && s_mock.reinits == 1 && s_mock.mac_writes == 5);
    assert(s_mock.fcc == 75);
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
    assert(board_gauge_read_metric(BSP_GAUGE_FULL_MAH, &value) == ESP_OK && value == 75);
    assert(board_gauge_read_metric(BSP_GAUGE_DESIGN_MAH, &value) == ESP_OK && value == 65);
    assert(s_mock.mac_writes == 5);
    _mock_detach();
}

static void test_rejected_states_never_enter_config(void)
{
    _mock_profile(0x102a, 120, 3000, 200);
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK);
    assert(s_mock.cfg_enters == 0 && s_mock.mac_writes == 0);
    _mock_detach();

    _mock_reset();
    s_mock.batt = 0;
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK);
    assert(s_mock.cfg_enters == 0 && s_mock.mac_writes == 0);
    _mock_detach();

    _mock_reset();
    s_mock.ram[0x9a] = 0xee;
    _mock_attach();
    assert(board_gauge_configure_capacity() != ESP_OK);
    assert(s_mock.cfg_enters == 0 && s_mock.mac_writes == 0 && s_mock.seals == 1);
    _mock_detach();

    _mock_reset();
    s_mock.opstatus = 0x24;
    s_mock.ram[0x9c] ^= 1;
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED);
    assert(!s_mock.ctl_writes && !s_mock.mac_writes);
    _mock_detach();

    _mock_profile(0x0d32, 65, 61, 6);
    _mock_attach();
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_SUPPORTED);
    assert(!s_mock.cfg_enters && !s_mock.mac_writes);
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
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.design == 65 && s_mock.fcc == 75);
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
    assert(_mock_ram_word(0x926b) == 200 && s_mock.mac_writes == 3);
    assert(s_mock.nearfull_writes == 1);

    _mock_reset();
    s_mock.commit_timeout = 0x929b;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT);
    assert((s_mock.opstatus & 0x400U) == 0 && (s_mock.opstatus & 0x0fU) == 6);
    assert(s_mock.design == 3000 && _mock_ram_word(0x926b) == 6);
    assert(_mock_ram_word(0x929b) == 0x102a && s_mock.mac_writes == 5);
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.design == 65 && s_mock.fcc == 75);
    assert(s_mock.mac_writes == 10 && s_mock.nearfull_writes == 2);
    assert((s_mock.opstatus & 0x400U) == 0);
    _mock_detach();
}

static void test_config_cleanup_and_readback(void)
{
    _mock_attach();
    _mock_reset();
    s_mock.reject_enter = true;
    assert(board_gauge_configure_capacity() == ESP_ERR_TIMEOUT);
    assert(!s_mock.mac_writes && s_mock.cfg_exits == 1 && s_mock.seals == 1);

    for (unsigned i = 0; i < sizeof(s_profile_writes) / sizeof(s_profile_writes[0]); ++i)
    {
        _mock_reset();
        s_mock.corrupt_readback = s_profile_writes[i].addr;
        assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE);
        assert(s_mock.mac_writes == i + 1 && s_mock.cfg_exits == 1 && s_mock.seals == 1);
    }

    _mock_reset();
    s_mock.wrong_design = true;
    assert(board_gauge_configure_capacity() == ESP_ERR_INVALID_RESPONSE);
    assert(s_mock.cfg_exits == 1 && s_mock.seals == 1);

    _mock_reset();
    s_mock.opstatus = 0x24;
    s_mock.fault_exit = true;
    s_mock.fault_seal = true;
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.seals == 1 && s_mock.cfg_exits == 1);
    assert(s_mock.design == 65 && s_mock.fcc == 75);
    _mock_detach();
}

static void test_host_reset_during_update(void)
{
    _mock_attach();
    /* Part of the profile was committed, but the final config is still old. */
    _mock_reset();
    s_mock.opstatus = 0x422;
    s_mock.ram[0x6c] = 6;
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.seals == 1 && s_mock.cfg_enters == 1 && s_mock.cfg_exits == 2);
    assert(s_mock.nearfull_writes == 1 && s_mock.mac_writes == 5 && s_mock.design == 65);
    assert(s_mock.reinits == 2 && s_mock.fcc == 75);

    /* A host reset after the final commit leaves new RAM with old standard values. */
    uint8_t committed[sizeof(s_mock.ram)];
    memcpy(committed, s_mock.ram, sizeof(committed));
    _mock_reset();
    s_mock.opstatus = 0x422;
    memcpy(s_mock.ram, committed, sizeof(committed));
    assert(board_gauge_configure_capacity() == ESP_OK);
    _assert_new_profile();
    assert(s_mock.reinits == 1 && s_mock.seals == 1 && !s_mock.mac_writes);
    assert(s_mock.design == 65 && s_mock.fcc == 75);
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
        assert(err == ESP_ERR_TIMEOUT || (err == ESP_OK && s_mock.design == 65 && s_mock.fcc == 75));
        _mock_detach();

        /* Simulate a host reboot, keeping the gauge and its RAM powered. */
        _mock_attach();
        assert(board_gauge_configure_capacity() == ESP_OK);
        _assert_new_profile();
        assert(s_mock.design == 65 && s_mock.fcc == 75 && (s_mock.opstatus & 0x406) == 6);
        _mock_detach();
    }
}

int main(void)
{
    assert(board_gauge_configure_capacity() == ESP_ERR_NOT_FOUND);
    test_stock_profile_and_retained_learned_fcc();
    test_old_profile_migration();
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
