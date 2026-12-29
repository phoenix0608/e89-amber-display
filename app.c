/* E89 Amber Display for CFW 0.12 isolated apps.
 *
 * Exact-layout experiment based on the user-supplied 1280x480 Amber mock:
 * arc/scale/unit labels are an embedded cleaned background; numeric fields,
 * clock and credit are rendered at runtime as dot-matrix cells.
 *
 * Data paths:
 *  - CIC HMI parcels 236/241: range and date/time.
 *  - Native mtp03/MOIP: MSV80 22 40 00 and KOMBI 21 21 / 21 0A.
 *
 * Read-only services only. The direct QNX channel is outside CFW's official
 * isolated-app symbol whitelist, so v0.2.0 remains an on-car link test.
 */
#include <cicfw/app.h>

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "sdata/moip_ro.h"
#include "amber_bg.h"
#include "amber_arc.h"
#include "amber_font.h"

#define MODEL_TANKRANGE 236u
#define MODEL_DATETIME  241u

#define DIAG_FRESH_MS   5000u
#define POLL_SLICE_MS   800u
#define OPEN_DEADLINE   9000u

#define COL_LED         0xF29432u
#define COL_OFF         0x241304u
#define COL_STALE       0x6A3A0Eu
#define COL_CREDIT      0x76501Cu
#define COL_CLOCK       0xD98A2Eu
#define COL_BRAND       0xE09A3Cu
#define COL_RED         0xFF3A1Fu
#define COL_ARC_OFF     0x1B0E04u
#define COL_RED_OFF     0x3A1006u
#define COL_DOT         0xFFC45Cu
#define COL_DOT_OFF     0x2A1807u
#define COL_DOT_RED_OFF 0x3A0E07u

enum {
    LINK_IDLE = 0,
    LINK_OPENING,
    LINK_LIVE,
    LINK_ERROR
};

typedef struct {
    char oil[8];
    char water[8];
    char fuel[12];
    char range[8];
    char voltage[12];
    char rpm[8];
    char clock[8];
    int oil_ok;
    int water_ok;
    int fuel_ok;
    int range_ok;
    int voltage_ok;
    int rpm_ok;
    int clock_ok;
    uint32_t rpm_value;
    int rpm_live;
} ui_state_t;

static ui_state_t g_ui;
static lv_obj_t *g_overlay;
static lv_obj_t *g_error_label;

/* All fields are app-thread/job shared. Never call MOIP while holding lock. */
static struct {
    int visible;
    int link;
    int open_rc;
    int query_rc;
    uint8_t nrc;

    uint32_t rpm;
    uint32_t rpm_ms;
    int32_t oil_c;
    uint32_t oil_ms;
    int32_t water_c;
    uint32_t water_ms;
    uint32_t voltage_mv;
    uint32_t volt_ms;
    uint32_t fuel_tenths;
    uint32_t fuel_ms;

    uint32_t range_km;
    int range_ok;

    unsigned hour;
    unsigned minute;
    int clock_ok;
} g_state;

static sdata_moip_t g_moip;
static int g_moip_active;
static uint32_t g_last_ui_ms;

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int parse_u32_model(uint32_t id, const uint8_t *bytes, unsigned size,
                           uint32_t *value)
{
    if (!bytes || size != 8u || be32(bytes) != id)
        return 0;
    *value = be32(bytes + 4);
    return 1;
}

static int fresh(uint32_t stamp, uint32_t now)
{
    return stamp != 0u && (uint32_t)(now - stamp) <= DIAG_FRESH_MS;
}

static int is_visible(void)
{
    int on;
    cfw_lock();
    on = g_state.visible;
    cfw_unlock();
    return on;
}

/* ---------------- Dot-matrix drawing ---------------- */

static void led_cell(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                     int x, int y, int size, uint32_t color)
{
    lv_area_t area;
    dsc->bg_color = lv_color_hex(color);
    area.x1 = (lv_coord_t)x;
    area.y1 = (lv_coord_t)y;
    area.x2 = (lv_coord_t)(x + size - 1);
    area.y2 = (lv_coord_t)(y + size - 1);
    lv_draw_rect(dc, dsc, &area);
}

static int num_glyph_index(char ch)
{
    const char *p = AMBER_NUM_CHARS;
    int i = 0;
    while (p[i]) {
        if (p[i] == ch)
            return i;
        ++i;
    }
    return -1;
}

