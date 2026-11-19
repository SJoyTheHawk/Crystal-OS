/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
#pragma once
#include "crystal_app.hpp"
#include <memory>
#include <string>
#include <vector>
class VideoApp final : public CrystalApp {
public:
    VideoApp();
    bool onCreate() override;
    bool onPause() override;
    bool onResume() override;
    bool onDestroy() override;
private:
    struct Playback;
    void start(unsigned index);
    void refresh();
    static void worker(void *context);
    static void tick(lv_timer_t *timer);
    static void select(lv_event_t *event);
    static void play(lv_event_t *event);
    static void seek(lv_event_t *event);
    lv_obj_t *root_ = nullptr, *image_ = nullptr, *status_ = nullptr;
    lv_obj_t *button_ = nullptr, *slider_ = nullptr, *files_ = nullptr;
    lv_timer_t *timer_ = nullptr;
    lv_img_dsc_t frame_{};
    std::vector<std::string> paths_;
    std::shared_ptr<Playback> playback_;
    unsigned pending_ = 0;
    bool start_pending_ = false;
};
