#!/usr/bin/env python3
"""Exercise production Lua button bindings with production app routing under sanitizers."""
from pathlib import Path
import subprocess
import tempfile
from test_backend_idle import function
from test_buttons import ROOT, CHECK, TEST, compile_test
SOURCE=(ROOT/'components/crystal_script/src/crystal_script.cpp').read_text()
PREFIX=r'''
extern "C" {
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
}
#include <array>
#include <list>
#include <string>
static int64_t esp_timer_get_time() { return int64_t(now)*1000; }
static const char *lua_button_name(CrystalButtonId id) {
    switch(id) { case CrystalButtonId::Gpio2:return "gpio2"; case CrystalButtonId::Gpio3:return "gpio3";
    case CrystalButtonId::Gpio4:return "gpio4"; case CrystalButtonId::Gpio5:return "gpio5";
    case CrystalButtonId::Gpio21:return "gpio21"; } return "unknown";
}
static uint32_t crystal_lua_callback_timeout_seconds() { return 5; }
constexpr size_t kMaxCallbacks=64;
struct CrystalUI {using Handle=uint32_t;};
class ScriptApp : public CrystalApp {
public:
    ScriptApp() : CrystalApp("Lua buttons") {lua_=luaL_newstate();assert(lua_);luaL_openlibs(lua_);}
    ~ScriptApp() override {clear_button_subscriptions();lua_close(lua_);}
    lua_State *lua_=nullptr;
    std::string create_source;
    bool in_destroy_=false,runtime_failed_=false,deadline_exceeded_=false;
    int64_t deadline_us_=0;
    const char *timeout_message_="";
    int hooks_ref_=LUA_NOREF;
    struct CallbackRef {int ref=LUA_NOREF;};
    std::list<CallbackRef> callbacks_;
    struct ButtonCallback {ScriptApp *app=nullptr;uint32_t id=0;int ref=LUA_NOREF;};
    std::array<ButtonCallback,CrystalButtons::kMaxListeners> button_callbacks_{};
    struct HttpResult {uint32_t id;int status;std::string body;};
    struct Invocation {ScriptApp *app;const char *hook=nullptr;int ref=LUA_NOREF;
        CrystalUI::Handle handle=0;const char *message=nullptr;const HttpResult *response=nullptr;
        const CrystalButtonEvent *button=nullptr;bool required=false;};
    static ScriptApp *self(lua_State *);
    static int button_list(lua_State *),button_state(lua_State *),button_on(lua_State *),button_off(lua_State *);
    static void button_event(const CrystalButtonEvent &,void *);
    void clear_button_subscriptions();size_t button_callback_count() const;
    static int protected_invoke(lua_State *);bool invoke(Invocation &);
    void runtime_error(const char *) { runtime_failed_=true;clear_button_subscriptions(); }
    void execute(const char *text) {if(luaL_dostring(lua_,text)){fprintf(stderr,"%s\n",lua_tostring(lua_,-1));abort();}}
    bool onCreate() override {execute(create_source.c_str());return true;}
    bool onDestroy() override {clear_button_subscriptions();return true;}
    void install() {
        lua_newtable(lua_);
        const luaL_Reg funcs[]={{"list",button_list},{"state",button_state},{"on",button_on},{"off",button_off},{nullptr,nullptr}};
        for(auto *f=funcs;f->name;++f){lua_pushlightuserdata(lua_,this);lua_pushcclosure(lua_,f->func,1);lua_setfield(lua_,-2,f->name);}
        lua_setglobal(lua_,"buttons");
    }
};
'''
MAIN=r'''
static void start(ScriptApp &a) { a.install();auto &l=static_cast<ESP_Brookesia_PhoneApp &>(a);assert(l.init() && l.run()); }
int main() {
    backend();arm(0);ScriptApp a,b;
    a.create_source=R"(
      assert(buttons.list()[1]=='gpio2' and buttons.list()[2]=='gpio3' and #buttons.list()==5)
      assert(buttons.state('gpio2')==nil)
      local early=assert(buttons.on('gpio2','click',function()end)); assert(buttons.off(early))
      assert(buttons.on('gpio2','debounce',function()end)==nil)
      assert(buttons.on('gpio2','click',false)==nil)
      assert(buttons.on('gpio2\0oops','click',function()end)==nil)
      assert(buttons.on('gpio2','click\0oops',function()end)==nil)
      assert(not buttons.off(-1) and not buttons.off(1.5) and not buttons.off('1'))
      events={}; token=assert(buttons.on('gpio2','all',function(e) events[#events+1]=e end))
    )";
    b.create_source="hits=0; token=assert(buttons.on('gpio2','click',function() hits=hits+1 end))";
    start(a);start(b);crystal_app_dispatch_buttons(&a);
    a.execute("assert(buttons.state('gpio2').ready and not buttons.state('gpio2').pressed)");
    b.execute("assert(buttons.state('gpio2')==nil)");
    press(100);release(200);crystal_app_dispatch_buttons(&a);
    a.execute(R"(assert(#events==7 and events[1].type=='falling' and events[2].type=='press')
       assert(events[7].type=='click' and events[7].held_ms==70 and events[7].timestamp_ms==230)
       assert(events[1].level==0 and events[1].pressed and events[7].level==1 and not events[7].pressed)
       assert(events[7].button=='gpio2' and events[7].reason=='none'))");
    b.execute("assert(hits==0)");
    press(300);crystal_app_dispatch_buttons(&a);static_cast<ESP_Brookesia_PhoneApp &>(a).pause();
    a.execute("assert(events[#events].type=='cancel' and events[#events].reason=='focus_lost')");
    crystal_app_dispatch_buttons(&b);release(400);crystal_app_dispatch_buttons(&b);b.execute("assert(hits==0)");
    press(500);release(600);crystal_app_dispatch_buttons(&b);b.execute("assert(hits==1)");
    static_cast<ESP_Brookesia_PhoneApp &>(a).resume();crystal_app_dispatch_buttons(&a);
    a.execute(R"(
       assert(buttons.off(token)); assert(not buttons.off(token)); events={}
       token=assert(buttons.on('gpio2','click',function(e)
           events[#events+1]=e; assert(buttons.off(token))
           token=assert(buttons.on('gpio2','click',function(x) events[#events+1]=x end))
       end))
    )");
    press(700);release(800);crystal_app_dispatch_buttons(&a);a.execute("assert(#events==1)");
    press(900);release(1000);crystal_app_dispatch_buttons(&a);a.execute("assert(#events==2)");
    a.execute(R"(
      assert(buttons.off(token)); tokens={}
      for i=1,8 do tokens[i]=assert(buttons.on('gpio2','click',function()end)) end
      assert(buttons.on('gpio2','click',function()end)==nil)
      for _,id in ipairs(tokens) do assert(buttons.off(id)) end
      assert(buttons.on('gpio2','click',function() error('button callback failed') end))
    )");
    press(1100);release(1200);crystal_app_dispatch_buttons(&a);
    assert(a.runtime_failed_ && a.button_callback_count()==0 && lua_gettop(a.lua_)==0);
    static_cast<ESP_Brookesia_PhoneApp &>(a).close();static_cast<ESP_Brookesia_PhoneApp &>(b).close();
    assert(!a.button_callback_count() && !b.button_callback_count());
    // The 31-bit Lua clock is non-negative even after the C++ uint32 midpoint.
    backend();const uint32_t base=0x80000000u;arm(base);ScriptApp c;
    c.create_source="token=assert(buttons.on('gpio2','click',function(e) stamp=e.timestamp_ms end))";
    start(c);crystal_app_dispatch_buttons(&c);press(base+100);release(base+200);crystal_app_dispatch_buttons(&c);
    c.execute("assert(stamp==230)");
    c.callbacks_.resize(64);c.execute("assert(buttons.on('gpio2','click',function()end)==nil)");
    static_cast<ESP_Brookesia_PhoneApp &>(c).close();
    no_leaks();
    puts("PASS: production Lua registration, payloads, foreground policy, unsubscribe, quotas, errors, teardown and 32-bit time");
}
'''

