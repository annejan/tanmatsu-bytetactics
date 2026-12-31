// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Total Annihilation for the Tanmatsu: brings up the badge, reports a crash
// of the previous run, finds the game data on the SD card and hands over to
// the game (components/totala/port/host_tanmatsu/tan_main.c).
//
// The order is the port kit's: the crash record first, then the SD log, the
// build stamp and the report. A run after a crash only reports it and goes
// back to the launcher.

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "sdkconfig.h"
#include "tan_main.h"
#include "tpk_audio.h"
#include "tpk_crashlog.h"
#include "tpk_sdlog.h"

static const char TAG[] = "main";

// The game keeps its 30 archives open. The rest is for the logs, settings,
// saved games and sound.
#define MAX_OPEN_FILES 45
// How long an error screen waits for a key.
#define MESSAGE_WAIT_MS (120 * 1000)

// A picture as large as the panel, turned the way the panel is, with the
// title on it. Only while the game does not own the display.
static bool screen_begin(pax_buf_t* fb, size_t* h_res, size_t* v_res) {
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    if (bsp_display_get_parameters(h_res, v_res, &format, &endian) != ESP_OK) {
        return false;
    }
    pax_buf_init(fb, NULL, *h_res, *v_res, PAX_BUF_16_565RGB);
    if (pax_buf_get_pixels(fb) == NULL) {
        return false;
    }
    pax_buf_reversed(fb, endian == BSP_DISPLAY_ENDIAN_BIG);
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90:
            pax_buf_set_orientation(fb, PAX_O_ROT_CCW);
            break;
        case BSP_DISPLAY_ROTATION_180:
            pax_buf_set_orientation(fb, PAX_O_ROT_HALF);
            break;
        case BSP_DISPLAY_ROTATION_270:
            pax_buf_set_orientation(fb, PAX_O_ROT_CW);
            break;
        default:
            break;
    }
    pax_background(fb, 0xFF000000);
    pax_draw_text(fb, 0xFF60A0FF, pax_font_sky_mono, 24, 48, 40, "Total Annihilation");
    return true;
}

static void show_screen(const char* message, const char* footer) {
    pax_buf_t fb    = {0};
    size_t    h_res = 0, v_res = 0;
    if (!screen_begin(&fb, &h_res, &v_res)) {
        return;
    }
    pax_draw_text(&fb, 0xFFFFFFFF, pax_font_sky_mono, 16, 48, 80, message);
    pax_draw_text(&fb, 0xFFA0A0A0, pax_font_sky_mono, 16, 48, pax_buf_get_height(&fb) - 56, footer);
    bsp_display_blit(0, 0, h_res, v_res, pax_buf_get_pixels(&fb));
    bsp_display_wait(UINT32_MAX);
    pax_buf_destroy(&fb);
}

// Shows a message until a key goes down, then returns to the launcher.
static void fatal_message(const char* message) {
    ESP_LOGE(TAG, "%s", message);
    tpk_sdlog_flush();
    show_screen(message, "Press any key to return to the launcher");
    QueueHandle_t queue = NULL;
    if (bsp_input_get_queue(&queue) == ESP_OK) {
        // A key that was down when the game stopped is released about now:
        // that is not an answer.
        vTaskDelay(pdMS_TO_TICKS(500));
        xQueueReset(queue);
        const TickType_t  start = xTaskGetTickCount();
        bsp_input_event_t event;
        while (xTaskGetTickCount() - start < pdMS_TO_TICKS(MESSAGE_WAIT_MS)) {
            if (xQueueReceive(queue, &event, pdMS_TO_TICKS(1000)) == pdTRUE &&
                event.type == INPUT_EVENT_TYPE_SCANCODE &&
                (event.args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0) {
                break;
            }
        }
    }
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
}

// The BSP owns the SD card. A card that was busy in the launcher a moment ago
// can need a second try.
static esp_err_t mount_sd_card(void) {
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        err = bsp_storage_mount_advanced(BSP_STORAGE_TYPE_SDCARD, TAN_SD_MOUNT, MAX_OPEN_FILES, false);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "SD mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    return err;
}

static bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

void app_main(void) {
    const bool crashed = tpk_crashlog_pending();

    esp_err_t res = nvs_flash_init();
    if (res == ESP_ERR_NVS_NO_FREE_PAGES || res == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        nvs_flash_init();
    }

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
                .num_fbs                = 2,  // one is drawn while the other is on screen
            },
    };
    res = bsp_device_initialize(&bsp_configuration);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize the BSP: %s", esp_err_to_name(res));
        bsp_device_restart_to_launcher();
        return;
    }

    // The launcher's volume. Read here: the game's thread has its stack in
    // PSRAM, and must not read the flash. Sym+Vol changes it in the game.
    tpk_audio_set_volume(tpk_audio_launcher_volume());

    if (mount_sd_card() != ESP_OK) {
        if (crashed) {
            bsp_device_restart_to_launcher();
        }
        fatal_message("No SD card found.\n\nCopy the game's .hpi, .ufo, .ccx and .gp3\nfiles to the folder " TAN_FOLDER
                      " on the SD card.");
        return;
    }

    mkdir(TAN_DIR, 0777);
#if !CONFIG_LOG_DEFAULT_LEVEL_NONE
    // No serial console on the Tanmatsu: the log goes to the card.
    tpk_sdlog_start(TAN_DIR "/log.txt", TAN_DIR "/log.old.txt");
#endif

    // The build stamp changes at every link: it names the build of this log.
    const esp_app_desc_t* app = esp_app_get_description();
    char                  elf[17];
    esp_app_get_elf_sha256(elf, sizeof(elf));
    ESP_LOGI(TAG, "Total Annihilation for Tanmatsu %s, ELF %s", app->version, elf);

    // A crash early in start-up must not take its own report with it.
    tpk_crashlog_report();
    tpk_crashlog_report_stall();
    tpk_sdlog_flush();
    if (crashed) {
        // This run only reports the crash of the previous one.
        tpk_sdlog_stop();
        bsp_device_restart_to_launcher();
        return;
    }

    if (!exists(TAN_DIR "/totala1.hpi")) {
        fatal_message("Game data not found.\n\n"
                      "Copy the .hpi, .ufo, .ccx and .gp3 files\n"
                      "of Total Annihilation (Steam or GOG) to\n"
                      "the folder " TAN_FOLDER " on the SD card.\n\n"
                      "The file totala1.hpi must be there.");
        return;
    }

    show_screen("Loading...", "Power button: leave the game");
    tpk_sdlog_flush();
    tan_start(fatal_message);
}
