/**
 * @file ui.cpp
 * @brief LVGL v9 UI implementation for goTapFirmware.
 *
 * Screen 1 – Idle  : logo + beer name / ABV / volume (or empty-tap icon).
 * Screen 2 – Pour  : modal overlay with 4 size buttons + cancel.
 *
 * LVGL is NOT thread-safe. All UI calls must happen from the Arduino main loop.
 */

#include "ui.h"
#include "api_client.h"
#include "settings.h"
#include "version.h"

#include <Arduino.h>
#include <cstring>

#ifndef OTA_DEFAULT_BRANCH
#define OTA_DEFAULT_BRANCH "main"
#endif
#include <lvgl.h>
#include "network.h"
#include "gotap_config.h"
#include "logo_dimensions.h"

// ------------------------------------------------------------------
// Internal state
// ------------------------------------------------------------------
static lv_obj_t* g_screenIdle  = nullptr;
static lv_obj_t* g_screenPour  = nullptr;
static lv_obj_t* g_screenConfig= nullptr;
static TapData   g_currentData = {};
static TapList   g_tapList     = {};

static lv_obj_t* g_tapListContainer = nullptr;
static lv_obj_t* g_btnMain = nullptr;
static lv_obj_t* g_btnDev = nullptr;

// Idle screen elements for issue #9
static lv_obj_t* g_labelTapTitle = nullptr;
static lv_obj_t* g_iconBranch = nullptr;

static uint32_t g_nextRefresh;
static lv_obj_t* g_networkNotice;
static uint32_t g_noticeExpiry;
static bool g_pourPending;
static bool g_fresh;
static bool g_offline;

static void notice(const char* text, uint32_t duration = 3500) {
    lv_label_set_text(g_networkNotice, text);
    lv_obj_remove_flag(g_networkNotice, LV_OBJ_FLAG_HIDDEN);
    g_noticeExpiry = millis() + duration;
}

// Idle-screen widgets
static lv_obj_t* g_logoContainer = nullptr;
static lv_obj_t* g_imgLogo       = nullptr;
static lv_obj_t* g_labelName     = nullptr;
static lv_obj_t* g_labelAbv    = nullptr;
static lv_obj_t* g_labelVolume = nullptr;
static lv_obj_t* g_logoFallback = nullptr;
static lv_obj_t* g_labelEmpty  = nullptr;

// LVGL v9 image descriptor + PSRAM buffer for downloaded logo
static lv_image_dsc_t g_logoDsc       = {};
static uint8_t*       g_logoBuffer    = nullptr;


// ------------------------------------------------------------------
// Colour palette (Tæsse ØlVerksted)
// ------------------------------------------------------------------
#define COL_BG      lv_color_make(0x2B, 0x2D, 0x30)
#define COL_ACCENT  lv_color_make(0xF3, 0x9C, 0x12)
#define COL_WHITE   lv_color_make(0xFF, 0xFF, 0xFF)
#define COL_GREEN   lv_color_make(0x2E, 0xCC, 0x71)
#define COL_BTN_BG  lv_color_make(0x3B, 0x3D, 0x40)
#define COL_CANCEL  lv_color_make(0x80, 0x20, 0x20)
#define COL_GREY    lv_color_make(0xA0, 0xA0, 0xA0)

// ------------------------------------------------------------------
// Forward declarations
// ------------------------------------------------------------------
static void buildIdleScreen();
static void buildPourScreen();
static void buildConfigScreen();
static void logoTapCb(lv_event_t* e);
static void pourBtnCb(lv_event_t* e);
static void cancelBtnCb(lv_event_t* e);
static void settingsBtnCb(lv_event_t* e);
static void tapSelectedCb(lv_event_t* e);
static void cancelConfigBtnCb(lv_event_t* e);
static void rebootBtnCb(lv_event_t* e);
static void branchMainCb(lv_event_t* e);
static void branchDevCb(lv_event_t* e);
static void confirmTimerCb(lv_timer_t* t);
static bool installLogo(uint8_t* bytes, size_t length);

