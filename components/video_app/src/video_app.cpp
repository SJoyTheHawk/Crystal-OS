/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#include "video_app.hpp"
#include "crystal_avi.hpp"
#include "esp_jpeg_dec.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <mutex>
#include <new>
#include <sys/stat.h>
extern const uint8_t video_demo_start[] asm("_binary_crystal_video_demo_start");
extern const uint8_t video_demo_end[] asm("_binary_crystal_video_demo_end");
LV_IMG_DECLARE(crystal_video_icon);
extern "C" void crystal_video_icon_prepare(void);
namespace {
std::atomic<bool> s_worker_active{false};
constexpr size_t kPixels = 720 * 720 * 2;
void set_text(lv_obj_t *label, const char *text) {
    if (std::strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}
}
struct VideoApp::Playback {
    std::atomic<bool> stop{false}, paused{true}, done{false};
    std::atomic<int> seek{-1};
    std::mutex mutex;
    std::string path;
    uint8_t *pixels[2]{};
    unsigned front = 0, back = 1;
    bool ready = false;
    unsigned width = 0, height = 0, position = 0, count = 0;
    uint32_t interval = 0;
    char status[128] = "Opening video...";
    ~Playback() { for (auto *p : pixels) heap_caps_free(p); }
    void message(const char *text) { std::lock_guard<std::mutex> lock(mutex); std::snprintf(status, sizeof(status), "%s", text); }
};
VideoApp::VideoApp() : CrystalApp("Video", &crystal_video_icon) { crystal_video_icon_prepare(); setStartupBudget(200); }
bool VideoApp::onCreate()
{
    const auto area = getVisualArea();
    root_ = lv_obj_create(lv_scr_act());
    if (!root_ || !trackObject(root_)) { if (root_) lv_obj_del(root_); root_ = nullptr; return false; }
    lv_obj_set_pos(root_, 0, 0);
    lv_obj_set_size(root_, lv_area_get_width(&area), lv_area_get_height(&area));
    lv_obj_set_style_pad_all(root_, 20, 0);
    lv_obj_set_style_pad_row(root_, 10, 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_style_radius(root_, 0, 0);
    lv_obj_set_style_bg_color(root_, lv_color_hex(0x11151b), 0);
    lv_obj_set_style_text_color(root_, lv_color_hex(0xf2f4f7), 0);
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    auto *title = lv_label_create(root_); lv_label_set_text(title, "Video");
    lv_obj_set_style_text_font(title, &lv_font_montserrat_28, 0);
    files_ = lv_dropdown_create(root_); lv_obj_set_width(files_, LV_PCT(100));
    paths_ = {""};
    std::string options = "Built-in test clip";
    // Only enumerate direct, regular AVI files. No directory recursion or path input.
    for (const char *directory : {"/spiffs", "/sdcard"}) {
        DIR *dir = opendir(directory); if (!dir) continue;
        unsigned inspected = 0;
        while (auto *entry = readdir(dir)) {
            if (++inspected > 256 || paths_.size() >= 17) break;
            const size_t length = std::strlen(entry->d_name);
            if (length < 5 || length > 64 || std::strchr(entry->d_name, '/') || std::strchr(entry->d_name, '\n') ||
                (std::strcmp(entry->d_name + length - 4, ".avi") && std::strcmp(entry->d_name + length - 4, ".AVI"))) continue;
            std::string path = std::string(directory) + "/" + entry->d_name;
            struct stat st{}; if (stat(path.c_str(), &st) || !S_ISREG(st.st_mode)) continue;
            paths_.push_back(path); options += "\n" + path;
        }
        closedir(dir);
    }
    lv_dropdown_set_options(files_, options.c_str());
    lv_obj_add_event_cb(files_, select, LV_EVENT_VALUE_CHANGED, this);
    auto *stage = lv_obj_create(root_);
    lv_obj_set_width(stage, LV_PCT(100)); lv_obj_set_flex_grow(stage, 1);
    lv_obj_set_style_bg_color(stage, lv_color_black(), 0);
    lv_obj_set_style_pad_all(stage, 0, 0); lv_obj_set_style_border_width(stage, 0, 0);
    lv_obj_clear_flag(stage, LV_OBJ_FLAG_SCROLLABLE);
    image_ = lv_img_create(stage);
    lv_obj_add_flag(image_, LV_OBJ_FLAG_HIDDEN);
    slider_ = lv_slider_create(root_); lv_obj_set_width(slider_, LV_PCT(100));
    lv_slider_set_range(slider_, 0, 1000);
    lv_obj_add_event_cb(slider_, seek, LV_EVENT_RELEASED, this);
    button_ = lv_btn_create(root_); lv_obj_set_size(button_, 140, 46);
    auto *label = lv_label_create(button_); lv_label_set_text(label, "Play"); lv_obj_center(label);
    lv_obj_add_event_cb(button_, play, LV_EVENT_CLICKED, this);
    status_ = lv_label_create(root_); lv_obj_set_width(status_, LV_PCT(100));
    lv_obj_set_style_text_font(status_, &lv_font_montserrat_16, 0);
    lv_label_set_text(status_, "Opening test clip...");
    auto *note = lv_label_create(root_); lv_obj_set_width(note, LV_PCT(100));
    lv_obj_set_style_text_font(note, &lv_font_montserrat_14, 0);
    lv_label_set_text(note, "MJPEG AVI up to 720 x 720 / 30 fps. Video only.\nLocal files: /spiffs or an already mounted /sdcard.");
    timer_ = lv_timer_create(tick, 33, this);
    if (!timer_) return false;
    start(0);
    return true;
}
void VideoApp::start(unsigned index)
{
    if (index >= paths_.size()) return;
    if (playback_) playback_->stop = true;
    lv_obj_add_flag(image_, LV_OBJ_FLAG_HIDDEN);
    lv_img_cache_invalidate_src(&frame_);
    // LVGL keeps the descriptor address; detach before releasing its pixels.
    lv_img_set_src(image_, LV_SYMBOL_VIDEO);
    playback_.reset(); frame_ = {};
    pending_ = index; start_pending_ = true;
    set_text(status_, "Opening video...");
}
void VideoApp::worker(void *context)
{
    auto *owner = static_cast<std::shared_ptr<Playback> *>(context);
    {
        const auto state = *owner; delete owner;
        CrystalAvi avi;
        jpeg_dec_handle_t decoder = nullptr;
        auto *encoded = static_cast<uint8_t *>(heap_caps_malloc(CrystalAvi::kMaxFrame, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        bool ok = encoded != nullptr && (state->path.empty()
            ? avi.open_memory(video_demo_start, video_demo_end - video_demo_start, state->stop)
            : avi.open(state->path.c_str(), state->stop));
        if (!ok) state->message(encoded ? avi.error() : "Not enough memory for video");
        if (ok) {
            for (auto &buffer : state->pixels) buffer = static_cast<uint8_t *>(heap_caps_aligned_alloc(16, kPixels, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
            config.output_type = LV_COLOR_16_SWAP ? JPEG_PIXEL_FORMAT_RGB565_BE : JPEG_PIXEL_FORMAT_RGB565_LE;
            ok = state->pixels[0] && state->pixels[1] && jpeg_dec_open(&config, &decoder) == JPEG_ERR_OK;
            if (!ok) state->message("Could not allocate video decoder");
        }
        if (ok) {
            std::lock_guard<std::mutex> lock(state->mutex);
            state->count = avi.frame_count(); state->interval = avi.frame_us();
        }
        unsigned frame = 0; bool preview = true;
        int64_t next = esp_timer_get_time();
        while (ok && !state->stop.load()) {
            const int requested = state->seek.exchange(-1);
            if (requested >= 0) { frame = std::min<unsigned>(requested, avi.frame_count() - 1); preview = true; next = esp_timer_get_time(); }
            if (state->paused && !preview) { vTaskDelay(pdMS_TO_TICKS(10)); next = esp_timer_get_time(); continue; }
            bool pending = false; unsigned back = 0;
            { std::lock_guard<std::mutex> lock(state->mutex); pending = state->ready; back = state->back; }
            if (pending || esp_timer_get_time() < next) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
            if (!avi.read_frame(frame, encoded, CrystalAvi::kMaxFrame)) { state->message("Cannot read AVI frame"); break; }
            jpeg_dec_io_t io{}; io.inbuf = encoded; io.inbuf_len = avi.frame_size(frame);
            jpeg_dec_header_info_t info{};
            int bytes = 0;
            if (jpeg_dec_parse_header(decoder, &io, &info) != JPEG_ERR_OK ||
                info.width != avi.width() || info.height != avi.height() ||
                jpeg_dec_get_outbuf_len(decoder, &bytes) != JPEG_ERR_OK || bytes <= 0 || size_t(bytes) > kPixels) {
                state->message("Unsupported or oversized JPEG frame"); break;
            }
            io.outbuf = state->pixels[back];
            if (jpeg_dec_process(decoder, &io) != JPEG_ERR_OK) { state->message("JPEG decoding failed"); break; }
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->width = info.width; state->height = info.height; state->position = frame; state->ready = true;
                std::snprintf(state->status, sizeof(state->status), "%u x %u | %u / %u frames", info.width, info.height, frame + 1, unsigned(avi.frame_count()));
            }
            preview = false;
            if (++frame >= avi.frame_count()) { frame = 0; state->paused = true; }
            next = std::max(next + avi.frame_us(), esp_timer_get_time());
            // Yield even for slow decoding so input and system services can run.
            vTaskDelay(1);
        }
        if (decoder) jpeg_dec_close(decoder);
        heap_caps_free(encoded); avi.close();
        state->done = true;
    }
    s_worker_active = false;
    vTaskDeleteWithCaps(nullptr);
}
void VideoApp::tick(lv_timer_t *timer) { static_cast<VideoApp *>(timer->user_data)->refresh(); }
void VideoApp::refresh()
{
    if (start_pending_ && !s_worker_active.exchange(true)) {
        start_pending_ = false;
        try { playback_ = std::make_shared<Playback>(); playback_->path = paths_[pending_]; }
        catch (const std::bad_alloc &) { playback_.reset(); s_worker_active = false; set_text(status_, "Not enough memory for playback"); return; }
        auto *context = new (std::nothrow) std::shared_ptr<Playback>(playback_);
        if (!context || xTaskCreateWithCaps(worker, "video_decode", 16384, context, 3, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            delete context; playback_.reset(); s_worker_active = false; set_text(status_, "Could not start video worker"); return;
        }
    }
    if (!playback_) return;
    auto &state = *playback_;
    std::lock_guard<std::mutex> lock(state.mutex);
    if (state.ready) {
        std::swap(state.front, state.back); state.ready = false;
        lv_img_cache_invalidate_src(&frame_);
        frame_.header.cf = LV_IMG_CF_TRUE_COLOR; frame_.header.w = state.width; frame_.header.h = state.height;
        frame_.data = state.pixels[state.front]; frame_.data_size = state.width * state.height * 2;
        lv_img_set_src(image_, &frame_);
        lv_obj_update_layout(lv_obj_get_parent(image_));
        const unsigned width = lv_obj_get_content_width(lv_obj_get_parent(image_));
        const unsigned height = lv_obj_get_content_height(lv_obj_get_parent(image_));
        lv_img_set_zoom(image_, std::max(1u, std::min({256u, width * 256 / state.width, height * 256 / state.height})));
        lv_obj_center(image_); lv_obj_clear_flag(image_, LV_OBJ_FLAG_HIDDEN); lv_obj_invalidate(image_);
    }
    if (!lv_slider_is_dragged(slider_) && state.count > 1) lv_slider_set_value(slider_, state.position * 1000 / (state.count - 1), LV_ANIM_OFF);
    set_text(status_, state.status);
    set_text(lv_obj_get_child(button_, 0), state.paused ? "Play" : "Pause");
    if (state.done || !state.count) { lv_obj_add_state(button_, LV_STATE_DISABLED); lv_obj_add_state(slider_, LV_STATE_DISABLED); }
    else { lv_obj_clear_state(button_, LV_STATE_DISABLED); lv_obj_clear_state(slider_, LV_STATE_DISABLED); }
}
void VideoApp::select(lv_event_t *event) { auto *app = static_cast<VideoApp *>(lv_event_get_user_data(event)); app->start(lv_dropdown_get_selected(app->files_)); }
void VideoApp::play(lv_event_t *event) { auto *app = static_cast<VideoApp *>(lv_event_get_user_data(event)); if (app->playback_) app->playback_->paused = !app->playback_->paused.load(); }
void VideoApp::seek(lv_event_t *event) {
    auto *app = static_cast<VideoApp *>(lv_event_get_user_data(event));
    if (!app->playback_) return;
    std::lock_guard<std::mutex> lock(app->playback_->mutex);
    if (app->playback_->count) app->playback_->seek = uint64_t(lv_slider_get_value(app->slider_)) * (app->playback_->count - 1) / 1000;
}
bool VideoApp::onPause() {
    if (playback_) playback_->paused = true;
    if (timer_) lv_timer_pause(timer_);
    return true;
}
bool VideoApp::onResume() { if (timer_) lv_timer_resume(timer_); return true; }
bool VideoApp::onDestroy() {
    if (timer_) lv_timer_del(timer_);
    timer_ = nullptr;
    if (playback_) playback_->stop = true;
    if (image_) { lv_obj_add_flag(image_, LV_OBJ_FLAG_HIDDEN); lv_img_set_src(image_, LV_SYMBOL_VIDEO); }
    lv_img_cache_invalidate_src(&frame_); playback_.reset(); frame_ = {};
    // Object deletion releases trackObject's ledger entry synchronously.
    // The registry audits cleanup before Brookesia destroys the app screen.
    if (root_) lv_obj_del(root_);
    root_ = image_ = status_ = button_ = slider_ = files_ = nullptr;
    paths_.clear(); start_pending_ = false;
    return true;
}