static int small_glyph_index(char ch)
{
    const char *p = AMBER_SMALL_CHARS;
    int i = 0;
    while (p[i]) {
        if (p[i] == ch)
            return i;
        ++i;
    }
    return -1;
}

static int num_text_width(const char *s, int cell, int gap, int spacing)
{
    int w = 0;
    int glyph_w = AMBER_NUM_COLS * cell + (AMBER_NUM_COLS - 1) * gap;
    int dot_w = 2 * cell + gap;
    while (*s) {
        if (*s == '.')
            w += dot_w + spacing;
        else
            w += glyph_w + spacing;
        ++s;
    }
    return w > spacing ? w - spacing : 0;
}

static void draw_num_text(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                         int x, int y, const char *text, int valid,
                         int cell, int gap, int spacing)
{
    int glyph_w = AMBER_NUM_COLS * cell + (AMBER_NUM_COLS - 1) * gap;
    int pitch_y = cell + gap;
    int dot_w = 2 * cell + gap;
    uint32_t on_color = valid ? COL_LED : COL_STALE;
    const char *s = text ? text : "--";

    while (*s) {
        char ch = *s++;
        int cx = x;

        if (ch == '.') {
            led_cell(dc, dsc, cx, y + (AMBER_NUM_ROWS - 1) * pitch_y,
                     cell, on_color);
            x += dot_w + spacing;
            continue;
        }

        int idx = num_glyph_index(ch);
        int row, col;
        for (row = 0; row < AMBER_NUM_ROWS; ++row) {
            uint8_t bits = (idx >= 0) ? amber_num_font[idx][row] : 0;
            for (col = 0; col < AMBER_NUM_COLS; ++col) {
                uint32_t color = COL_OFF;
                if (idx >= 0 && (bits & (1u << (AMBER_NUM_COLS - 1 - col))))
                    color = on_color;
                led_cell(dc, dsc,
                         cx + col * (cell + gap),
                         y + row * pitch_y,
                         cell, color);
            }
        }
        x += glyph_w + spacing;
    }
}

static int small_text_width(const char *s, int cell, int gap, int spacing)
{
    int glyph_w = AMBER_SMALL_COLS * cell + (AMBER_SMALL_COLS - 1) * gap;
    int n = (int)strlen(s);
    return n > 0 ? n * glyph_w + (n - 1) * spacing : 0;
}

static void draw_small_text(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                            int x, int y, const char *text,
                            int cell, int gap, int spacing, uint32_t color)
{
    int glyph_w = AMBER_SMALL_COLS * cell + (AMBER_SMALL_COLS - 1) * gap;
    int pitch_y = cell + gap;
    const char *s = text ? text : "";

    while (*s) {
        char ch = *s++;
        int idx = small_glyph_index(ch);
        int row, col;
        for (row = 0; row < AMBER_SMALL_ROWS; ++row) {
            uint8_t bits = (idx >= 0) ? amber_small_font[idx][row] : 0;
            for (col = 0; col < AMBER_SMALL_COLS; ++col) {
                if (bits & (1u << (AMBER_SMALL_COLS - 1 - col))) {
                    led_cell(dc, dsc,
                             x + col * (cell + gap),
                             y + row * pitch_y,
                             cell, color);
                }
            }
        }
        x += glyph_w + spacing;
    }
}

static void draw_right_num(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                           int right_x, int y, const char *text, int valid,
                           int cell, int gap, int spacing)
{
    int w = num_text_width(text, cell, gap, spacing);
    draw_num_text(dc, dsc, right_x - w, y, text, valid,
                  cell, gap, spacing);
}

static void draw_brand_text(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                            int x, int y, const char *text,
                            int cell, int gap, int spacing)
{
    int glyph_w = AMBER_NUM_COLS * cell + (AMBER_NUM_COLS - 1) * gap;
    int pitch_y = cell + gap;

    while (*text) {
        char ch = *text++;
        int idx = num_glyph_index(ch);
        int row, col;

        for (row = 0; row < AMBER_NUM_ROWS; ++row) {
            uint8_t bits = (idx >= 0) ? amber_num_font[idx][row] : 0;
            for (col = 0; col < AMBER_NUM_COLS; ++col) {
                if (bits & (1u << (AMBER_NUM_COLS - 1 - col))) {
                    led_cell(dc, dsc,
                             x + col * (cell + gap),
                             y + row * pitch_y,
                             cell, COL_BRAND);
                }
            }
        }
        x += glyph_w + spacing;
    }
}

