// Deterministic service adapters for the production kiosk shell UI tests.
#include "lvgl.h"
#include <arpa/inet.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
static const char *TAG="test";
static MemoryBackend backend;
static Auth auth(backend);
bool crystal_admin_provisioned(){return auth.provisioned();}
Result crystal_admin_authenticate(const char *pin){return auth.authenticate(pin);}
unsigned crystal_admin_failures(){return auth.failures();}
unsigned crystal_admin_lockout_seconds(){return auth.lockout_seconds();}
bool crystal_admin_session_active(){return auth.session_active();}
bool crystal_admin_session_expired(){return auth.session_expired();}
void crystal_admin_sign_out(){auth.sign_out();}
void crystal_admin_touch(){auth.touch();}

static lv_obj_t *s_quick_root=nullptr,*s_quick_panel=nullptr,*s_quick_brightness=nullptr;
static lv_obj_t *s_quick_volume=nullptr,*s_quick_wifi=nullptr,*s_quick_catcher=nullptr;
static lv_obj_t *s_admin_tile=nullptr,*s_admin_banner=nullptr,*s_admin_pin_overlay=nullptr;
static lv_obj_t *s_admin_settings_tile=nullptr,*s_admin_signout_tile=nullptr;
static lv_obj_t *s_admin_energy_tile=nullptr,*s_admin_auto_dim_tile=nullptr,*s_admin_wifi_tile=nullptr;
static lv_obj_t *s_admin_wifi_caption=nullptr;
static lv_obj_t *s_admin_pin_dots=nullptr,*s_admin_pin_status=nullptr,*s_system_dialog=nullptr;
static lv_obj_t *s_wifi_dialog=nullptr;
static lv_timer_t *s_admin_timer=nullptr,*s_admin_lockout_timer=nullptr;
static char s_admin_pin_digits[7]={};
static unsigned s_admin_pin_length=0;
static bool s_admin_settings_open=false,s_kiosk_app_available=true;
static bool s_quick_settings_open=false,s_quick_closing=false,s_quick_settling=false;
static bool s_modal_open=false, keyboard_open=false;
static unsigned keyboard_hides=0, popped_pages=0, restart_requests=0;
static size_t s_system_page_depth=0;
static int s_last_app_before_settings=-1;
static lv_obj_t *s_system_page_stack[4]={};
static lv_obj_t *s_root_settings_page=nullptr,*s_root_network_row=nullptr;
static lv_obj_t *s_root_power_row=nullptr,*s_root_sound_row=nullptr,*s_root_region_row=nullptr;
static lv_obj_t *s_power_auto_dim_row=nullptr;
static lv_coord_t s_quick_y_rest=0,s_quick_y_hidden=0;
static void (*s_quick_after_close)()=nullptr;
enum class CrystalGestureOwner {None,QuickSettings,Navigation,App};
static CrystalGestureOwner s_gesture_owner=CrystalGestureOwner::None;
static bool s_swallow_wake_touch=false,s_keyboard_open=false;
constexpr int kTopBand=20,kBottomBand=24;
enum {ESP_BROOKESIA_GESTURE_DIR_DOWN,ESP_BROOKESIA_GESTURE_DIR_UP};
struct ESP_Brookesia_GestureInfo_t {int start_x=0,start_y=0,stop_x=0,stop_y=0,direction=0;};
struct Gesture {bool setMaskObjectVisible(bool){return true;}} gesture;
static Gesture *s_gesture=&gesture;
bool os_owns_gesture(){return s_gesture_owner==CrystalGestureOwner::QuickSettings || s_gesture_owner==CrystalGestureOwner::Navigation;}
using crystal_keyboard_state_cb_t = void(*)(bool,void*);
void crystal_keyboard_set_state_cb(crystal_keyboard_state_cb_t,void*){}
void crystal_keyboard_hide(){keyboard_open=false;++keyboard_hides;}
void crystal_shell_set_modal_open(bool open){s_modal_open=open;}
void crystal_app_cancel_button_focus(){}
void update_home_pill(){}
bool start_card(size_t,bool){assert(false && "Kiosk overlay must keep fixed app active");return false;}
static int brightness_level=70,volume_level=40;
unsigned crystal_brightness_level(){return brightness_level;}
void crystal_brightness_set(uint8_t level){brightness_level=level;}
int crystal_hal_get_volume(){return volume_level;}
void quick_bar_event(lv_event_t*){}
static uint16_t off_seconds=60;
uint16_t crystal_power_off_seconds(){return off_seconds;}
void crystal_power_set_off_seconds(uint16_t value){off_seconds=value;}
static uint16_t dim_seconds=30;
static uint8_t dim_level=20;
uint16_t crystal_power_dim_seconds(){return dim_seconds;}
void crystal_power_set_dim_seconds(uint16_t value){dim_seconds=value;}
uint8_t crystal_power_dim_level(){return dim_level;}
void crystal_power_set_dim_level(uint8_t value){dim_level=value;}
bool crystal_battery_cached(int*,bool*){return false;}
bool crystal_sound_alerts_enabled(){return true;}
const char *current_timezone_label(){return "Hong Kong (UTC+08:00)";}
struct ISystemInfo {
    const char *app_version(){return "0.18.0";}
    uint32_t uptime_seconds(){return backend.now/1000;}
};
struct IWifi {
    struct IpConfig { uint32_t ip=0; };
    bool ip_config(IpConfig*){return false;}
    bool enabled(){return false;}
    bool has_ip(){return false;}
    bool connected(){return false;}
    const char *last_ssid(){return "Not connected";}
    bool set_enabled(bool){return true;}
};
static ISystemInfo system_info;
struct Brightness {void set(uint8_t level){brightness_level=level;}};
static Brightness brightness_device;
struct Hal {ISystemInfo *system_info; IWifi *wifi; Brightness *brightness;};
Hal &hal(){static Hal h{&system_info,nullptr,&brightness_device};return h;}
using ip4_addr_t=uint32_t;
char *ip4addr_ntoa_r(const ip4_addr_t *ip,char *out,int size){return const_cast<char*>(inet_ntop(AF_INET,ip,out,size));}
enum class CrystalNetworkType {Ethernet,Wifi};
CrystalNetworkType crystal_network_active_type(){return CrystalNetworkType::Wifi;}
struct Ethernet {bool has_ip=false; uint32_t ip=0;};
Ethernet crystal_ethernet_info(){return {};}
void esp_restart(){++restart_requests;}
void admin_surface_attach(lv_obj_t*);
void admin_pin_open();
void admin_pin_close();
void admin_settings_open();
void admin_session_end(bool);
void close_settings_and_restore_app();
void close_quick_settings(void(*)());
void system_dialog_close();
void open_restart_confirm();
static lv_area_t active_app_area(){
    return {0,40,static_cast<lv_coord_t>(lv_disp_get_hor_res(nullptr)-1),
            static_cast<lv_coord_t>(lv_disp_get_ver_res(nullptr)-1)};
}
lv_obj_t *system_page_push(const char *title){
    if(s_system_page_depth>=4) return nullptr;
    auto *page=lv_obj_create(lv_layer_top());
    lv_obj_set_size(page,lv_disp_get_hor_res(nullptr),lv_disp_get_ver_res(nullptr)-40);
    lv_obj_set_pos(page,0,40);
    lv_obj_set_style_pad_all(page,0,0);
    lv_obj_set_style_bg_color(page,lv_color_hex(0x11151b),0);
    lv_obj_clear_flag(page,LV_OBJ_FLAG_SCROLLABLE);
    s_system_page_stack[s_system_page_depth++]=page;
    admin_surface_attach(page);
    auto *heading=lv_label_create(page);lv_label_set_text(heading,title);
    lv_obj_set_style_text_color(heading,lv_color_white(),0);
    lv_obj_set_style_text_font(heading,&lv_font_montserrat_20,0);
    lv_obj_align(heading,LV_ALIGN_TOP_MID,0,12);
    auto *content=lv_obj_create(page);
    lv_obj_set_size(content,LV_PCT(100),lv_disp_get_ver_res(nullptr)-120);
    lv_obj_align(content,LV_ALIGN_BOTTOM_MID,0,0);
    lv_obj_set_style_pad_all(content,12,0);
    lv_obj_set_style_pad_row(content,8,0);
    lv_obj_set_flex_flow(content,LV_FLEX_FLOW_COLUMN);
    return content;
}
void system_page_pop(){
    assert(s_system_page_depth);
    crystal_keyboard_hide();
    lv_obj_del(s_system_page_stack[--s_system_page_depth]);
    s_system_page_stack[s_system_page_depth]=nullptr;
    if(!s_system_page_depth){
        s_root_settings_page=s_root_network_row=s_root_power_row=nullptr;
        s_root_sound_row=s_root_region_row=s_power_auto_dim_row=nullptr;
    }
    ++popped_pages;
}
void settings_push_network(){system_page_push("Network");}
void settings_push_connection_details(){system_page_push("Connection Details");}
void settings_push_sound(){system_page_push("Sound");}
void settings_push_region_time(){system_page_push("Region & Time");}
void manage_apps_page_open(){system_page_push("Manage Apps");}
void settings_push_developer_tools(){} // Existing kiosk entry guard.
void settings_push_about(){system_page_push("About");}
void settings_push_status(){system_page_push("Device Status");}
int crystal_update_check(){return 0;}
static bool power_saving=false,auto_dim=true;
bool crystal_power_saving_enabled(){return power_saving;}
void crystal_power_set_saving(bool enabled){power_saving=enabled;}
bool crystal_power_auto_dim_enabled(){return auto_dim;}
void crystal_power_set_auto_dim(bool enabled){auto_dim=enabled;}
static char s_wifi_connecting[33] = {};
void wifi_tile_text(char *out, size_t size);
static void flush(lv_disp_drv_t*d,const lv_area_t*,lv_color_t*){lv_disp_flush_ready(d);}
static void advance(unsigned ms){
    for(unsigned i=0;i<ms;i+=10){backend.now+=10;lv_tick_inc(10);lv_timer_handler();}
}
static lv_obj_t *find_label(lv_obj_t *root,const char *text){
    if(lv_obj_check_type(root,&lv_label_class) && !strcmp(lv_label_get_text(root),text))return root;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i)
        if(auto *found=find_label(lv_obj_get_child(root,i),text)) return found;
    return nullptr;
}
static unsigned type_count(lv_obj_t *root,const lv_obj_class_t *type){
    unsigned found=lv_obj_check_type(root,type)?1:0;
    for(uint32_t i=0;i<lv_obj_get_child_cnt(root);++i)found+=type_count(lv_obj_get_child(root,i),type);
    return found;
}
static void click_text(lv_obj_t *root,const char *text){
    auto *label=find_label(root,text);assert(label);
    lv_event_send(lv_obj_get_parent(label),LV_EVENT_CLICKED,nullptr);
}
static void pin(const char *digits){
    for(const char *c=digits;*c && s_admin_pin_overlay;++c){char value[2]={*c,0};click_text(s_admin_pin_overlay,value);}
    if(s_admin_pin_overlay && s_admin_pin_length==6)click_text(s_admin_pin_overlay,LV_SYMBOL_OK);
}
static void initialize_display(){
    assert(sodium_init()>=0);lv_init();
    static lv_color_t pixels[720*20];static lv_disp_draw_buf_t buffer;
    lv_disp_draw_buf_init(&buffer,pixels,nullptr,720*20);
    static lv_disp_drv_t driver;lv_disp_drv_init(&driver);
    driver.hor_res=driver.ver_res=CONFIG_IDF_TARGET_ESP32P4?720:480;
    driver.draw_buf=&buffer;driver.flush_cb=flush;lv_disp_drv_register(&driver);
    char token[kTokenSize];assert(auth.initialize(token));
    assert(auth.provision(token,"012345","012345")==Result::Ok);
}
static void snapshot(const char *path){
    lv_obj_update_layout(lv_layer_top());
    auto *image=lv_snapshot_take(lv_layer_top(),LV_IMG_CF_TRUE_COLOR);assert(image);
    FILE *file=fopen(path,"wb");assert(file);
    fprintf(file,"P6\n%u %u\n255\n",image->header.w,image->header.h);
    auto *pixels=reinterpret_cast<const lv_color_t*>(image->data);
    for(size_t i=0;i<static_cast<size_t>(image->header.w)*image->header.h;++i){
        lv_color32_t color; color.full=lv_color_to32(pixels[i]);
        const unsigned char rgb[]={color.ch.red,color.ch.green,color.ch.blue};fwrite(rgb,1,3,file);
    }
    fclose(file);lv_snapshot_free(image);
}
