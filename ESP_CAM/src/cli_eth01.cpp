#include "cli_eth01.h"

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "boot_diag.h"
#include "esp_console.h"
#include "esp_system.h"
#include "eth_lan8720.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "http_diag_core.hpp"
#include "http_status.h"
#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "ph350_ctrl.h"
#include "ota_busy.h"
#include "ping/ping_sock.h"
#include "protocol/pt_types.hpp"

CliEth01::CliEth01(EthLan8720 &eth, HttpStatus &http, Ph350Ctrl &pt)
    : eth_(eth), http_(http), pt_(pt) {}

namespace {

bool admit_move(HttpStatus &http, ccam::Status &st)
{
    ccam::Status detail = ccam::Status::Ok;
    const MotionGate gate = http.admitMotion(nullptr, &detail);
    if (gate == MotionGate::Proceed) {
        return true;
    }
    st = detail != ccam::Status::Ok ? detail : ccam::Status::Io;
    return false;
}

} // namespace

uint8_t CliEth01::rate_arg(Ph350Ctrl &pt, int argc, char **argv, int idx) {
    if (argc > idx) {
        const int n = atoi(argv[idx]);
        if (n >= 1 && n <= 100) {
            return static_cast<uint8_t>(n);
        }
    }
    return pt.defaultRate();
}

int CliEth01::cmd_status(void *ctx, int argc, char **argv) {
    (void)argc;
    (void)argv;
    auto *cli = static_cast<CliEth01 *>(ctx);
    char model[32] = {};
    uint8_t rate = 0;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        snprintf(model, sizeof(model), "%s", cli->pt_.pt().modelLabel());
        rate = cli->pt_.defaultRate();
    }
    char ip[16] = {};
    char mac[18] = {};
    cli->eth_.ip_text(ip, sizeof(ip));
    cli->eth_.mac_text(mac, sizeof(mac));
    printf("eth=%s ip=%s mac=%s http=%s pt=%s rate=%u\n", cli->eth_.link_up() ? "up" : "down", ip,
           mac, cli->http_.listening() ? "listen" : "down", model, static_cast<unsigned>(rate));
    cli->eth_.print();
    auto stack_hwm_bytes = [](TaskHandle_t h) -> unsigned {
        if (h == nullptr) {
            return 0;
        }
        return static_cast<unsigned>(uxTaskGetStackHighWaterMark(h) * sizeof(StackType_t));
    };
    printf(
        "stack_hwm pt_health=%u sess_wd=%u cli=%u bytes\n",
        stack_hwm_bytes(cli->pt_.healthTaskHandle()),
        stack_hwm_bytes(cli->http_.sessionWatchTaskHandle()),
        stack_hwm_bytes(xTaskGetCurrentTaskHandle()));
    printf(
        "heap free=%lu min_free=%lu reset_reason=%s\n",
        static_cast<unsigned long>(esp_get_free_heap_size()),
        static_cast<unsigned long>(esp_get_minimum_free_heap_size()),
        bootDiagResetReasonText());
    return 0;
}

int CliEth01::cmd_ethreset(void *ctx, int argc, char **argv) {
    (void)argc;
    (void)argv;
    static_cast<CliEth01 *>(ctx)->eth_.reset();
    printf("phy reset\n");
    return 0;
}

int CliEth01::cmd_passwd(void *ctx, int argc, char **argv) {
    if (argc < 2 || strcmp(argv[1], "reset") != 0) {
        printf("usage: passwd reset\n");
        return 0;
    }
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (cli->http_.resetPassword()) {
        printf("password reset to factory\n");
    } else {
        printf("password reset failed\n");
    }
    return 0;
}

namespace {

bool parse_ip4(const char *s, uint32_t *out) {
    ip_addr_t a{};
    if (s == nullptr || out == nullptr || !ipaddr_aton(s, &a) || !IP_IS_V4(&a)) {
        return false;
    }
    *out = ip4_addr_get_u32(ip_2_ip4(&a));
    return true;
}

struct PingWait {
    SemaphoreHandle_t done;
};

void ping_ok(esp_ping_handle_t hdl, void *) {
    uint16_t seq = 0;
    uint8_t ttl = 0;
    uint32_t elapsed = 0;
    uint32_t size = 0;
    ip_addr_t addr{};
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof(seq));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_TTL, &ttl, sizeof(ttl));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed, sizeof(elapsed));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_SIZE, &size, sizeof(size));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_IPADDR, &addr, sizeof(addr));
    printf("%lu bytes from %s: seq=%u ttl=%u time=%lums\n", static_cast<unsigned long>(size),
           ipaddr_ntoa(&addr), static_cast<unsigned>(seq), static_cast<unsigned>(ttl),
           static_cast<unsigned long>(elapsed));
}

