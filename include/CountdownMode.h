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
  DimmingManager *_dimming = nullptr;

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

  // Digits on tubes 2-5, in drawing priority: S ones, S tens, M ones, M tens.
  uint8_t _shown[4];
  int8_t _job = -1; // index into _shown being drawn, -1 = none
  uint8_t _jobValue = 0;
  bool _jobPushing = false;
  uint16_t _pushRow = 0;
  uint8_t _loadingFile = 255;

  void show();
  void restore();
  void end(const char *reason);
  void drawDigits(uint16_t seconds_left, uint32_t budget_ms);
  int8_t loadImage(uint8_t file_index, uint32_t budget_ms);
  void reportHeap(const char *when);
};

#endif // COUNTDOWN_MODE_H