def main():
    names=['ScriptApp *ScriptApp::self(', 'size_t ScriptApp::button_callback_count(',
        'void ScriptApp::clear_button_subscriptions(', 'int ScriptApp::button_list(', 'int ScriptApp::button_state(',
        'int ScriptApp::button_on(', 'int ScriptApp::button_off(', 'void ScriptApp::button_event(',
        'int ScriptApp::protected_invoke(', 'bool ScriptApp::invoke(']
    lua=ROOT/'managed_components/georgik__lua'
    with tempfile.TemporaryDirectory(prefix='crystal-button-lua-') as directory:
        temp=Path(directory);objects=[]
        flags=['-DLUA_32BITS=1','-I'+str(lua/'lua'),'-I'+str(lua/'include')]
        for path in sorted((lua/'lua').glob('*.c')):
            if path.name in ('lua.c','luac.c','onelua.c','ltests.c'): continue
            obj=temp/(path.stem+'.o');objects.append(obj)
            subprocess.run(['cc','-O1','-fsanitize=address,undefined',*flags,'-c',str(path),'-o',str(obj)],check=True)
        source=CHECK[:CHECK.index('int main()')]+TEST[:TEST.index('class ButtonApp')]+PREFIX
        start=SOURCE.index('namespace {\nbool lua_button_id(')
        end=SOURCE.index('int ScriptApp::button_list(',start)
        source+=SOURCE[start:end]
        source+='\n'.join(function(SOURCE,name) for name in names)+MAIN
        compile_test(temp,source,extra_sources=objects,extra_flags=flags)

if __name__=='__main__': main()