void ping_timeout(esp_ping_handle_t hdl, void *) {
    uint16_t seq = 0;
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_SEQNO, &seq, sizeof(seq));
    printf("timeout seq=%u\n", static_cast<unsigned>(seq));
}

void ping_end(esp_ping_handle_t hdl, void *args) {
    uint32_t sent = 0;
    uint32_t recv = 0;
    uint32_t ms = 0;
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_REQUEST, &sent, sizeof(sent));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_REPLY, &recv, sizeof(recv));
    (void)esp_ping_get_profile(hdl, ESP_PING_PROF_DURATION, &ms, sizeof(ms));
    printf("%lu sent, %lu recv, %lu ms\n", static_cast<unsigned long>(sent),
           static_cast<unsigned long>(recv), static_cast<unsigned long>(ms));
    auto *wait = static_cast<PingWait *>(args);
    if (wait && wait->done) {
        xSemaphoreGive(wait->done);
    }
}

void print_st(ccam::Status st) {
    printf("%s\n", Ph350Ctrl::statusText(st));
}

} // namespace

int CliEth01::cmd_ip(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        cli->eth_.print();
        return 0;
    }

    uint32_t addr = 0;
    if (argc == 2) {
        if (!parse_ip4(argv[1], &addr) || !cli->eth_.set_ip(addr)) {
            printf("ip <a.b.c.d> | ip mask <a.b.c.d> | ip gw <a.b.c.d>\n");
            return 1;
        }
        cli->eth_.print();
        return 0;
    }

    if (argc != 3 || !parse_ip4(argv[2], &addr)) {
        printf("ip <a.b.c.d> | ip mask <a.b.c.d> | ip gw <a.b.c.d>\n");
        return 1;
    }
    if (strcmp(argv[1], "mask") == 0) {
        if (!cli->eth_.set_mask(addr)) {
            printf("bad mask\n");
            return 1;
        }
    } else if (strcmp(argv[1], "gw") == 0) {
        if (!cli->eth_.set_gw(addr)) {
            printf("bad gw\n");
            return 1;
        }
    } else {
        printf("ip <a.b.c.d> | ip mask <a.b.c.d> | ip gw <a.b.c.d>\n");
        return 1;
    }
    cli->eth_.print();
    return 0;
}

int CliEth01::cmd_ping(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("ping <ip> [count]\n");
        return 1;
    }
    if (!cli->eth_.has_ip()) {
        printf("no ip\n");
        return 1;
    }

    ip_addr_t target{};
    if (!ipaddr_aton(argv[1], &target)) {
        printf("bad ip\n");
        return 1;
    }

    uint32_t count = 4;
    if (argc >= 3) {
        const int n = atoi(argv[2]);
        if (n < 1 || n > 20) {
            printf("count 1..20\n");
            return 1;
        }
        count = static_cast<uint32_t>(n);
    }

    PingWait wait{};
    wait.done = xSemaphoreCreateBinary();
    if (!wait.done) {
        return 1;
    }

    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.count = count;
    cfg.interval_ms = 500;
    cfg.timeout_ms = 1000;
    cfg.target_addr = target;

    esp_ping_callbacks_t cbs = {};
    cbs.cb_args = &wait;
    cbs.on_ping_success = ping_ok;
    cbs.on_ping_timeout = ping_timeout;
    cbs.on_ping_end = ping_end;

    esp_ping_handle_t ping = nullptr;
    if (esp_ping_new_session(&cfg, &cbs, &ping) != ESP_OK || ping == nullptr) {
        printf("ping start failed\n");
        vSemaphoreDelete(wait.done);
        return 1;
    }
    if (esp_ping_start(ping) != ESP_OK) {
        printf("ping start failed\n");
        esp_ping_delete_session(ping);
        vSemaphoreDelete(wait.done);
        return 1;
    }

    const TickType_t wait_ticks = pdMS_TO_TICKS(count * (cfg.interval_ms + cfg.timeout_ms) + 2000);
    if (xSemaphoreTake(wait.done, wait_ticks) != pdTRUE) {
        printf("ping hung\n");
        esp_ping_stop(ping);
    }
    esp_ping_delete_session(ping);
    vSemaphoreDelete(wait.done);
    return 0;
}

