#!/usr/bin/env python3
"""Check production EPDiy refresh selection without panel hardware."""
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/driver/EpdiyDriver.cpp').read_text()
# The namespace block from kInkLevel to its close: level tables, the gray16
# mapping, the shared planners, drawFront and the deferred-pass machinery.
ns=source[source.index('constexpr uint8_t kInkLevel'):source.index('}  // namespace')]
a=source.index('void EpdiyDriver::display(')
b=source.index('void EpdiyDriver::copyGrayscaleLsb(',a)
g=source.index('bool EpdiyDriver::displayGray16Image(')
gray=source[g:source.index('PanelDriver& epdiyDriver()',g)]
code=r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
#define MALLOC_CAP_SPIRAM 0
static void* heap_caps_malloc(size_t n,int){return malloc(n);}
static void heap_caps_free(void* p){free(p);}
struct EpdBus {};
// The window planners and the gray16 window start slice below reference the
// epdiy geometry types; mirror the real definitions (epdiy.h, PanelDriver.h).
struct EpdRect { int x; int y; int width; int height; };
struct PanelGeometry { uint16_t width; uint16_t height; uint16_t widthBytes; uint32_t bufferSize; };
enum class RefreshMode {Full,Half,Fast};
using EpdWaveform=int;
static int MY_WAVEFORM,fastWave,shortDWave,tunedWave;
static std::string calls;
static const EpdWaveform* selected;
static int lastMode;  // MODE_GC16 / MODE_DU of the last panel call
static bool g_started=true,g_basePending,g_resyncPending,g_firstFrameAllPixels,g_glassMatchesFront=true,g_grayApprox;
static unsigned changed;
static uint32_t expandFrame(const uint8_t*) {return changed;}
enum EpdDrawError {EPD_DRAW_SUCCESS=0, EPD_DRAW_EMPTY_LINE_QUEUE=1, FAILED=2};
static EpdDrawError drawError=EPD_DRAW_SUCCESS;
#define LOG_INF(tag, ...) ((void)std::printf(__VA_ARGS__))
#define LOG_ERR(tag, ...) ((void)0)
static int64_t fakeNowUs=0;
static int64_t esp_timer_get_time(){return fakeNowUs;}
// Upstream's rails hold power kPowerHoldUs after every frame. The timer never
// fires on the host, so '-' only appears via powerOffLocked (a failed draw);
// the first frame powers up and the rest ride the held rails.
using esp_timer_handle_t=void*;
static esp_timer_handle_t g_powerOffTimer=(void*)3;
static void esp_timer_stop(esp_timer_handle_t){}
static void esp_timer_start_once(esp_timer_handle_t,uint64_t){}
static bool g_powered=false;
static void powerOffLocked(){if(g_powered)calls+='-';g_powered=false;}
static constexpr uint64_t kPowerHoldUs=1000*1000;
typedef int TickType_t;
static void epd_poweron(){calls+='+';}
namespace metalioplus {bool panelPowerGood(){return true;}}
static int epd_ambient_temperature(){return 25;}
static const EpdWaveform* my_waveform_fast(){return &fastWave;}
static const EpdWaveform* my_waveform_short_du(){return &shortDWave;}
static const EpdWaveform* my_waveform_tuned(){return &tunedWave;}
#define MY_WAVEFORM_HAS_TUNED 1
static void epd_hl_waveform(void*,const EpdWaveform* wave){selected=wave;}
static constexpr int MODE_GC16=0,MODE_DU=1;
static EpdDrawError epd_hl_update_screen(void*,int mode,int){calls+='D';lastMode=mode;return drawError;}
static EpdDrawError epd_hl_update_screen_full(void*,int mode,int){calls+='F';lastMode=mode;return drawError;}
static EpdDrawError epd_hl_update_screen_from_white(void*,int mode,int){assert(selected);calls+='R';lastMode=mode;return drawError;}
static EpdDrawError epd_hl_update_window(void*,int mode,int,EpdRect){calls+='W';lastMode=mode;return drawError;}
static EpdDrawError epd_clear_once_checked(){calls+='C';return EPD_DRAW_SUCCESS;}
static int epd_last_leading_skip(){return 0;}
static int epd_last_trailing_skip(){return 0;}
static int epd_width(){return 16;}
static int epd_height(){return 8;}
static uint8_t frontFb[64];
static uint8_t backFb[64];  // EPDiy's second plane: the clean-from-front rewrite targets it
static uint8_t* epd_hl_get_framebuffer(void*) {return frontFb;}
struct Hl {uint8_t* front_fb; uint8_t* back_fb;};
static Hl g_hl{frontFb,backFb};
// FreeRTOS stubs: the pass task never runs on the host, so the tests drive
// the worker's half of the protocol by hand through completeQueuedPass(),
// in the worker's order (in-flight cleared, then the token given).
using TaskHandle_t=void*; using SemaphoreHandle_t=void*; using BaseType_t=int; using UBaseType_t=unsigned;
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY 0
#define pdMS_TO_TICKS(x) (x)
static int taskCreateOk=1;
extern volatile bool g_passInFlight;  // defined in the driver slice below
static int semTokens=0;  // binary semaphore: a give with a token pending is lost
static SemaphoreHandle_t xSemaphoreCreateBinary(){return (void*)2;}
static void vSemaphoreDelete(SemaphoreHandle_t){}
static BaseType_t xSemaphoreTake(SemaphoreHandle_t h,int){if(h==(void*)1)return 1;  // g_powerLock: always held
 if(semTokens<=0)return 0;--semTokens;return 1;}