static void draw_tach(lv_draw_ctx_t *dc, lv_draw_rect_dsc_t *dsc,
                      uint32_t rpm, int live)
{
    lv_draw_rect_dsc_t dot_dsc;
    unsigned lit;
    unsigned i;

    lit = live ? (rpm * AMBER_BAR_COUNT + AMBER_RPM_MAX / 2u) / AMBER_RPM_MAX
               : 0u;
    if (lit > AMBER_BAR_COUNT)
        lit = AMBER_BAR_COUNT;

    for (i = 0; i < AMBER_BAR_COUNT; ++i) {
        int x1 = amber_bar_x1[i];
        int y1 = amber_bar_y1[i];
        int x2 = amber_bar_x2[i];
        int y2 = amber_bar_y2[i];
        int dx = x2 - x1;
        int dy = y2 - y1;
        int adx = dx < 0 ? -dx : dx;
        int ady = dy < 0 ? -dy : dy;
        int major = adx > ady ? adx : ady;
        int steps = major / 5 + 1;
        int red = i >= AMBER_RED_START_INDEX;
        uint32_t color;
        int k;

        if (i < lit)
            color = red ? COL_RED : COL_LED;
        else
            color = red ? COL_RED_OFF : COL_ARC_OFF;

        /* Overlapping square cells approximate each rotated bar while only
         * using the rect draw path already proven on B1009/CFW 0.12.0. */
        for (k = 0; k <= steps; ++k) {
            int cx = x1 + dx * k / steps;
            int cy = y1 + dy * k / steps;
            led_cell(dc, dsc,
                     cx - AMBER_BAR_WIDTH / 2,
                     cy - AMBER_BAR_WIDTH / 2,
                     AMBER_BAR_WIDTH, color);
        }
    }

    lv_draw_rect_dsc_init(&dot_dsc);
    dot_dsc.bg_opa = LV_OPA_COVER;
    dot_dsc.border_width = 0;
    dot_dsc.radius = LV_RADIUS_CIRCLE;

    for (i = 0; i < AMBER_DOT_COUNT; ++i) {
        int red = i >= AMBER_DOT_RED_FIRST;
        int on = live && rpm >= (uint32_t)amber_dot_rpm[i];
        uint32_t color;
        int r = 9;
        lv_area_t area;

        if (on)
            color = red ? COL_RED : COL_DOT;
        else
            color = red ? COL_DOT_RED_OFF : COL_DOT_OFF;

        dot_dsc.bg_color = lv_color_hex(color);
        area.x1 = (lv_coord_t)(amber_dot_x[i] - r);
        area.y1 = (lv_coord_t)(amber_dot_y[i] - r);
        area.x2 = (lv_coord_t)(amber_dot_x[i] + r - 1);
        area.y2 = (lv_coord_t)(amber_dot_y[i] + r - 1);
        lv_draw_rect(dc, &dot_dsc, &area);
    }
}

static void amber_draw_cb(lv_event_t *e)
{
    lv_draw_ctx_t *dc = lv_event_get_draw_ctx(e);
    lv_draw_rect_dsc_t dsc;

    if (!dc)
        return;

    lv_draw_rect_dsc_init(&dsc);
    dsc.bg_opa = LV_OPA_COVER;
    dsc.radius = 0;
    dsc.border_width = 0;

    /* Dynamic tach arc and shift lamps first; text overlays the lower field. */
    draw_tach(dc, &dsc, g_ui.rpm_value, g_ui.rpm_live);

    /* Top-left model mark. */
    draw_brand_text(dc, &dsc, 42, 38, "Z4", 4, 1, 6);

    /* Central temperatures. */
    draw_num_text(dc, &dsc, 350, 238, g_ui.oil, g_ui.oil_ok, 11, 2, 12);
    draw_num_text(dc, &dsc, 756, 238, g_ui.water, g_ui.water_ok, 11, 2, 12);

    /* Bottom-left fuel and clock (the unused KM/range line is replaced). */
    draw_num_text(dc, &dsc, 38, 346, g_ui.fuel, g_ui.fuel_ok, 5, 1, 4);
    draw_num_text(dc, &dsc, 38, 408, g_ui.clock, g_ui.clock_ok, 5, 1, 4);

    /* Bottom-right voltage/RPM, right aligned to the baked unit labels. */
    draw_right_num(dc, &dsc, 1146, 346, g_ui.voltage, g_ui.voltage_ok,
                   5, 1, 4);
    draw_right_num(dc, &dsc, 1146, 408, g_ui.rpm, g_ui.rpm_ok,
                   5, 1, 4);

    /* Author credit is centered independently on the bottom line. */
    {
        const char *credit = "MADE BY BLACKY";
        int credit_w = small_text_width(credit, 2, 1, 3);
        int x = (AMBER_BG_W - credit_w) / 2;
        draw_small_text(dc, &dsc, x, 452, credit, 2, 1, 3, COL_CREDIT);
    }
}