int CliEth01::cmd_pan(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("pan left|right|stop [1..100]\n");
        return 1;
    }
    ccam::Status st = ccam::Status::Param;
    bool ran = false;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        if (strcmp(argv[1], "stop") == 0) {
            st = otaIsBusy() ? ccam::Status::Io : cli->pt_.stopAxis(pt::Axis::Pan);
            ran = true;
        } else if (strcmp(argv[1], "left") == 0) {
            const uint8_t rate = rate_arg(cli->pt_, argc, argv, 2);
            if (admit_move(cli->http_, st)) {
                st = cli->pt_.driveAxis(pt::Axis::Pan, Ph350Ctrl::rateToSigned(rate, -1));
            }
            ran = true;
        } else if (strcmp(argv[1], "right") == 0) {
            const uint8_t rate = rate_arg(cli->pt_, argc, argv, 2);
            if (admit_move(cli->http_, st)) {
                st = cli->pt_.driveAxis(pt::Axis::Pan, Ph350Ctrl::rateToSigned(rate, +1));
            }
            ran = true;
        }
    }
    if (!ran) {
        printf("pan left|right|stop [1..100]\n");
        return 1;
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_tilt(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("tilt up|down|stop [1..100]\n");
        return 1;
    }
    ccam::Status st = ccam::Status::Param;
    bool ran = false;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        if (strcmp(argv[1], "stop") == 0) {
            st = otaIsBusy() ? ccam::Status::Io : cli->pt_.stopAxis(pt::Axis::Tilt);
            ran = true;
        } else if (strcmp(argv[1], "up") == 0) {
            const uint8_t rate = rate_arg(cli->pt_, argc, argv, 2);
            if (admit_move(cli->http_, st)) {
                st = cli->pt_.driveAxis(pt::Axis::Tilt, Ph350Ctrl::rateToSigned(rate, +1));
            }
            ran = true;
        } else if (strcmp(argv[1], "down") == 0) {
            const uint8_t rate = rate_arg(cli->pt_, argc, argv, 2);
            if (admit_move(cli->http_, st)) {
                st = cli->pt_.driveAxis(pt::Axis::Tilt, Ph350Ctrl::rateToSigned(rate, -1));
            }
            ran = true;
        }
    }
    if (!ran) {
        printf("tilt up|down|stop [1..100]\n");
        return 1;
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_stop(void *ctx, int argc, char **argv) {
    (void)argc;
    (void)argv;
    auto *cli = static_cast<CliEth01 *>(ctx);
    ccam::Status st;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        st = otaIsBusy() ? ccam::Status::Io : cli->pt_.stopLegacy();
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_power(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("power on|off\n");
        return 1;
    }
    ccam::Status st = ccam::Status::Param;
    bool ran = false;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        if (strcmp(argv[1], "on") == 0) {
            st = otaIsBusy() ? ccam::Status::Io : cli->pt_.pt().power(pt::PowerMode::On);
            ran = true;
        } else if (strcmp(argv[1], "off") == 0) {
            st = otaIsBusy() ? ccam::Status::Io : cli->pt_.pt().power(pt::PowerMode::Off);
            ran = true;
        }
    }
    if (!ran) {
        printf("power on|off\n");
        return 1;
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_home(void *ctx, int argc, char **argv) {
    (void)argc;
    (void)argv;
    auto *cli = static_cast<CliEth01 *>(ctx);
    ccam::Status st;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        if (admit_move(cli->http_, st)) {
            st = cli->pt_.goHome().status;
        }
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_speed(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("speed=%u (1..100)\n", static_cast<unsigned>(cli->pt_.defaultRate()));
        return 0;
    }
    const int n = atoi(argv[1]);
    if (n < 1 || n > 100) {
        printf("speed 1..100\n");
        return 1;
    }
    if (!cli->pt_.setDefaultRate(static_cast<uint8_t>(n))) {
        printf("speed settings storage failed\n");
        return 1;
    }
    printf("speed=%u\n", static_cast<unsigned>(cli->pt_.defaultRate()));
    return 0;
}

int CliEth01::cmd_preset(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 3) {
        printf("preset recall|save <1..99>\n");
        return 1;
    }
    const int n = atoi(argv[2]);
    if (n < 1 || n > 99) {
        printf("preset 1..99\n");
        return 1;
    }
    ccam::Status st = ccam::Status::Param;
    bool ran = false;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        if (strcmp(argv[1], "recall") == 0) {
            if (admit_move(cli->http_, st)) {
                st = cli->pt_.recallPreset(static_cast<uint8_t>(n));
            }
            ran = true;
        } else if (strcmp(argv[1], "save") == 0) {
            st = otaIsBusy() ? ccam::Status::Io : cli->pt_.storePreset(static_cast<uint8_t>(n));
            ran = true;
        }
    }
    if (!ran) {
        printf("preset recall|save <1..99>\n");
        return 1;
    }
    print_st(st);
    return 0;
}