// ------------------------------------------------------------------
// Public
// ------------------------------------------------------------------

void uiInit() {
    g_screenIdle = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(g_screenIdle, COL_BG, 0);

    g_screenPour = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(g_screenPour, COL_BG, 0);

    g_screenConfig = lv_obj_create(nullptr);
    lv_obj_set_style_bg_color(g_screenConfig, COL_BG, 0);

    buildIdleScreen();
    buildPourScreen();
    buildConfigScreen();

    lv_screen_load(g_screenIdle);
    g_networkNotice = lv_label_create(lv_layer_top());
    lv_obj_set_style_bg_color(g_networkNotice, COL_BG, 0);
    lv_obj_set_style_bg_opa(g_networkNotice, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(g_networkNotice, COL_WHITE, 0);
    lv_obj_set_style_pad_all(g_networkNotice, 8, 0);
    lv_obj_align(g_networkNotice, LV_ALIGN_BOTTOM_MID, 0, -8);
    g_nextRefresh = millis();
    notice("Kobler til ...");
}

void uiShowIdle(const TapData& data) {
    if (&data != &g_currentData) g_currentData = data;

    // Oppdater overskrift med kran-nummer (issue #9)
    char titleBuf[32];
    const char* tapId = settingsGetTapId();
    snprintf(titleBuf, sizeof(titleBuf), "Kran %s", tapId);
    lv_label_set_text(g_labelTapTitle, titleBuf);

    // Oppdater branch-ikon (issue #9)
    const char* branch = settingsGetTargetBranch();
    if (strcmp(branch, "development") == 0) {
        lv_label_set_text(g_iconBranch, LV_SYMBOL_WARNING " DEV");
        lv_obj_set_style_text_color(g_iconBranch, lv_color_make(0xF3, 0x9C, 0x12), 0);
    } else {
        lv_label_set_text(g_iconBranch, LV_SYMBOL_OK " MAIN");
        lv_obj_set_style_text_color(g_iconBranch, lv_color_make(0x2E, 0xCC, 0x71), 0);
    }

    if (data.isEmpty) {
        lv_obj_add_flag(g_logoContainer, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_labelName,   LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_labelAbv,    LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(g_labelVolume, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_labelEmpty, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(g_labelEmpty, LV_OBJ_FLAG_HIDDEN);

        lv_obj_remove_flag(g_logoContainer, LV_OBJ_FLAG_HIDDEN);
        if (g_logoBuffer) lv_obj_add_flag(g_logoFallback, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(g_logoFallback, LV_OBJ_FLAG_HIDDEN);

        // Text labels
        lv_label_set_text(g_labelName, data.beerName);

        char buf[32];
        snprintf(buf, sizeof(buf), "%.1f%% ABV", data.abv);
        lv_label_set_text(g_labelAbv, buf);

        snprintf(buf, sizeof(buf), "%.1f L igjen", data.remainingLiters);
        lv_label_set_text(g_labelVolume, buf);

        lv_obj_remove_flag(g_labelName,   LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_labelAbv,    LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(g_labelVolume, LV_OBJ_FLAG_HIDDEN);
    }

    if (lv_screen_active() != g_screenIdle) {
        lv_screen_load_anim(g_screenIdle, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
    }
}

void uiShowPourSelector(const TapData& data) {
    if (&data != &g_currentData) g_currentData = data;
    lv_screen_load_anim(g_screenPour, LV_SCR_LOAD_ANIM_MOVE_TOP, 200, 0, false);
}

void uiShowConfirmation() {
    lv_obj_t* overlay = lv_obj_create(g_screenIdle);
    lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(overlay, COL_GREEN, 0);
    lv_obj_set_style_bg_opa(overlay, LV_OPA_80, 0);
    lv_obj_set_style_border_width(overlay, 0, 0);
    lv_obj_center(overlay);

    lv_obj_t* lbl = lv_label_create(overlay);
    lv_label_set_text(lbl, LV_SYMBOL_OK "  Registrert!");
    lv_obj_set_style_text_font(lbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(lbl, COL_WHITE, 0);
    lv_obj_center(lbl);

    lv_timer_create(confirmTimerCb, 2000, overlay);
    lv_screen_load_anim(g_screenIdle, LV_SCR_LOAD_ANIM_FADE_IN, 200, 0, false);
}

// ------------------------------------------------------------------
// Called only on the LVGL task, after ownership transfers from the worker.
static bool installLogo(uint8_t* bytes, size_t length) {
    lv_obj_add_flag(g_logoContainer, LV_OBJ_FLAG_HIDDEN);
    if (g_logoBuffer) {
        lv_image_set_src(g_imgLogo, nullptr);
        lv_image_cache_drop(&g_logoDsc);
        free(g_logoBuffer);
        g_logoBuffer = nullptr;
    }
    if (!bytes) return false;
    int32_t width = 0, height = 0;
    bool png = getPngSize(bytes, length, &width, &height);
    if ((!png && !getJpegSize(bytes, length, &width, &height)) ||
        width <= 0 || height <= 0 || width > 2048 || height > 2048) {
        free(bytes);
        return false;
    }
    g_logoBuffer = bytes;
    g_logoDsc = {};
    g_logoDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    g_logoDsc.header.cf = png ? LV_COLOR_FORMAT_RAW_ALPHA : LV_COLOR_FORMAT_RAW;
    g_logoDsc.header.w = width;
    g_logoDsc.header.h = height;
    g_logoDsc.data_size = length;
    g_logoDsc.data = bytes;
    lv_image_set_src(g_imgLogo, &g_logoDsc);
    return true;
}

// Private: Build screens
// ------------------------------------------------------------------
static void buildIdleScreen() {
    // --- Issue #9: Overskrift med kran-navn og branch-ikon ---
    // Overskrift (topp, sentrert)
    g_labelTapTitle = lv_label_create(g_screenIdle);
    lv_label_set_text(g_labelTapTitle, "Kran 2");
    lv_obj_set_style_text_font(g_labelTapTitle, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_labelTapTitle, COL_ACCENT, 0);
    lv_obj_align(g_labelTapTitle, LV_ALIGN_TOP_MID, 0, 15);

    // Branch-ikon (venstre side, ved overskrift)
    g_iconBranch = lv_label_create(g_screenIdle);
    const char* branch = settingsGetTargetBranch();
    if (strcmp(branch, "development") == 0) {
        lv_label_set_text(g_iconBranch, LV_SYMBOL_WARNING " DEV");  // Advarsel-ikon for dev
    } else {
        lv_label_set_text(g_iconBranch, LV_SYMBOL_OK " MAIN");      // Hake-ikon for main
    }
    lv_obj_set_style_text_font(g_iconBranch, &lv_font_montserrat_20, 0);
    if (strcmp(branch, "development") == 0) {
        lv_obj_set_style_text_color(g_iconBranch, lv_color_make(0xF3, 0x9C, 0x12), 0);  // Oransje for dev
    } else {
        lv_obj_set_style_text_color(g_iconBranch, lv_color_make(0x2E, 0xCC, 0x71), 0);  // Grønn for main
    }
    lv_obj_align(g_iconBranch, LV_ALIGN_TOP_LEFT, 15, 20);
    // --- Slutt issue #9 ---

    g_logoContainer = lv_obj_create(g_screenIdle);
    lv_obj_set_size(g_logoContainer, 300, 300);
    lv_obj_set_style_radius(g_logoContainer, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_clip_corner(g_logoContainer, true, 0);
    lv_obj_set_style_border_width(g_logoContainer, 0, 0);
    lv_obj_clear_flag(g_logoContainer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_align(g_logoContainer, LV_ALIGN_CENTER, 0, -120);
    lv_obj_add_flag(g_logoContainer, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(g_logoContainer, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_logoContainer, logoTapCb, LV_EVENT_CLICKED, nullptr);

    g_logoFallback = lv_label_create(g_logoContainer);
    lv_label_set_text(g_logoFallback, "Registrer tapping");
    lv_obj_center(g_logoFallback);
    g_imgLogo = lv_image_create(g_logoContainer);
    lv_obj_center(g_imgLogo);

    g_labelName = lv_label_create(g_screenIdle);
    lv_obj_set_style_text_font(g_labelName, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(g_labelName, COL_WHITE, 0);
    lv_obj_set_style_text_align(g_labelName, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(g_labelName, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(g_labelName, 440);
    lv_obj_align(g_labelName, LV_ALIGN_BOTTOM_MID, 0, -220);
    lv_obj_add_flag(g_labelName, LV_OBJ_FLAG_HIDDEN);

    g_labelAbv = lv_label_create(g_screenIdle);
    lv_obj_set_style_text_font(g_labelAbv, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_labelAbv, COL_ACCENT, 0);
    lv_obj_align(g_labelAbv, LV_ALIGN_BOTTOM_MID, -110, -160);
    lv_obj_add_flag(g_labelAbv, LV_OBJ_FLAG_HIDDEN);

    g_labelVolume = lv_label_create(g_screenIdle);
    lv_obj_set_style_text_font(g_labelVolume, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_labelVolume, COL_WHITE, 0);
    lv_obj_align(g_labelVolume, LV_ALIGN_BOTTOM_MID, 110, -160);
    lv_obj_add_flag(g_labelVolume, LV_OBJ_FLAG_HIDDEN);

    g_labelEmpty = lv_label_create(g_screenIdle);
    lv_label_set_text(g_labelEmpty, LV_SYMBOL_WARNING "\n\nTom kran");
    lv_obj_set_style_text_font(g_labelEmpty, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(g_labelEmpty, COL_ACCENT, 0);
    lv_obj_set_style_text_align(g_labelEmpty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_center(g_labelEmpty);
    lv_obj_add_flag(g_labelEmpty, LV_OBJ_FLAG_HIDDEN);

    lv_obj_t* hint = lv_label_create(g_screenIdle);
    lv_label_set_text(hint, "Trykk paa logo for aa registrere tapping");
    lv_obj_set_style_text_font(hint, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(hint, COL_GREY, 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_MID, 0, -20);

    lv_obj_t* settingsBtn = lv_button_create(g_screenIdle);
    lv_obj_set_size(settingsBtn, 60, 60);
    lv_obj_align(settingsBtn, LV_ALIGN_TOP_RIGHT, -10, 10);
    lv_obj_set_style_bg_color(settingsBtn, COL_BTN_BG, 0);
    lv_obj_set_style_radius(settingsBtn, 8, 0);
    lv_obj_add_event_cb(settingsBtn, settingsBtnCb, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* settingsLbl = lv_label_create(settingsBtn);
    lv_label_set_text(settingsLbl, LV_SYMBOL_SETTINGS);
    lv_obj_set_style_text_font(settingsLbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(settingsLbl, COL_WHITE, 0);
    lv_obj_center(settingsLbl);
}

static void buildPourScreen() {
    lv_obj_t* title = lv_label_create(g_screenPour);
    lv_label_set_text(title, "Velg stoerrelse");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(title, COL_WHITE, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 30);

    static const float  pourSizes[]  = {0.25f, 0.33f, 0.44f, 0.50f};
    static const char*  pourLabels[] = {"0,25 L", "0,33 L", "0,44 L", "0,50 L"};

    const int btnW = 400, btnH = 100, gapY = 20;
    for (int i = 0; i < 4; i++) {
        int yPos = -120 + i * (btnH + gapY);

        lv_obj_t* btn = lv_button_create(g_screenPour);
        lv_obj_set_size(btn, btnW, btnH);
        lv_obj_align(btn, LV_ALIGN_CENTER, 0, yPos);
        lv_obj_set_style_bg_color(btn, COL_ACCENT, 0); // Orange by default
        lv_obj_set_style_bg_color(btn, COL_BTN_BG, LV_STATE_PRESSED); // Dark grey on press
        lv_obj_set_style_radius(btn, 16, 0);
        lv_obj_add_event_cb(btn, pourBtnCb, LV_EVENT_CLICKED, (void*)&pourSizes[i]);

        lv_obj_t* lbl = lv_label_create(btn);
        lv_label_set_text(lbl, pourLabels[i]);
        lv_obj_set_style_text_font(lbl, &lv_font_montserrat_32, 0);
        lv_obj_set_style_text_color(lbl, COL_WHITE, 0);
        lv_obj_center(lbl);
    }

    lv_obj_t* cancelBtn = lv_button_create(g_screenPour);
    lv_obj_set_size(cancelBtn, 80, 80);
    lv_obj_align(cancelBtn, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_set_style_bg_color(cancelBtn, COL_CANCEL, 0);
    lv_obj_set_style_radius(cancelBtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_add_event_cb(cancelBtn, cancelBtnCb, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* cancelLbl = lv_label_create(cancelBtn);
    lv_label_set_text(cancelLbl, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(cancelLbl, &lv_font_montserrat_32, 0);
    lv_obj_set_style_text_color(cancelLbl, COL_WHITE, 0);
    lv_obj_center(cancelLbl);
}

static void buildConfigScreen() {
    // Overskrift (endret fra "Velg Kran" til "Innstillinger")
    lv_obj_t* title = lv_label_create(g_screenConfig);
    lv_label_set_text(title, "Innstillinger");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_36, 0);
    lv_obj_set_style_text_color(title, COL_WHITE, 0);
    lv_obj_align(title, LV_ALIGN_TOP_MID, 0, 15);

    // Versjonslabel rett under overskriften
    lv_obj_t* versionLbl = lv_label_create(g_screenConfig);
    char versionBuf[32];
    snprintf(versionBuf, sizeof(versionBuf), "Firmware: %s", GOTAP_VERSION);
    lv_label_set_text(versionLbl, versionBuf);
    lv_obj_set_style_text_font(versionLbl, &lv_font_montserrat_14, 0);
    lv_obj_set_style_text_color(versionLbl, COL_GREY, 0);
    lv_obj_align(versionLbl, LV_ALIGN_TOP_MID, 0, 55);

    // Kran-knapper container - justert størrelse og posisjon for å unngå scrollbar
    g_tapListContainer = lv_obj_create(g_screenConfig);
    lv_obj_set_size(g_tapListContainer, 440, 220);
    lv_obj_align(g_tapListContainer, LV_ALIGN_TOP_MID, 0, 85);
    lv_obj_set_style_bg_opa(g_tapListContainer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(g_tapListContainer, 0, 0);
    lv_obj_set_scrollbar_mode(g_tapListContainer, LV_SCROLLBAR_MODE_OFF);

    // Sett opp flex layout for knappene
    lv_obj_set_flex_flow(g_tapListContainer, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(g_tapListContainer, 15, 0);
    lv_obj_set_style_pad_column(g_tapListContainer, 15, 0);
    lv_obj_set_flex_align(g_tapListContainer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    // Branch-velger knapper (midt på skjermen)
    lv_obj_t* branchContainer = lv_obj_create(g_screenConfig);
    lv_obj_set_size(branchContainer, 440, 90);
    lv_obj_align(branchContainer, LV_ALIGN_TOP_MID, 0, 315);
    lv_obj_set_style_bg_opa(branchContainer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(branchContainer, 0, 0);
    lv_obj_set_scrollbar_mode(branchContainer, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(branchContainer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(branchContainer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(branchContainer, 20, 0);

    int btnW = 180, btnH = 70;
    const char* currentBranch = settingsGetTargetBranch();

    // Main-knapp
    g_btnMain = lv_button_create(branchContainer);
    lv_obj_set_size(g_btnMain, btnW, btnH);
    lv_obj_set_style_radius(g_btnMain, 12, 0);
    lv_obj_add_event_cb(g_btnMain, branchMainCb, LV_EVENT_CLICKED, nullptr);

    // Highlight hvis main er valgt
    if (strcmp(currentBranch, "main") == 0) {
        lv_obj_set_style_bg_color(g_btnMain, COL_GREEN, 0);
    } else {
        lv_obj_set_style_bg_color(g_btnMain, COL_BTN_BG, 0);
    }

    lv_obj_t* mainLbl = lv_label_create(g_btnMain);
    lv_label_set_text(mainLbl, "Main");
    lv_obj_set_style_text_font(mainLbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(mainLbl, COL_WHITE, 0);
    lv_obj_center(mainLbl);

    // Development-knapp
    g_btnDev = lv_button_create(branchContainer);
    lv_obj_set_size(g_btnDev, btnW, btnH);
    lv_obj_set_style_radius(g_btnDev, 12, 0);
    lv_obj_add_event_cb(g_btnDev, branchDevCb, LV_EVENT_CLICKED, nullptr);

    // Highlight hvis development er valgt
    if (strcmp(currentBranch, "development") == 0) {
        lv_obj_set_style_bg_color(g_btnDev, COL_GREEN, 0);
    } else {
        lv_obj_set_style_bg_color(g_btnDev, COL_BTN_BG, 0);
    }

    lv_obj_t* devLbl = lv_label_create(g_btnDev);
    lv_label_set_text(devLbl, "Development");
    lv_obj_set_style_text_font(devLbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(devLbl, COL_WHITE, 0);
    lv_obj_center(devLbl);

    // Knapper på bunnen (Reboot + Avbryt)
    lv_obj_t* footer = lv_obj_create(g_screenConfig);
    lv_obj_set_size(footer, 440, 90);
    lv_obj_align(footer, LV_ALIGN_BOTTOM_MID, 0, -15);
    lv_obj_set_style_bg_opa(footer, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(footer, 0, 0);
    lv_obj_set_scrollbar_mode(footer, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(footer, 20, 0);

    // Omstart-knapp
    lv_obj_t* rebootBtn = lv_button_create(footer);
    lv_obj_set_size(rebootBtn, btnW, btnH);
    lv_obj_set_style_bg_color(rebootBtn, COL_ACCENT, 0);
    lv_obj_set_style_radius(rebootBtn, 12, 0);
    lv_obj_add_event_cb(rebootBtn, rebootBtnCb, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* rebootLbl = lv_label_create(rebootBtn);
    lv_label_set_text(rebootLbl, "Omstart");
    lv_obj_set_style_text_font(rebootLbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(rebootLbl, COL_WHITE, 0);
    lv_obj_center(rebootLbl);

    // Avbryt-knapp
    lv_obj_t* cancelBtn = lv_button_create(footer);
    lv_obj_set_size(cancelBtn, btnW, btnH);
    lv_obj_set_style_bg_color(cancelBtn, COL_CANCEL, 0);
    lv_obj_set_style_radius(cancelBtn, 12, 0);
    lv_obj_add_event_cb(cancelBtn, cancelConfigBtnCb, LV_EVENT_CLICKED, nullptr);

    lv_obj_t* cancelLbl = lv_label_create(cancelBtn);
    lv_label_set_text(cancelLbl, "Avbryt");
    lv_obj_set_style_text_font(cancelLbl, &lv_font_montserrat_28, 0);
    lv_obj_set_style_text_color(cancelLbl, COL_WHITE, 0);
    lv_obj_center(cancelLbl);
}

// ------------------------------------------------------------------
// Callbacks
// ------------------------------------------------------------------
static void logoTapCb(lv_event_t* e) {
    (void)e;
    if (!g_fresh || networkBusy() || g_currentData.isEmpty) return;
    uiShowPourSelector(g_currentData);
}

static void pourBtnCb(lv_event_t* e) {
    const float* liters = (const float*)lv_event_get_user_data(e);
    if (!liters) return;
    Serial.printf("[UI] Pour: %.2f L\n", *liters);
    if (g_pourPending || !g_fresh || !g_currentData.kegId[0]) return;
    if ((int32_t)(millis() - g_nextRefresh) >= 0) {
        notice("Henter nye data. Velg på nytt.");
        lv_screen_load(g_screenIdle);
        return;
    }
    if (networkSubmit(Request::Pour, g_currentData.kegId, *liters)) {
        g_pourPending = true;
        notice("Registrerer ...", 30000);
    }
}

static void cancelBtnCb(lv_event_t* e) {
    if (g_pourPending) return;
    (void)e;
    lv_screen_load_anim(g_screenIdle, LV_SCR_LOAD_ANIM_MOVE_BOTTOM, 200, 0, false);
}

static void confirmTimerCb(lv_timer_t* t) {
    lv_obj_t* overlay = (lv_obj_t*)lv_timer_get_user_data(t);
    if (overlay) lv_obj_delete(overlay); // LVGL v9: lv_obj_delete (not lv_obj_del)
    lv_timer_delete(t);                  // LVGL v9: lv_timer_delete (not lv_timer_del)
}

static void tapSelectedCb(lv_event_t* e) {
    if (networkBusy()) return;
    int tapId = *(int*)lv_event_get_user_data(e);
    char newId[16];
    snprintf(newId, sizeof(newId), "%d", tapId);
    settingsSetTapId(newId);
    Serial.printf("[UI] Saved new tap ID %s, restarting...\n", newId);
    ESP.restart();
}

static void settingsBtnCb(lv_event_t* e) {
    (void)e;

    if (!networkSubmit(Request::List)) {
        notice("Opptatt. Prøv igjen.");
        return;
    }
    lv_obj_clean(g_tapListContainer);
    lv_label_set_text(lv_label_create(g_tapListContainer), "Henter kraner ...");
    lv_screen_load_anim(g_screenConfig, LV_SCR_LOAD_ANIM_MOVE_LEFT, 200, 0, false);
}

static void renderTaps(bool ok) {
    lv_obj_clean(g_tapListContainer);

    if (ok) {
        if (g_tapList.count == 0) {
            lv_obj_t* lbl = lv_label_create(g_tapListContainer);
            lv_label_set_text(lbl, "Ingen kraner funnet");
            lv_obj_set_style_text_color(lbl, COL_WHITE, 0);
        } else {
            const char* currentIdStr = settingsGetTapId();
            int currentId = atoi(currentIdStr);

            for (int i = 0; i < g_tapList.count; i++) {
                lv_obj_t* btn = lv_button_create(g_tapListContainer);
                lv_obj_set_size(btn, 170, 80);

                // Gjør den aktive kranen grønn, resten oransje
                if (g_tapList.taps[i].id == currentId) {
                    lv_obj_set_style_bg_color(btn, COL_GREEN, 0);
                } else {
                    lv_obj_set_style_bg_color(btn, COL_ACCENT, 0); // Oransje
                    lv_obj_set_style_bg_color(btn, COL_BTN_BG, LV_STATE_PRESSED);
                }
                lv_obj_set_style_radius(btn, 12, 0);
                lv_obj_add_event_cb(btn, tapSelectedCb, LV_EVENT_CLICKED, &g_tapList.taps[i].id);

                lv_obj_t* lbl = lv_label_create(btn);
                char buf[64];
                snprintf(buf, sizeof(buf), "Kran %s", g_tapList.taps[i].name);
                lv_label_set_text(lbl, buf);
                lv_obj_set_style_text_font(lbl, &lv_font_montserrat_28, 0);
                lv_obj_set_style_text_color(lbl, COL_WHITE, 0);

                // Forhindre at lange navn sprenger knappen:
                lv_label_set_long_mode(lbl, LV_LABEL_LONG_SCROLL_CIRCULAR);
                lv_obj_set_width(lbl, 150);

                lv_obj_center(lbl);
            }
        }
    } else {
        lv_obj_t* lbl = lv_label_create(g_tapListContainer);
        lv_label_set_text(lbl, "Feil ved oppslag");
        lv_obj_set_style_text_color(lbl, COL_WHITE, 0);
    }

}

static void cancelConfigBtnCb(lv_event_t* e) {
    (void)e;
    lv_screen_load_anim(g_screenIdle, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 200, 0, false);
}

static void rebootBtnCb(lv_event_t* e) {
    if (networkBusy()) return;
    (void)e;
    Serial.println("[UI] Rebooting requested...");
    ESP.restart();
}

static void branchMainCb(lv_event_t*) {
    if (networkSubmit(Request::Main)) notice("Oppdaterer ...");
}

static void branchDevCb(lv_event_t*) {
    if (networkSubmit(Request::Development)) notice("Oppdaterer ...");
}

void uiPollNetwork() {
    const uint32_t now = millis();
    if ((int32_t)(now - g_noticeExpiry) >= 0) {
        if (g_offline && lv_screen_active() == g_screenIdle) notice("Ingen kontakt. Prøver igjen.");
        else lv_obj_add_flag(g_networkNotice, LV_OBJ_FLAG_HIDDEN);
    }

    NetworkResult* result = networkPoll();
    if (result) {
        switch (result->request) {
            case Request::Display:
                g_fresh = result->ok;
                if (g_offline && result->ok) lv_obj_add_flag(g_networkNotice, LV_OBJ_FLAG_HIDDEN);
                g_offline = !result->ok;
                if (result->ok) {
                    installLogo(result->logo, result->length);
                    result->logo = nullptr;
                    uiShowIdle(result->display);
                    g_nextRefresh = now + DISPLAY_REFRESH_INTERVAL_MS;
                } else {
                    notice("Ingen kontakt. Prøver igjen.");
                    g_nextRefresh = now + 5000;
                }
                break;
            case Request::List:
                g_tapList = result->list;
                renderTaps(result->ok);
                break;
            case Request::Pour:
                g_pourPending = false;
                g_fresh = false;
                g_nextRefresh = now;
                if (result->ok) {
                    lv_obj_add_flag(g_networkNotice, LV_OBJ_FLAG_HIDDEN);
                    uiShowConfirmation();
                } else {
                    notice("Ikke bekreftet. Sjekk loggen.", 7000);
                    lv_screen_load(g_screenIdle);
                }
                break;
            case Request::Main:
            case Request::Development: {
                if (!result->ok) { notice("Oppdatering feilet"); break; }
                bool dev = result->request == Request::Development;
                settingsSetTargetBranch(dev ? "development" : "main");
                lv_obj_set_style_bg_color(g_btnMain, dev ? COL_BTN_BG : COL_GREEN, 0);
                lv_obj_set_style_bg_color(g_btnDev, dev ? COL_GREEN : COL_BTN_BG, 0);
                notice("Oppdatert");
                g_nextRefresh = now;
                break;
            }
        }
    }
    if (!networkBusy() && lv_screen_active() == g_screenIdle && (int32_t)(now - g_nextRefresh) >= 0) {
        if (!networkSubmit(Request::Display)) {
            g_nextRefresh = now + 5000;
            notice("Nettverk utilgjengelig");
        }
    }
}