static void xSemaphoreGive(SemaphoreHandle_t h){if(h==(void*)1)return;if(semTokens<1)++semTokens;}
static void completeQueuedPass(){g_passInFlight=false;xSemaphoreGive((void*)2);}
static void xTaskNotifyGive(TaskHandle_t){}
static int ulTaskNotifyTake(int,int){return 0;}
static BaseType_t xTaskCreatePinnedToCore(void(*)(void*),const char*,int,void*,UBaseType_t,TaskHandle_t*,UBaseType_t){return taskCreateOk;}
static SemaphoreHandle_t g_powerLock=(void*)1;  // mutex: take always succeeds on the host
struct Geometry {uint32_t bufferSize;};
struct EpdiyDriver {
 PanelGeometry geometry() const {return {16,8,8,16};}
 bool supportsAsyncDisplay() const;
 void display(EpdBus&,const uint8_t*,const uint8_t*,RefreshMode,bool);
 bool displayStart(EpdBus&,const uint8_t*,const uint8_t*,RefreshMode,bool);
 void displayFinish(EpdBus&,const uint8_t*);
 bool displayGray16Image(EpdBus&,const uint8_t*,bool,bool);
 bool displayGray16ImageStart(EpdBus&,const uint8_t*,bool,bool,bool*);
 bool supportsGray16ImageWindow() const;
 bool displayGray16ImageWindowStart(EpdBus&,const uint8_t*,bool,bool,uint16_t,uint16_t,uint16_t,uint16_t,bool*);
};
static EpdiyDriver& epdiyDriver(){static EpdiyDriver d;return d;}
'''+ns+source[a:b]+gray+r'''
int main() {
 EpdBus bus; EpdiyDriver driver; uint8_t fb=0;
 auto clear=[&]() {calls.clear();selected=nullptr;lastMode=-1;};
 auto run=[&](RefreshMode mode) {clear();driver.display(bus,&fb,nullptr,mode,false);};
 // Blocking B/W path (worker creation disabled): DU on the short table for
 // small fast changes, reinforced GC16 above the quarter-screen threshold.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 changed=1;run(RefreshMode::Fast);assert(calls=="+D" && lastMode==MODE_DU && selected==&shortDWave);
 changed=4;run(RefreshMode::Fast);assert(calls=="D" && lastMode==MODE_DU && selected==&shortDWave);
 for(unsigned n : {5u,100000u}) {changed=n;run(RefreshMode::Fast);assert(calls=="F" && lastMode==MODE_GC16 && selected==&fastWave);}
 changed=0;run(RefreshMode::Fast);assert(calls=="");
 g_glassMatchesFront=false;changed=1;run(RefreshMode::Fast);assert(calls=="D");
 g_glassMatchesFront=true;
 // Half and Full drive every pixel through the built-in wave.
 run(RefreshMode::Half);assert(calls=="F" && selected==&MY_WAVEFORM);
 run(RefreshMode::Full);assert(calls=="F" && selected==&MY_WAVEFORM);
 // The first frame after boot drives the glass to white, then draws from
 // white: the glass may still show the image from before the boot.
 g_firstFrameAllPixels=true;changed=1;run(RefreshMode::Fast);assert(calls=="RR" && selected==&MY_WAVEFORM && !g_firstFrameAllPixels);
 g_resyncPending=true;changed=1;run(RefreshMode::Fast);assert(calls=="F" && selected==&MY_WAVEFORM && !g_resyncPending);
 g_basePending=true;changed=1;run(RefreshMode::Fast);assert(!g_basePending);
 g_started=false;changed=1;run(RefreshMode::Fast);assert(calls=="");
 g_started=true;
 // Deferred B/W path: small fast changes queue a Du pass and return true;
 // nothing-at-all and power-down requests complete inline instead.
 taskCreateOk=1;g_passTask=0;g_passInFlight=false;
 clear();changed=1;assert(driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false));
 assert(calls=="" && g_passInFlight && g_queuedDraw==Draw::Du && !g_queuedGrayApprox);
 completeQueuedPass();
 clear();changed=100000;assert(driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false));
 assert(calls=="" && g_queuedDraw==Draw::Gc16Reinforced);
 completeQueuedPass();
 clear();changed=0;g_glassMatchesFront=true;assert(!driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false));
 assert(calls=="" && !g_passInFlight);
 driver.displayFinish(bus,&fb);  // no flight pending: the worker's completions ran by hand
 clear();changed=1;assert(!driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,true));
 assert(calls=="D");  // a turnOff request completes inline, never deferred
 // No worker at all: the start falls back to the inline blocking draw.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 clear();changed=1;assert(!driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false) && calls=="D");
 // 16-level images, blocking path.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 uint8_t image[64]={0xB1,0xF0};  // ink 11,1 then 15,0; the rest white
 g_started=false;clear();assert(!driver.displayGray16Image(bus,image,true,false) && calls=="");
 g_started=true;g_glassMatchesFront=true;
 g_basePending=true;calls.clear();
 assert(driver.displayGray16Image(bus,image,true,false) && calls=="F" && selected==&MY_WAVEFORM && !g_basePending);
 assert(frontFb[0]==0xD4 && frontFb[1]==0xF0 && frontFb[2]==0xFF);
 assert(!driver.displayGray16Image(bus,nullptr,true,false) && calls=="F");
 // fast: an unchanged image draws nothing at all.
 calls.clear();assert(driver.displayGray16Image(bus,image,true,true) && calls=="");
 // A small fast change takes DU; grey targets in it are recorded as snapped.
 image[3]=0x08;calls.clear();
 assert(driver.displayGray16Image(bus,image,true,true) && calls=="D");
 assert(frontFb[3]==0x6F && g_grayApprox && !g_glassMatchesFront);
 // The same image again converges: no changed pixels, but the approximation
 // forces a whole-panel tuned pass rather than a DU pass that drives nothing.
 calls.clear();assert(driver.displayGray16Image(bus,image,true,true) && calls=="F");
 assert(selected==&fastWave && !g_grayApprox && g_glassMatchesFront);
 calls.clear();assert(driver.displayGray16Image(bus,image,true,true) && calls=="");  // now a true no-op
 g_glassMatchesFront=false;calls.clear();assert(driver.displayGray16Image(bus,image,true,true) && calls=="F");
 g_resyncPending=true;calls.clear();assert(driver.displayGray16Image(bus,image,true,true) && calls=="F" && selected==&MY_WAVEFORM && !g_resyncPending);
 drawError=FAILED;calls.clear();assert(!driver.displayGray16Image(bus,image,true,false));drawError=EPD_DRAW_SUCCESS;
 // Calibration table in use: the tuned mapping, DU below the boundary, tuned
 // at and above it (the boundary itself is exactly a quarter of the screen).
 // The B/W frames above left built-in ink on the glass, so the first
 // calibrated image clears from the recorded level, not the small-change path.
 g_tuned=true;g_glassMatchesFront=true;uint8_t direct[64]={0xB1,0xF0};
 calls.clear();assert(driver.displayGray16Image(bus,direct,true,true) && calls=="CF");
 assert(frontFb[0]==0xE4 && frontFb[1]==0xF0 && frontFb[2]==0xFF);
 for(int i=10;i<26;++i) direct[i]=0x21;  // 16 changed bytes: exactly total/4
 calls.clear();assert(driver.displayGray16Image(bus,direct,true,true) && calls=="D" && g_grayApprox);
 for(int i=30;i<47;++i) direct[i]=0x21;  // 17 new changed bytes: over the threshold
 calls.clear();assert(driver.displayGray16Image(bus,direct,true,true) && calls=="F" && selected==&tunedWave);
 calls.clear();assert(driver.displayGray16Image(bus,direct,true,false) && calls=="CR");  // clean from white
 g_resyncPending=true;calls.clear();assert(driver.displayGray16Image(bus,direct,true,true) && calls=="F" && selected==&MY_WAVEFORM && !g_resyncPending);
 // Builtin-table ink (an every-pixel or changed-pixels frame) sits deeper than
 // the calibration table's clearing reaches: the next image clears it from the
 // recorded level when the glass matches, or from a cleared screen otherwise.
 g_builtinInk=true;g_glassMatchesFront=true;calls.clear();
 assert(driver.displayGray16Image(bus,direct,true,true) && calls=="CF");
 g_glassMatchesFront=false;calls.clear();assert(driver.displayGray16Image(bus,direct,true,false) && calls=="CR");
 g_builtinInk=false;g_glassMatchesFront=true;g_grayApprox=false;calls.clear();
 assert(driver.displayGray16Image(bus,direct,true,true) && calls=="");
 // The first frame under calibration takes the table's own clean pass (clear
 // once, then from white), not the built-in wave.
 g_firstFrameAllPixels=true;calls.clear();
 assert(driver.displayGray16Image(bus,direct,true,true) && calls=="CR" && !g_firstFrameAllPixels);
 // Stale-token drain: a pass that completes with nobody waiting leaves its
 // token given; the next wait must not accept it as a live pass's
 // completion. The host worker never runs, so the correctly-waiting loop
 // runs to its timeout and forces a resync; a single-take wait returns
 // satisfied with the pass still in flight.
 semTokens=0;g_passTask=(void*)1;g_passInFlight=false;
 clear();changed=1;
 assert(driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false));  // pass A queued
 completeQueuedPass();  // A completes with no waiter: its token stays given
 g_resyncPending=false;
 assert(driver.displayStart(bus,&fb,nullptr,RefreshMode::Fast,false));  // pass B queued
 driver.displayFinish(bus,&fb);  // must wait for B, not A's stale token
 assert(g_resyncPending && !semTokens);  // kept waiting: B never completed
 g_resyncPending=false;g_glassMatchesFront=true;g_passInFlight=false;
 // Inline gray draw with no worker: the consumed flag reports whether the
 // image reached the glass, so the facade's async entry can return false on
 // failure and the caller falls back instead of keeping a stale screen.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 uint8_t inlineImg[64];memcpy(inlineImg,direct,sizeof(inlineImg));inlineImg[9]=0x21;  // a gray byte changes
 drawError=FAILED;bool consumed=false;
 assert(!driver.displayGray16ImageStart(bus,inlineImg,true,true,&consumed) && !consumed);
 drawError=EPD_DRAW_SUCCESS;consumed=false;inlineImg[10]=0x21;
 assert(!driver.displayGray16ImageStart(bus,inlineImg,true,true,&consumed) && consumed);
 // 16-level deferred start: small changes queue with their snap flag.
 taskCreateOk=1;g_passTask=0;g_passInFlight=false;g_tuned=true;
 uint8_t queued[64];memcpy(queued,direct,sizeof(queued));queued[5]=0x21;  // one gray byte changes
 calls.clear();
 assert(driver.displayGray16ImageStart(bus,queued,true,true,&consumed));
 assert(consumed && calls=="" && g_passInFlight && g_queuedDraw==Draw::Du && g_queuedGrayApprox);
 completeQueuedPass();
 calls.clear();memset(queued,0x00,sizeof(queued));  // every byte changes: whole-panel tuned
 assert(driver.displayGray16ImageStart(bus,queued,true,true,&consumed));
 assert(consumed && calls=="" && g_passInFlight && g_queuedDraw==Draw::Tuned && !g_queuedGrayApprox);
 completeQueuedPass();g_tuned=false;
 // Windowed gray16 start: a compact window queues a DU pass like the full
 // gray start, consumed on queue, and drives only the window's rows (W).
 taskCreateOk=1;g_passTask=0;g_passInFlight=false;
 uint8_t window[64];memset(window,0x00,sizeof(window));memset(frontFb,0xFF,sizeof(frontFb));  // all-white glass
 window[40]=0xFF;  // one black byte inside the window's rows (4..7)
 calls.clear();consumed=false;
 assert(driver.supportsGray16ImageWindow());
 assert(driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && calls=="" && g_passInFlight && g_queuedDraw==Draw::Du && !g_queuedGrayApprox);
 completeQueuedPass();
 // A windowed gray clear whose diff carries grey targets must drive the
 // exact calibration pass when tuned and the grey is a real part of the edit
 // (a key's rings and labels): Du would snap that chrome to black/white and
 // leave it there, since no whole-panel pass runs mid-typing to converge it.
 // Pure black/white diffs keep the fast Du, and so does a mostly
 // black/white edit with a handful of grey anti-aliasing bytes (a key flash
 // clearing back to rest): the tuned window mostly exists to converge the
 // big black/white part, which Du converges faster and better.
 taskCreateOk=1;g_passTask=0;g_passInFlight=false;g_tuned=true;
 memset(frontFb,0xFF,sizeof(frontFb));memset(window,0x00,sizeof(window));
 window[40]=0x21;  // a gray byte changes inside the window's rows (4..7)
 calls.clear();consumed=false;
 assert(driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && calls=="" && g_passInFlight && g_queuedDraw==Draw::Tuned && !g_queuedGrayApprox);
 completeQueuedPass();
 memset(frontFb,0xFF,sizeof(frontFb));memset(window,0x00,sizeof(window));
 window[40]=0xFF;  // pure black byte: no grey targets, keep Du
 calls.clear();consumed=false;
 assert(driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && g_queuedDraw==Draw::Du && !g_queuedGrayApprox);
 completeQueuedPass();
 // Light-grey window: one anti-aliasing byte inside a mostly black/white
 // edit takes the Du pass (the key-flash expiry shape).
 memset(frontFb,0xFF,sizeof(frontFb));memset(window,0x00,sizeof(window));
 for (int i=32;i<63;++i) window[i]=0xFF;  // 31 black bytes change
 window[63]=0x21;  // one gray byte rides along
 calls.clear();consumed=false;
 assert(driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && g_queuedDraw==Draw::Du && g_queuedGrayApprox);
 completeQueuedPass();
 // Inline (no worker): the tuned window drives GC16 on just its rows.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 memset(frontFb,0xFF,sizeof(frontFb));memset(window,0x00,sizeof(window));
 window[40]=0x21;calls.clear();consumed=false;
 assert(!driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && calls=="W" && lastMode==MODE_GC16 && selected==&tunedWave);
 // Inline light-grey window: the Du pass that snaps the lone grey byte
 // records the approximation panel-wide, so a later converged whole-panel
 // request redraws the snapped rows instead of skipping.
 memset(frontFb,0xFF,sizeof(frontFb));memset(window,0x00,sizeof(window));
 for (int i=32;i<63;++i) window[i]=0xFF;  // 31 black bytes change
 window[63]=0x21;  // one gray byte rides along, below the tuned ratio
 calls.clear();consumed=false;g_grayApprox=false;
 assert(!driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed));
 assert(consumed && calls=="W" && lastMode==MODE_DU && selected==&shortDWave && g_grayApprox);
 g_grayApprox=false;
 g_tuned=false;
 // A windowed pass that fails inline reports consumed=false so the facade can fall back.
 taskCreateOk=0;g_passTask=0;g_passInFlight=false;
 calls.clear();consumed=false;drawError=FAILED;window[41]=0xFF;g_resyncPending=false;
 assert(!driver.displayGray16ImageWindowStart(bus,window,true,true,0,4,16,4,&consumed) && !consumed);
 assert(g_resyncPending);  // half-driven rows force the next whole-panel request to redraw
 drawError=EPD_DRAW_SUCCESS;g_resyncPending=false;
 puts("EPDiy refresh policy: DU small changes, deferred start/finish, gray16 snap convergence, thresholds and cleanup passed");
}
'''
code='#include <initializer_list>\n'+code
with tempfile.TemporaryDirectory(prefix='epdiy-policy-') as tmp:
 p=Path(tmp);(p/'test.cpp').write_text(code)
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.cpp'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
