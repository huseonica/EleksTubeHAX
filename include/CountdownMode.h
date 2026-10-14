#ifndef COUNTDOWN_MODE_H
#define COUNTDOWN_MODE_H

/*
 * Alarm countdown (exit / entry delay), started via MQTT.
 *
 * Display-only and RAM-only: nothing is written to NVS, and the countdown always ends on its own
 * when it reaches 0. While it is shown, tubes 2-5 show M M S S with the current clock face,
 * tubes 1 and 6 and the LED backlight pulse in the mode's color.
 */

#include "GLOBAL_DEFINES.h"
#include "TFTs.h"
#include "Backlights.h"
#include "Clock.h"
#include "DimmingManager.h"
#include "SlicedDigits.h"

#define COUNTDOWN_MAX_SEC 600

class CountdownMode
{
public:
  enum mode_t
  {
    none,
    exit_delay,
    entry_delay
  };

  void begin(TFTs *tfts, Backlights *backlights, Clock *uclock, DimmingManager *dimming);
  void loop();

  // Returns true when another mode (now playing) takes the displays back after the countdown,
  // so restore() doesn't draw the clock first.
  void setDisplayClaimCheck(bool (*claimed)()) { _displayClaimed = claimed; }

  void start(mode_t mode, uint32_t duration_ms); // start, resync or switch mode
  void stop();
  void hide(); // back to the normal clock until the next start

  bool isActive() { return _mode != none; }       // counting down (shown or hidden)
  bool isShowing() { return _showing; }           // owns the displays and backlight
  bool isHidden() { return isActive() && !_showing; }
  const char *getModeStr();
  uint16_t getSecondsLeft();

  // Display state from before the countdown took over, to report to Home Assistant meanwhile.
  bool getSavedDisplayEnabled() { return _savedEnabled; }
  uint8_t getSavedDimming() { return _savedDimming; }

private:
  TFTs *_tfts = nullptr;
  Backlights *_backlights = nullptr;
  Clock *_uclock = nullptr;
#ifdef DIMMING
  DimmingManager *_dimming = nullptr;
#endif
  bool (*_displayClaimed)() = nullptr;

  mode_t _mode = none;
  uint32_t _endMillis = 0;
  bool _showing = false;

  // Saved at show(), restored at restore().
  bool _savedEnabled = true;
  uint8_t _savedDimming = 255;

  // Pulse.
  float _phase = 0.5f; // 0..1, 0.5 = full intensity
  uint32_t _lastPhaseMillis = 0;
  uint32_t _lastFrameMillis = 0;
  uint32_t _lastHeapReport = 0;

  // Digits on tubes 2-5.
  SlicedDigits _digits;

  void show();
  void restore();
  void end(const char *reason);
  void reportHeap(const char *when);
};

#endif // COUNTDOWN_MODE_H
