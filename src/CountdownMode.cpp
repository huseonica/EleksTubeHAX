#include "CountdownMode.h"
#include "DisplayHelpers.h"

#define COUNTDOWN_RESYNC_TOLERANCE_MS 1000
#define COUNTDOWN_FRAME_MS 40      // outer tube fill rate, 25 fps
#define COUNTDOWN_DIGIT_BUDGET_MS 12 // max time per loop spent on loading/pushing digit images
#define COUNTDOWN_MIN_INTENSITY 0.1f

// Exit: amber (HA hue 30, s 100). Entry: red (hue 0).
#define COUNTDOWN_EXIT_RGB 0xFF8000
#define COUNTDOWN_ENTRY_RGB 0xFF0000

// ---- Pulse timing (outer tubes 1 & 6 and LED backlight, always in sync) ----
// Tiers by seconds left:  slow  > MEDIUM_AT_SEC
//                         medium  FAST_AT_SEC+1 .. MEDIUM_AT_SEC
//                         fast  <= FAST_AT_SEC
#define COUNTDOWN_PULSE_MEDIUM_AT_SEC 30
#define COUNTDOWN_PULSE_FAST_AT_SEC 10

#define COUNTDOWN_EXIT_PERIOD_SLOW_MS 2000 // exit (amber)
#define COUNTDOWN_EXIT_PERIOD_MEDIUM_MS 1000
#define COUNTDOWN_EXIT_PERIOD_FAST_MS 500

#define COUNTDOWN_ENTRY_PERIOD_SLOW_MS 1200 // entry (red)
#define COUNTDOWN_ENTRY_PERIOD_MEDIUM_MS 800
#define COUNTDOWN_ENTRY_PERIOD_FAST_MS 500

// Tubes 2-5 in drawing priority order: S ones, S tens, M ones, M tens.
static const uint8_t countdownTubes[4] = {SECONDS_TENS, MINUTES_ONES, MINUTES_TENS, HOURS_ONES};
// Tubes 1 and 6 (both outer displays), filled together.
#define COUNTDOWN_OUTER_MAP (HOURS_TENS_MAP | SECONDS_ONES_MAP)

void CountdownMode::begin(TFTs *tfts, Backlights *backlights, Clock *uclock, DimmingManager *dimming)
{
  _tfts = tfts;
  _backlights = backlights;
  _uclock = uclock;
#ifdef DIMMING
  _dimming = dimming;
#else
  (void)dimming;
#endif
  _digits.begin(tfts, countdownTubes);
}

const char *CountdownMode::getModeStr()
{
  switch (_mode)
  {
  case exit_delay:
    return "exit";
  case entry_delay:
    return "entry";
  default:
    return "none";
  }
}

uint16_t CountdownMode::getSecondsLeft()
{
  if (!isActive())
    return 0;
  int32_t left = (int32_t)(_endMillis - millis());
  if (left <= 0)
    return 0;
  return (left + 999) / 1000;
}

void CountdownMode::start(mode_t mode, uint32_t duration_ms)
{
  if (mode == none || duration_ms == 0 || duration_ms > COUNTDOWN_MAX_SEC * 1000UL)
  {
    Serial.printf("WARNING: Countdown start ignored (mode %d, %u ms).\n", mode, duration_ms);
    return;
  }

  uint32_t now = millis();
  if (mode == _mode)
  {
    int32_t local_ms = (int32_t)(_endMillis - now);
    if (abs(local_ms - (int32_t)duration_ms) > COUNTDOWN_RESYNC_TOLERANCE_MS)
    {
      Serial.printf("Countdown %s resync: %d ms -> %u ms.\n", getModeStr(), local_ms, duration_ms);
      _endMillis = now + duration_ms;
    }
    return; // a repeated start keeps a locally hidden countdown hidden
  }

  bool was_active = isActive();
  _mode = mode;
  _endMillis = now + duration_ms;
  Serial.printf("Countdown %s %s: %u s.\n", getModeStr(), was_active ? "mode change" : "start", (duration_ms + 999) / 1000);
  show();
}

void CountdownMode::stop()
{
  if (isActive())
    end("stop received");
}

void CountdownMode::hide()
{
  if (_showing)
  {
    Serial.println("Countdown hidden by button press.");
    restore();
  }
}

void CountdownMode::end(const char *reason)
{
  Serial.printf("Countdown %s ended: %s.\n", getModeStr(), reason);
  _mode = none;
  if (_showing)
    restore();
  reportHeap("after");
}

