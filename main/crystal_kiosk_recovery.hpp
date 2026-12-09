/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once

class ESP_Brookesia_Phone;
class CrystalApp;

// Kiosk-only firmware: call after NVS/time init, before constructing the app.
void crystal_kiosk_boot_begin();
bool crystal_kiosk_recovery_required();
// LVGL task/display lock held. Restricted UI has no public system controls.
bool crystal_kiosk_restrict(const char *reason);
bool crystal_kiosk_watch_app(ESP_Brookesia_Phone *phone, CrystalApp *app);
