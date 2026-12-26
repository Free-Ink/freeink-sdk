#pragma once
#include <cstdint>
#define FREEINK_CAP_VCOM_CALIBRATION 1
namespace BoardConfig {
enum class Board { XteinkX3, XteinkX3Uc8279, XteinkX4, XteinkX4Pro, XteinkX4Classic, OnePage, Sticky, WsEpaper397, MetalioEInk4 };
enum class DisplayController { SSD1677, UC8179, UC8279 };
struct ActiveProfile {
  uint16_t displayWidth=800, displayHeight=480;
  uint32_t displaySpiHz=10000000;
  struct { bool mirrorX=false, mirrorY=false; } orientation;
  struct { int8_t sclk=12, mosi=11, cs=13, dc=18, rst=14, busy=6, powerEnable=-1; } display;
  Board board=Board::XteinkX4Pro;
  DisplayController displayController=DisplayController::SSD1677;
  uint8_t displayControllerVariant=0x68;
};
inline ActiveProfile ACTIVE;
constexpr uint32_t MAX_FRAMEBUFFER_BYTES=48000;
inline void selectDevice(Board) {}
inline bool isMetalioEInk4() { return ACTIVE.board == Board::MetalioEInk4; }
inline bool isX4Classic() { return ACTIVE.board == Board::XteinkX4Classic; }
inline bool isX4Pro() { return ACTIVE.board == Board::XteinkX4Pro; }
}