void CountdownMode::show()
{
  if (_showing)
    return; // mode change while shown: the next frame uses the new color

  reportHeap("before");
  _savedEnabled = _tfts->isEnabled();
  _savedDimming = _tfts->dimming;

  if (!_savedEnabled)
  {
#ifdef HARDWARE_ELEKSTUBE_CLOCK
    _tfts->reinit();
#else
    _tfts->enableAllDisplays();
#endif
  }
  _tfts->dimming = 255; // ignore night dimming; it's an alert
  _tfts->ProcessUpdatedDimming();

  _tfts->chip_select.setAll();
  _tfts->fillScreen(TFT_BLACK);

  _digits.reset();
  _phase = 0.5f;
  _lastPhaseMillis = millis();
  _lastFrameMillis = 0;
  _lastHeapReport = millis();
  _showing = true;
}

void CountdownMode::restore()
{
  _showing = false;
  _digits.cancel();
  _backlights->clearOverride();

  _tfts->dimming = _savedDimming;
  _tfts->ProcessUpdatedDimming();
  // Now playing takes the displays back by itself: don't draw the clock in between.
  bool claimed = _displayClaimed && _displayClaimed();
  bool redrawn = false;
#ifdef DIMMING
  // Night dimming is paused while the countdown is shown. If a day/night boundary passed meanwhile,
  // apply it now instead of keeping the brightness saved at show() (check() redraws if it changes).
  if (_dimming && !claimed)
    redrawn = _dimming->check();
#endif
  if (_savedEnabled)
  {
    if (!redrawn && !claimed)
      updateClockDisplay(*_tfts, *_uclock, TFTs::force);
  }
  else
  {
    _tfts->chip_select.setAll();
    _tfts->fillScreen(TFT_BLACK);
    _tfts->disableAllDisplays();
  }
}

void CountdownMode::loop()
{
  if (!isActive())
    return;

  uint32_t now = millis();
  if ((int32_t)(_endMillis - now) <= 0)
  {
    end("reached 0");
    return;
  }
  if (!_showing)
    return;

  uint16_t seconds_left = getSecondsLeft();

  if (now - _lastHeapReport >= 10000)
  {
    _lastHeapReport = now;
    reportHeap("during");
  }

  // Pulse: the period follows the seconds left every frame (so a start or resync below a threshold
  // gets the right tier at once), and the phase accumulates, so a tier change doesn't jump.
  bool entry = (_mode == entry_delay);
  uint32_t rgb = entry ? COUNTDOWN_ENTRY_RGB : COUNTDOWN_EXIT_RGB;
  uint32_t period_ms;
  if (seconds_left <= COUNTDOWN_PULSE_FAST_AT_SEC)
    period_ms = entry ? COUNTDOWN_ENTRY_PERIOD_FAST_MS : COUNTDOWN_EXIT_PERIOD_FAST_MS;
  else if (seconds_left <= COUNTDOWN_PULSE_MEDIUM_AT_SEC)
    period_ms = entry ? COUNTDOWN_ENTRY_PERIOD_MEDIUM_MS : COUNTDOWN_EXIT_PERIOD_MEDIUM_MS;
  else
    period_ms = entry ? COUNTDOWN_ENTRY_PERIOD_SLOW_MS : COUNTDOWN_EXIT_PERIOD_SLOW_MS;
  _phase += float(now - _lastPhaseMillis) / period_ms;
  _phase -= floorf(_phase);
  _lastPhaseMillis = now;

  float intensity = COUNTDOWN_MIN_INTENSITY + (1.0f - COUNTDOWN_MIN_INTENSITY) * (0.5f - 0.5f * cosf(2.0f * M_PI * _phase));
  uint8_t r = uint8_t(((rgb >> 16) & 0xFF) * intensity);
  uint8_t g = uint8_t(((rgb >> 8) & 0xFF) * intensity);
  uint8_t b = uint8_t((rgb & 0xFF) * intensity);

  _backlights->setOverride(Adafruit_NeoPixel::Color(r, g, b));

  if (now - _lastFrameMillis >= COUNTDOWN_FRAME_MS)
  {
    _lastFrameMillis = now;
    _tfts->chip_select.setDigitMap(COUNTDOWN_OUTER_MAP);
    _tfts->fillScreen(_tfts->color565(r, g, b));
    return; // digit work in the next loop keeps each loop short
  }

  _digits.draw(seconds_left, -1, COUNTDOWN_DIGIT_BUDGET_MS);
}

void CountdownMode::reportHeap(const char *when)
{
  Serial.printf("Countdown heap %s: free %u, min free %u, largest block %u bytes.\n", when,
                ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
}
