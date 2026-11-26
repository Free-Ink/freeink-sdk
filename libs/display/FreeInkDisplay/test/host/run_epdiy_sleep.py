#!/usr/bin/env python3
"""Exercise the production sleep cleanup and draw waveform selection with recording stubs."""
from pathlib import Path
import subprocess
import tempfile
s=(Path(__file__).resolve().parents[2]/"src/driver/EpdiyDriver.cpp").read_text()
a=s.index("enum class Draw")
b=s.index("}  // namespace",a)
c=s.index("void EpdiyDriver::deepSleep(")
d=s.index("void EpdiyDriver::display(",c)
code=r"""
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 0
static void* heap_caps_malloc(size_t n,int){return malloc(n);}
static void heap_caps_free(void* p){free(p);}
using EpdWaveform=int;
// The sliced namespace block references the epdiy geometry rect.
struct EpdRect { int x; int y; int width; int height; };
enum class RefreshMode {Full,Half,Fast};
static int MY_WAVEFORM,fastWave,shortDWave;
static int lastMode;
static bool g_started=true,g_glassMatchesFront=true,g_resyncPending,g_deepInk,g_builtinInk,powerGood=true;
static bool g_firstFrameAllPixels,g_glassFromBeforeBoot,g_grayApprox,g_tuned;
constexpr uint32_t kLargeChangeDivisor = 4;
static std::string calls;
static const EpdWaveform* selected;
enum EpdDrawError {EPD_DRAW_SUCCESS=0, EPD_DRAW_EMPTY_LINE_QUEUE=1, FAILED=2, EPD_DRAW_FAILED_ALLOC=0x10};
static EpdDrawError clearError=EPD_DRAW_SUCCESS,drawError=EPD_DRAW_SUCCESS;
#define LOG_INF(tag, ...) ((void)std::printf(__VA_ARGS__))
#define LOG_ERR(...) ((void)0)
static constexpr int MODE_GC16=0,MODE_DU=1;
static int64_t esp_timer_get_time(){return 0;}
static void epd_poweron(){calls+='+';}
static void epd_poweroff(){calls+='-';}
// Rails-hold stubs: upstream keeps the TPS65185 up kPowerHoldUs after each
// frame under a mutex, and deepSleep drops them through the same lock.
using SemaphoreHandle_t=void*; using BaseType_t=int;
#define pdTRUE 1
#define portMAX_DELAY 0
static SemaphoreHandle_t g_powerLock=(void*)1;
static BaseType_t xSemaphoreTake(SemaphoreHandle_t,int){return 1;}
static void xSemaphoreGive(SemaphoreHandle_t){}
using esp_timer_handle_t=void*;
static esp_timer_handle_t g_powerOffTimer=(void*)1;
static bool g_powered=false;
static constexpr uint64_t kPowerHoldUs=30ull*1000*1000;
static void esp_timer_stop(esp_timer_handle_t){}
constexpr int ESP_OK=0;
static bool failPowerTimer=false;
static int esp_timer_start_once(esp_timer_handle_t,uint64_t){return failPowerTimer ? -1 : ESP_OK;}
static void powerOffLocked(){if (g_powered) epd_poweroff();g_powered=false;}
struct Hl {uint8_t* front_fb; uint8_t* back_fb;};
static Hl g_hl;
static int epd_width(){return 16;}
static int epd_height(){return 4;}
struct EpdiyPanelConfig {bool (*powerGood)();bool (*setVcomActive)(bool);};
static const EpdiyPanelConfig& panelConfig(){
 static const EpdiyPanelConfig c={[]{return powerGood;},[](bool){return true;}};
 return c;}
static int epd_ambient_temperature(){return 25;}
static const EpdWaveform* my_waveform_fast(){return &fastWave;}
static const EpdWaveform* my_waveform_short_du(){return &shortDWave;}
static void epd_hl_waveform(Hl*,const EpdWaveform* wave){selected=wave;}
static EpdDrawError epd_hl_update_screen_full(Hl*,int mode,int){if(mode==MODE_DU)lastMode=mode;else assert(selected==&MY_WAVEFORM);calls+='D';return drawError;}
static EpdDrawError epd_hl_update_screen(Hl*,int mode,int){calls+='D';lastMode=mode;return drawError;}
static EpdDrawError epd_hl_update_screen_from_white(Hl*,int,int){assert(selected==&MY_WAVEFORM);calls+='R';return drawError;}
static EpdDrawError epd_clear_once_checked(){calls+='C';return clearError;}
static int epd_last_leading_skip(){return 0;}
static int epd_last_trailing_skip(){return 0;}
// FreeRTOS stubs: the pass task never runs on the host, and deepSleep's
// waitPass() drains nothing (no pass is ever in flight in this test). The
// semaphore typedefs and take/give stubs live with the rails stubs above.
using TaskHandle_t=void*; using UBaseType_t=unsigned;
#define pdPASS 1
#define pdMS_TO_TICKS(x) (x)
static SemaphoreHandle_t xSemaphoreCreateBinary(){return (void*)1;}
static void vSemaphoreDelete(SemaphoreHandle_t){}
enum eNotifyAction {eSetBits};
static uint32_t notified=0;  // bits set for the pass task, which never runs here
static BaseType_t xTaskNotify(TaskHandle_t,uint32_t bits,eNotifyAction){notified|=bits;return 1;}
static BaseType_t xTaskNotifyWait(uint32_t,uint32_t,uint32_t*,int){return 0;}
static bool timerActive=false;
static bool esp_timer_is_active(esp_timer_handle_t){return timerActive;}
static BaseType_t xTaskCreatePinnedToCore(void(*)(void*),const char*,int,void*,UBaseType_t,TaskHandle_t*,UBaseType_t){return 1;}
struct EpdBus {};
struct EpdiyDriver {void deepSleep(EpdBus&);};
"""+s[a:b]+s[c:d]+r"""
int main(){
 EpdBus bus; EpdiyDriver driver;
 driver.deepSleep(bus);assert(calls=="+D-" && g_glassMatchesFront && g_deepInk && !g_powered);
 calls.clear();g_deepInk=false;g_started=false;driver.deepSleep(bus);assert(calls=="");
 calls.clear();g_deepInk=false;g_started=true;g_glassMatchesFront=false;driver.deepSleep(bus);assert(calls=="" && !g_powered);
 calls.clear();g_deepInk=false;g_glassMatchesFront=true;powerGood=false;driver.deepSleep(bus);
 assert(calls=="+-" && !g_glassMatchesFront);
 calls.clear();g_deepInk=false;powerGood=true;g_glassMatchesFront=true;drawError=FAILED;driver.deepSleep(bus);
 assert(calls=="+D-" && !g_glassMatchesFront);
 calls.clear();g_deepInk=true;g_glassMatchesFront=true;g_powered=true;drawError=EPD_DRAW_SUCCESS;driver.deepSleep(bus);
 assert(calls=="-");
 puts("Sleep redraws every pixel with full GC16 and no clear cycles, skipped after an every-pixel frame; failures handled");

 // Interactive small changes draw with the short DU table, not the 20-phase stock mode.
 calls.clear();drawError=EPD_DRAW_SUCCESS;selected=nullptr;drawFront(Draw::Du);
 assert(calls=="+D" && selected==&shortDWave && lastMode==MODE_DU && g_glassMatchesFront);
 failPowerTimer=true;calls.clear();assert(drawFront(Draw::Du));
 assert(calls=="D-" && !g_powered);
 puts("Sleep redraws every pixel with full GC16, skipped after an every-pixel frame; DU draws use the short table");}
"""
with tempfile.TemporaryDirectory(prefix="epdiy-sleep-") as tmp:
 p=Path(tmp);(p/"test.cpp").write_text(code)
 subprocess.run(["c++","-std=c++17","-Wall","-Wextra","-Werror","-fsanitize=address,undefined",str(p/"test.cpp"),"-o",str(p/"test")],check=True)
 subprocess.run([str(p/"test")],check=True)
