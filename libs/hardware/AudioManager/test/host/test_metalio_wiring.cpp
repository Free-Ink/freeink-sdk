// The Metalio audio module driver must take its wiring from the board profile,
// not from constants. Runs for both Metalio boards: they share this driver and
// differ only in pins, UART instance and sample rate.
#include <cassert>
#include <cstdio>

#include <MetalioAudio.h>

using namespace freeink;
using namespace freeink::metalio;

int main() {
  static_assert(FREEINK_METALIO_AUDIO_MODULE, "this test is only meaningful for a Metalio board");
  static_assert(FREEINK_CAP_AUDIO && FREEINK_CAP_MIC, "the module provides both directions");

  const auto& audio = BoardConfig::ACTIVE.audio;
  const auto& mic = BoardConfig::ACTIVE.mic;

  // The profile must actually describe the module, or everything below is
  // checking a board that does not have one.
  assert(audio.output == BoardConfig::AudioOutput::MetalioModule);
  assert(mic.input == BoardConfig::MicInput::MetalioModule);
  assert(audio.fixedRate != 0 && "a module board must declare the rate it masters");
  assert(audioRate() == audio.fixedRate);

  int speaker = 0;
  assert(acquireAudio(&speaker, false));

  // The module supplies the clock, so the ESP is the slave. If this ever comes
  // out master, the two drive BCLK and WS against each other.
  assert(chanRole == I2S_ROLE_SLAVE);
  assert(lastStd.clk_cfg.sample_rate_hz == audio.fixedRate);
  assert(lastStd.slot_cfg.width == 32 && lastStd.slot_cfg.mode == 2);

  // Pins come from the profile, both directions.
  assert(lastStd.gpio_cfg.mclk == -1);
  assert(lastStd.gpio_cfg.bclk == audio.bclk);
  assert(lastStd.gpio_cfg.ws == audio.lrclk);
  assert(lastStd.gpio_cfg.dout == audio.dout);
  assert(lastStd.gpio_cfg.din == mic.data);

  // So does the AT control UART. UART2 is the 4G modem on the Plus, so a driver
  // that hardcodes it takes the modem's port.
  assert(uartNum == audio.uartNum);
  assert(uartBaud == 115200);
  assert(uartRx == audio.uartRx);
  assert(uartTx == audio.uartTx);

  // Mode 1 is what makes the module supply the clocks.
  assert(uartCommands.find("AT+RX=2") != std::string::npos);
  assert(uartCommands.find("AT+MODE=1") != std::string::npos);

  // The literal wiring, so a profile edited to the wrong board's pins fails
  // here rather than passing the self-consistency checks above.
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  assert(audio.bclk == 42 && audio.lrclk == 43 && audio.dout == 44 && mic.data == 45);
  assert(audio.uartNum == 1 && audio.uartTx == 39 && audio.uartRx == 38);
  assert(audio.fixedRate == 16000);
  assert(BoardConfig::ACTIVE.board == BoardConfig::Board::MetalioEInk4Plus);
  std::puts("Metalio E-Ink4-Plus audio wiring: slave I2S 42/43/44/45, UART1 RX38/TX39, 16 kHz   ok");
#else
  assert(audio.bclk == 6 && audio.lrclk == 43 && audio.dout == 7 && mic.data == 17);
  assert(audio.uartNum == 2 && audio.uartTx == 48 && audio.uartRx == 47);
  assert(audio.fixedRate == 16000);
  std::puts("Metalio E-Ink4 audio wiring: slave I2S 6/43/7/17, UART2 RX47/TX48, 16 kHz   ok");
#endif
  return 0;
}