/* ---------------- Decoders and MOIP worker ---------------- */

static void decode_dme_4000(const sdata_diag_frame_t *rsp, uint32_t now)
{
    const uint8_t *b;
    uint32_t rpm;
    int32_t t;

    if (!rsp || rsp->size < 31u)
        return;
    b = rsp->bytes;
    if (b[0] != 0x62u || b[1] != 0x40u || b[2] != 0x00u)
        return;

    cfw_lock();

    rpm = ((uint32_t)b[10] << 8) | b[11];
    if (rpm <= 9000u) {
        g_state.rpm = rpm;
        g_state.rpm_ms = now;
    }

    if (b[19] != 0xFFu) {
        t = ((int32_t)b[19] * 3) / 4 - 48;
        if (t >= -40 && t <= 150) {
            g_state.water_c = t;
            g_state.water_ms = now;
        }
    }

    if (b[30] != 0xFFu) {
        t = ((int32_t)b[30] * 3) / 4 - 48;
        if (t >= -40 && t <= 170) {
            g_state.oil_c = t;
            g_state.oil_ms = now;
        }
    }

    cfw_unlock();
}

static void decode_voltage(const sdata_diag_frame_t *rsp, uint32_t now)
{
    const uint8_t *b;
    uint32_t mv;

    if (!rsp || rsp->size < 4u)
        return;
    b = rsp->bytes;
    if (b[0] != 0x61u || b[1] != 0x21u)
        return;

    mv = ((uint32_t)b[2] << 8) | b[3];
    if (mv < 9000u || mv > 16500u)
        return;

    cfw_lock();
    g_state.voltage_mv = mv;
    g_state.volt_ms = now;
    cfw_unlock();
}

static void decode_fuel(const sdata_diag_frame_t *rsp, uint32_t now)
{
    const uint8_t *b;
    uint32_t raw;
    uint32_t tenths;

    if (!rsp || rsp->size < 10u)
        return;
    b = rsp->bytes;
    if (b[0] != 0x61u || b[1] != 0x0Au)
        return;

    raw = ((uint32_t)b[8] << 8) | b[9];
    /* SportData: internal 0.1 L = raw * 10 / 128. */
    tenths = raw * 10u / 128u;
    if (tenths > 1000u)
        return;

    cfw_lock();
    g_state.fuel_tenths = tenths;
    g_state.fuel_ms = now;
    cfw_unlock();
}

static int diag_query(uint8_t ecu, const uint8_t *req, size_t len,
                      sdata_diag_frame_t *rsp, uint8_t *nrc)
{
    return sdata_diag_query(&g_moip, (const sdata_moip_cfg_t *)0,
                            ecu, req, len, rsp, nrc, 1000u, 2500u);
}

static void set_link(int link, int open_rc, int query_rc, uint8_t nrc)
{
    cfw_lock();
    g_state.link = link;
    g_state.open_rc = open_rc;
    g_state.query_rc = query_rc;
    g_state.nrc = nrc;
    cfw_unlock();
}

static void close_moip(void)
{
    if (g_moip_active) {
        sdata_moip_request_abort(&g_moip);
        sdata_moip_close(&g_moip);
        g_moip_active = 0;
    }
}

