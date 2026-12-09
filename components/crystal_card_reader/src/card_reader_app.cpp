/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "card_reader_app.hpp"

#include "esp_log.h"

static const char *TAG = "CardReader";

CardReaderApp::CardReaderApp() : CrystalApp("Card Reader") {}

bool CardReaderApp::onCreate()
{
    ESP_LOGI(TAG, "Card Reader onCreate (component skeleton)");
    return true;
}

bool CardReaderApp::onDestroy()
{
    ESP_LOGI(TAG, "Card Reader onDestroy");
    return true;
}