int CliEth01::cmd_pos(void *ctx, int argc, char **argv) {
    (void)argc;
    (void)argv;
    auto *cli = static_cast<CliEth01 *>(ctx);
    pt::Position pos{};
    ccam::Status st;
    bool show_pt = false;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        st = otaIsBusy() ? ccam::Status::Io : cli->pt_.pt().requestPosition(pos);
        show_pt = cli->pt_.ptCaps().pt_pos;
    }
    if (st != ccam::Status::Ok) {
        print_st(st);
        return 1;
    }
    if (!show_pt) {
        printf("pan/tilt n/a zoom=0x%04X focus=0x%04X iris=0x%04X\n", pos.lens.zoom, pos.lens.focus,
               pos.lens.iris);
        return 0;
    }
    printf("pan=0x%04X tilt=0x%04X zoom=0x%04X focus=0x%04X iris=0x%04X\n", pos.pt.pan, pos.pt.tilt,
           pos.lens.zoom, pos.lens.focus, pos.lens.iris);
    return 0;
}

int CliEth01::cmd_raw(void *ctx, int argc, char **argv) {
    auto *cli = static_cast<CliEth01 *>(ctx);
    if (argc < 2) {
        printf("raw <CMD> [payload]   example: raw O 1\n");
        return 1;
    }
    const char *cmd = argv[1];
    if (cmd[0] == '#') {
        ++cmd;
    }
    const char *payload = (argc >= 3) ? argv[2] : nullptr;
    if (argc > 3 || !diag_api::validHeadRawFrame(cmd, payload)) {
        printf("raw <CMD> [payload]   example: raw O 1\n");
        return 1;
    }
    if (diag_api::isBlockedVelocityHeadFrame(cmd, payload)) {
        printf("use pan/tilt commands; raw velocity frames are not tracked by the watchdog\n");
        return 1;
    }
    uint8_t rx[ccam::kPtFrameMax] = {};
    size_t n = 0;
    ccam::Status st;
    {
        Ph350Ctrl::DeviceLock dev(cli->pt_);
        /* Сырой кадр не обновляет состояние движения. Конец сессии применяется до кадра. */
        if (admit_move(cli->http_, st)) {
            st = cli->pt_.pt().transactCommand(cmd, payload, rx, sizeof(rx), &n, ccam::kDefaultRxTimeoutMs);
            cli->pt_.notePossiblePresetMotion(st == ccam::Status::Buffer ? ccam::Status::Io : st);
        }
    }
    if (st != ccam::Status::Ok) {
        print_st(st);
        return 1;
    }
    printf("rx: ");
    for (size_t i = 0; i < n; ++i) {
        const uint8_t b = rx[i];
        if (b == '\r' || b == '\n') {
            continue;
        }
        putchar((b >= 32 && b <= 126) ? static_cast<char>(b) : '.');
    }
    printf("\n");
    return 0;
}

void CliEth01::reg(const char *name, const char *help, const char *hint,
                   int (*fn)(void *, int, char **)) {
    esp_console_cmd_t cmd = {};
    cmd.command = name;
    cmd.help = help;
    cmd.hint = hint;
    cmd.func_w_context = fn;
    cmd.context = this;
    ESP_ERROR_CHECK(esp_console_cmd_register(&cmd));
}

void CliEth01::begin() {
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "ph350>";
    repl_config.max_cmdline_length = 80;
    esp_console_dev_uart_config_t hw_config = ESP_CONSOLE_DEV_UART_CONFIG_DEFAULT();
    esp_console_repl_t *repl = nullptr;
    ESP_ERROR_CHECK(esp_console_new_repl_uart(&hw_config, &repl_config, &repl));
    ESP_ERROR_CHECK(esp_console_register_help_command());
    reg("status", "Link, IP, HTTP, PT", nullptr, cmd_status);
    reg("ip", "Static IP / mask / gw", "[addr|mask|gw] [a.b.c.d]", cmd_ip);
    reg("ping", "ICMP ping", "<ip> [count]", cmd_ping);
    reg("ethreset", "Power-cycle LAN8720", nullptr, cmd_ethreset);
    reg("pan", "Pan left/right/stop", "left|right|stop [1..100]", cmd_pan);
    reg("tilt", "Tilt up/down/stop", "up|down|stop [1..100]", cmd_tilt);
    reg("stop", "Stop pan/tilt/zoom/focus", nullptr, cmd_stop);
    reg("power", "Head power", "on|off", cmd_power);
    reg("home", "Home = recall preset #01 (PH350: no #APC)", nullptr, cmd_home);
    reg("speed", "Default move rate 1..100", "[1..100]", cmd_speed);
    reg("preset", "Recall/save preset", "recall|save <1..99>", cmd_preset);
    reg("pos", "Query pan/tilt position", nullptr, cmd_pos);
    reg("raw", "Raw PT cmd (#/CR), print ASCII reply", "<CMD> [payload]", cmd_raw);
    reg("passwd", "Reset operator password to factory 'admin'", "reset", cmd_passwd);
    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}