static void amber_worker(void *arg)
{
    static const uint8_t req_dme_block[] = { 0x22u, 0x40u, 0x00u };
    static const uint8_t req_voltage[]   = { 0x21u, 0x21u };
    static const uint8_t req_fuel[]      = { 0x21u, 0x0Au };
    sdata_diag_frame_t rsp;
    uint32_t last_poll = 0u;

    (void)arg;
    memset(&rsp, 0, sizeof(rsp));
    sdata_moip_init(&g_moip);

    while (!cfw_job_cancelled()) {
        if (!is_visible()) {
            close_moip();
            set_link(LINK_IDLE, 0, 0, 0u);
            cfw_sleep_ms(150u);
            continue;
        }

        if (!g_moip_active) {
            sdata_moip_cfg_t cfg;
            uint32_t deadline;
            int rc;

            memset(&cfg, 0, sizeof(cfg));
            cfg.port = SDATA_MOIP_DEFAULT_PORT;
            cfg.tester = SDATA_MOIP_DEFAULT_TESTER;
            cfg.settle_ms = 2000u;
            cfg.use_qnx_channel = 1;
            cfg.qnx_rx_name = "mtp03-out";
            cfg.qnx_tx_name = "mtp03-in";
            cfg.auto_pick_preferred = 1;

            set_link(LINK_OPENING, 0, 0, 0u);
            deadline = sdata_clock_ms() + OPEN_DEADLINE;
            rc = sdata_moip_open(&g_moip, &cfg, deadline);
            if (rc != 0) {
                g_moip_active = 0;
                set_link(LINK_ERROR, rc, 0, 0u);
                cfw_sleep_ms(1800u);
                continue;
            }

            g_moip_active = 1;
            sdata_moip_clear_abort(&g_moip);
            set_link(LINK_LIVE, 0, 0, 0u);
        }

        if ((uint32_t)(cfw_time_ms() - last_poll) >= POLL_SLICE_MS) {
            uint8_t nrc = 0u;
            int qr;

            last_poll = cfw_time_ms();

            qr = diag_query(0x12u, req_dme_block, sizeof(req_dme_block),
                            &rsp, &nrc);
            if (qr == 0) {
                decode_dme_4000(&rsp, cfw_time_ms());
                set_link(LINK_LIVE, 0, 0, 0u);
            } else if (qr < 0) {
                set_link(LINK_ERROR, 0, qr, nrc);
                close_moip();
                cfw_sleep_ms(1200u);
                continue;
            }

            if (!cfw_job_cancelled() && is_visible()) {
                qr = diag_query(0x60u, req_voltage, sizeof(req_voltage),
                                &rsp, &nrc);
                if (qr == 0) {
                    decode_voltage(&rsp, cfw_time_ms());
                } else if (qr < 0) {
                    set_link(LINK_ERROR, 0, qr, nrc);
                    close_moip();
                    cfw_sleep_ms(1200u);
                    continue;
                }
            }

            if (!cfw_job_cancelled() && is_visible()) {
                qr = diag_query(0x60u, req_fuel, sizeof(req_fuel),
                                &rsp, &nrc);
                if (qr == 0) {
                    decode_fuel(&rsp, cfw_time_ms());
                } else if (qr < 0) {
                    set_link(LINK_ERROR, 0, qr, nrc);
                    close_moip();
                    cfw_sleep_ms(1200u);
                    continue;
                }
            }
        }

        /* Slice the wait so leaving the page releases the session quickly. */
        {
            int i;
            for (i = 0; i < 8 && !cfw_job_cancelled(); ++i) {
                cfw_sleep_ms(100u);
                if (!is_visible())
                    break;
            }
        }
    }

    close_moip();
}

/* ---------------- UI state update ---------------- */

static void format_tenths(char *out, size_t n, uint32_t tenths)
{
    snprintf(out, n, "%lu.%lu",
             (unsigned long)(tenths / 10u),
             (unsigned long)(tenths % 10u));
}

static void refresh_ui(uint32_t now)
{
    static char last_signature[768];
    char signature[768];
    char status[96];
    ui_state_t next;
    int link, open_rc, query_rc;
    uint8_t nrc;
    int rpm_ok, oil_ok, water_ok, volt_ok, fuel_ok, range_ok, clock_ok;
    uint32_t rpm, voltage_mv, fuel_tenths, range_km;
    int32_t oil_c, water_c;
    unsigned hh, mm;

    if (!g_overlay)
        return;

    cfw_lock();
    link = g_state.link;
    open_rc = g_state.open_rc;
    query_rc = g_state.query_rc;
    nrc = g_state.nrc;

    rpm_ok = fresh(g_state.rpm_ms, now);
    oil_ok = fresh(g_state.oil_ms, now);
    water_ok = fresh(g_state.water_ms, now);
    volt_ok = fresh(g_state.volt_ms, now);
    fuel_ok = fresh(g_state.fuel_ms, now);
    range_ok = g_state.range_ok;
    clock_ok = g_state.clock_ok;

    rpm = g_state.rpm;
    oil_c = g_state.oil_c;
    water_c = g_state.water_c;
    voltage_mv = g_state.voltage_mv;
    fuel_tenths = g_state.fuel_tenths;
    range_km = g_state.range_km;
    hh = g_state.hour;
    mm = g_state.minute;
    cfw_unlock();

    memset(&next, 0, sizeof(next));
    next.oil_ok = oil_ok;
    next.water_ok = water_ok;
    next.fuel_ok = fuel_ok;
    next.range_ok = range_ok;
    next.voltage_ok = volt_ok;
    next.rpm_ok = rpm_ok;
    next.clock_ok = clock_ok;
    next.rpm_value = rpm;
    next.rpm_live = rpm_ok;

    if (oil_ok)
        snprintf(next.oil, sizeof(next.oil), "%ld", (long)oil_c);
    else
        snprintf(next.oil, sizeof(next.oil), "--");

    if (water_ok)
        snprintf(next.water, sizeof(next.water), "%ld", (long)water_c);
    else
        snprintf(next.water, sizeof(next.water), "--");

    if (fuel_ok)
        format_tenths(next.fuel, sizeof(next.fuel), fuel_tenths);
    else
        snprintf(next.fuel, sizeof(next.fuel), "--.-");

    if (range_ok)
        snprintf(next.range, sizeof(next.range), "%lu",
                 (unsigned long)range_km);
    else
        snprintf(next.range, sizeof(next.range), "---");

    if (volt_ok) {
        uint32_t tenths = (voltage_mv + 50u) / 100u;
        snprintf(next.voltage, sizeof(next.voltage), "%lu.%lu",
                 (unsigned long)(tenths / 10u),
                 (unsigned long)(tenths % 10u));
    } else {
        snprintf(next.voltage, sizeof(next.voltage), "--.-");
    }

    if (rpm_ok)
        snprintf(next.rpm, sizeof(next.rpm), "%lu", (unsigned long)rpm);
    else
        snprintf(next.rpm, sizeof(next.rpm), "----");

    if (clock_ok)
        snprintf(next.clock, sizeof(next.clock), "%02u:%02u", hh, mm);
    else
        snprintf(next.clock, sizeof(next.clock), "--:--");

    if (link == LINK_ERROR) {
        if (nrc != 0u)
            snprintf(status, sizeof(status),
                     "DIAG NRC %02X  QR=%d", nrc, query_rc);
        else
            snprintf(status, sizeof(status),
                     "MTP03 FAIL %d/QR %d", open_rc, query_rc);
    } else if (link == LINK_OPENING) {
        snprintf(status, sizeof(status), "CONNECTING MTP03...");
    } else if (link == LINK_IDLE) {
        status[0] = '\0';
    } else if (!rpm_ok && !oil_ok && !water_ok && !volt_ok && !fuel_ok) {
        snprintf(status, sizeof(status), "WAITING FOR MSV80 / KOMBI");
    } else {
        status[0] = '\0';
    }

    snprintf(signature, sizeof(signature),
             "%s|%s|%s|%s|%s|%s|%s|%d%d%d%d%d%d|%s",
             next.oil, next.water, next.fuel, next.range,
             next.voltage, next.rpm, next.clock,
             oil_ok, water_ok, fuel_ok, range_ok, volt_ok, rpm_ok,
             status);

    if (strcmp(signature, last_signature) == 0)
        return;

    strncpy(last_signature, signature, sizeof(last_signature) - 1u);
    last_signature[sizeof(last_signature) - 1u] = '\0';
    g_ui = next;

    if (g_error_label) {
        lv_label_set_text(g_error_label, status);
        lv_obj_set_style_text_color(
            g_error_label,
            lv_color_hex((link == LINK_ERROR) ? COL_RED : COL_STALE), 0);
    }

    lv_obj_invalidate(g_overlay);
}

static int open_screen(CicFwUi *ui, int width, int height)
{
    lv_obj_t *screen;
    lv_obj_t *bg;

    (void)ui;
    (void)width;
    (void)height;

    screen = lv_scr_act();
    lv_obj_set_style_bg_color(screen, lv_color_hex(0x050300u), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(screen, 0, 0);
    lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    bg = lv_img_create(screen);
    lv_img_set_src(bg, &amber_bg_dsc);
    lv_obj_set_pos(bg, 0, 0);
    lv_obj_clear_flag(bg, LV_OBJ_FLAG_SCROLLABLE);

    g_overlay = lv_obj_create(screen);
    lv_obj_set_pos(g_overlay, 0, 0);
    lv_obj_set_size(g_overlay, AMBER_BG_W, AMBER_BG_H);
    lv_obj_set_style_bg_opa(g_overlay, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_overlay, 0, 0);
    lv_obj_set_style_pad_all(g_overlay, 0, 0);
    lv_obj_clear_flag(g_overlay,
                      LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(g_overlay, amber_draw_cb, LV_EVENT_DRAW_MAIN, NULL);

    g_error_label = lv_label_create(screen);
    lv_obj_set_pos(g_error_label, 0, 6);
    lv_obj_set_width(g_error_label, AMBER_BG_W);
    lv_obj_set_style_text_align(g_error_label, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(g_error_label, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(g_error_label, lv_color_hex(COL_RED), 0);
    lv_label_set_text(g_error_label, "");

    cfw_lock();
    g_state.visible = 1;
    cfw_unlock();

    memset(&g_ui, 0, sizeof(g_ui));
    snprintf(g_ui.oil, sizeof(g_ui.oil), "--");
    snprintf(g_ui.water, sizeof(g_ui.water), "--");
    snprintf(g_ui.fuel, sizeof(g_ui.fuel), "--.-");
    snprintf(g_ui.range, sizeof(g_ui.range), "---");
    snprintf(g_ui.voltage, sizeof(g_ui.voltage), "--.-");
    snprintf(g_ui.rpm, sizeof(g_ui.rpm), "----");
    snprintf(g_ui.clock, sizeof(g_ui.clock), "--:--");
    lv_obj_invalidate(g_overlay);
    refresh_ui(cfw_time_ms());
    return 0;
}

static void on_visible(int on)
{
    cfw_lock();
    g_state.visible = on ? 1 : 0;
    cfw_unlock();

    if (!on)
        sdata_moip_request_abort(&g_moip);
}

static int on_start(void)
{
    cfw_job(amber_worker, NULL, NULL);
    return 0;
}

static void on_stop(void)
{
    cfw_lock();
    g_state.visible = 0;
    cfw_unlock();
    sdata_moip_request_abort(&g_moip);
}

static void on_tick(uint32_t elapsed_ms)
{
    uint32_t now;
    (void)elapsed_ms;

    now = cfw_time_ms();
    if (g_last_ui_ms != 0u && (uint32_t)(now - g_last_ui_ms) < 200u)
        return;
    g_last_ui_ms = now;
    refresh_ui(now);
}

static int on_key(const CicFwKeyEventV1 *key)
{
    if (key && key->key == CICFW_KEY_BACK && key->pressed) {
        cfw_exit();
        return 1;
    }
    return 0;
}

static void on_data(uint32_t id, const uint8_t *bytes, unsigned size)
{
    uint32_t value;

    if (id == MODEL_TANKRANGE) {
        if (parse_u32_model(id, bytes, size, &value)) {
            cfw_lock();
            g_state.range_km = value;
            g_state.range_ok = 1;
            cfw_unlock();
        }
    } else if (id == MODEL_DATETIME) {
        if (bytes && size >= 10u && be32(bytes) == MODEL_DATETIME) {
            unsigned day = bytes[4];
            unsigned month = bytes[5];
            unsigned year = ((unsigned)bytes[6] << 8) | bytes[7];
            unsigned hour = bytes[8];
            unsigned minute = bytes[9];

            if (day >= 1u && day <= 31u && month >= 1u && month <= 12u &&
                year >= 2000u && year <= 2100u && hour < 24u && minute < 60u) {
                cfw_lock();
                g_state.hour = hour;
                g_state.minute = minute;
                g_state.clock_ok = 1;
                cfw_unlock();
            }
        }
    }
}

static const CfwApp app = {
    .abi = CFW_APP_ABI,
    .struct_size = sizeof(CfwApp),
    .flags = CFW_APP_OWN_UI,
    .data_mask = CICFW_DATA_ALL,
    .contract = CICFW_UI_CONTRACT,
    .start = on_start,
    .stop = on_stop,
    .open = open_screen,
    .visible = on_visible,
    .key = on_key,
    .tick = on_tick,
    .data = on_data
};

const CfwApp *cfw_app_query(void)
{
    return &app;
}
