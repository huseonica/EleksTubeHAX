#include "MQTTCommandProcessor.h"
#include "DisplayHelpers.h"

#if defined(MQTT_PLAIN_ENABLED) || defined(MQTT_HOME_ASSISTANT)

#define MQTT_SAVE_PREFERENCES_AFTER_SEC 60

void MQTTCommandProcessor::begin(TFTs *tfts, Backlights *backlights, Clock *uclock, StoredConfig *config, Menu *menu, CountdownMode *countdown, NowPlayingMode *nowPlaying)
{
  _countdown = countdown;
  _nowPlaying = nowPlaying;
  _tfts = tfts;
  _backlights = backlights;
  _uclock = uclock;
  _config = config;
  _menu = menu;
}

void MQTTCommandProcessor::loop()
{
  MQTTLoopFrequently();
  processCommands();
  updateStatus();
  MQTTReportCountdown(false);
  MQTTReportNowPlaying(false);

  if (_lastCommandExecuted != (uint32_t)-1)
  {
    if (((millis() - _lastCommandExecuted) > (MQTT_SAVE_PREFERENCES_AFTER_SEC * 1000)) && _menu->getState() == Menu::idle)
    {
      _lastCommandExecuted = (uint32_t)-1;
      Serial.print("Saving config...");
      _config->save();
      Serial.println(" Done.");
    }
  }
}

void MQTTCommandProcessor::loopInFreeTime()
{
  MQTTLoopInFreeTime();
}

void MQTTCommandProcessor::processCommands()
{
  if (MQTTCommandCountdownReceived)
    handleCountdown();
  if (MQTTCommandNowPlayingReceived)
  {
    MQTTCommandNowPlayingReceived = false;
    _nowPlaying->handleMessage(MQTTCommandNowPlaying);
  }

  // While the countdown owns the displays, main/back light commands stay queued (their flags stay set,
  // the latest values are kept) and are applied once the normal display is restored.
  bool lightCommandsAllowed = !_countdown->isShowing();

  bool commandReceived =
      MQTTCommandUseTwelveHoursReceived ||
      MQTTCommandBlankZeroHoursReceived ||
      MQTTCommandPulseBpmReceived ||
      MQTTCommandBreathBpmReceived ||
      MQTTCommandRainbowSecReceived;
  if (lightCommandsAllowed)
    commandReceived = commandReceived ||
                      MQTTCommandMainPowerReceived ||
                      MQTTCommandBackPowerReceived ||
                      MQTTCommandStateReceived ||
                      MQTTCommandBrightnessReceived ||
                      MQTTCommandMainBrightnessReceived ||
                      MQTTCommandBackBrightnessReceived ||
                      MQTTCommandPatternReceived ||
                      MQTTCommandBackPatternReceived ||
                      MQTTCommandBackColorPhaseReceived ||
                      MQTTCommandBackSaturationReceived ||
                      MQTTCommandGraphicReceived ||
                      MQTTCommandMainGraphicReceived;

  if (lightCommandsAllowed)
  {
    if (MQTTCommandMainPowerReceived)
      handleMainPower();
    if (MQTTCommandBackPowerReceived)
      handleBackPower();
    if (MQTTCommandStateReceived)
      handleState();
    if (MQTTCommandMainBrightnessReceived)
      handleMainBrightness();
    if (MQTTCommandBackBrightnessReceived)
      handleBackBrightness();
    if (MQTTCommandPatternReceived)
      handlePattern();
    if (MQTTCommandBackPatternReceived)
      handleBackPattern();
    if (MQTTCommandBackColorPhaseReceived)
      handleBackColorPhase();
    if (MQTTCommandBackSaturationReceived)
      handleBackSaturation();
    if (MQTTCommandGraphicReceived)
      handleGraphic();
    if (MQTTCommandMainGraphicReceived)
      handleMainGraphic();
    MQTTCommandBrightnessReceived = false; // not used in Home Assistant mode
  }
  if (MQTTCommandUseTwelveHoursReceived)
    handleUseTwelveHours();
  if (MQTTCommandBlankZeroHoursReceived)
    handleBlankZeroHours();
  if (MQTTCommandPulseBpmReceived)
    handlePulseBpm();
  if (MQTTCommandBreathBpmReceived)
    handleBreathBpm();
  if (MQTTCommandRainbowSecReceived)
    handleRainbowSec();

  if (commandReceived)
  {
    _lastCommandExecuted = millis();
    MQTTReportBackEverything(true);
  }
}

void MQTTCommandProcessor::updateStatus()
{
  // While the countdown is shown, report the display state that will be restored, so Home Assistant doesn't see it change.
  MQTTStatusMainPower = _countdown->isShowing() ? _countdown->getSavedDisplayEnabled() : _tfts->isEnabled();
  MQTTStatusBackPower = _backlights->getPower();
  MQTTStatusState = (_uclock->getActiveGraphicIdx() + 1) * 5;
  MQTTStatusBrightness = _backlights->getIntensity();
  MQTTStatusMainBrightness = _countdown->isShowing() ? _countdown->getSavedDimming() : _tfts->dimming;
  MQTTStatusBackBrightness = _backlights->getIntensity();
  strcpy(MQTTStatusPattern, _backlights->getPatternStr().c_str());
  strcpy(MQTTStatusBackPattern, _backlights->getPatternStr().c_str());
  _backlights->getPatternStr().toCharArray(MQTTStatusBackPattern, _backlights->getPatternStr().length() + 1);
  MQTTStatusBackColorPhase = _backlights->getColorPhase();
  MQTTStatusBackSaturation = _backlights->getSaturation();
  MQTTStatusGraphic = _uclock->getActiveGraphicIdx();
  MQTTStatusMainGraphic = _uclock->getActiveGraphicIdx();
  MQTTStatusUseTwelveHours = _uclock->getTwelveHour();
  MQTTStatusBlankZeroHours = _uclock->getBlankHoursZero();
  MQTTStatusPulseBpm = _backlights->getPulseRate();
  MQTTStatusBreathBpm = _backlights->getBreathRate();
  MQTTStatusRainbowSec = _backlights->getRainbowDuration();
  MQTTStatusCountdownActive = _countdown->isActive();
  MQTTStatusCountdownHidden = _countdown->isHidden();
  strcpy(MQTTStatusCountdownMode, _countdown->getModeStr());
  MQTTStatusCountdownSeconds = _countdown->getSecondsLeft();
  MQTTStatusNowPlayingActive = _nowPlaying->isActive();
  MQTTStatusNowPlayingHidden = _nowPlaying->isHidden();
  MQTTStatusNowPlayingState = _nowPlaying->getStateStr();
  MQTTStatusNowPlayingTitle = _nowPlaying->getTitle();
}

// After a main display change: redraw the clock, or let now playing redraw itself if it's shown.
// A face change while now playing is shown only affects tubes 3-6, which notice it by themselves.
void MQTTCommandProcessor::refreshMainDisplay(bool faceOnly)
{
  if (_nowPlaying->isShowing())
  {
    if (!faceOnly)
      _nowPlaying->redraw();
  }
  else
  {
    updateClockDisplay(*_tfts, *_uclock, TFTs::force);
  }
}

void MQTTCommandProcessor::handleCountdown()
{
  MQTTCommandCountdownReceived = false;
  if (strcmp(MQTTCommandCountdownMode, "stop") == 0)
    _countdown->stop();
  else if (strcmp(MQTTCommandCountdownMode, "exit") == 0)
    _countdown->start(CountdownMode::exit_delay, MQTTCommandCountdownMs);
  else if (strcmp(MQTTCommandCountdownMode, "entry") == 0)
    _countdown->start(CountdownMode::entry_delay, MQTTCommandCountdownMs);
}

void MQTTCommandProcessor::handleMainPower()
{
  MQTTCommandMainPowerReceived = false;
  if (MQTTCommandMainPower)
  {
    if (!_tfts->isEnabled())
    {
#ifdef HARDWARE_ELEKSTUBE_CLOCK
      _tfts->reinit();
#else
      _tfts->enableAllDisplays();
#endif
      refreshMainDisplay(false);
    }
  }
  else
  {
    _tfts->chip_select.setAll();
    _tfts->fillScreen(TFT_BLACK);
    _tfts->disableAllDisplays();
  }
}

void MQTTCommandProcessor::handleBackPower()
{
  MQTTCommandBackPowerReceived = false;
  if (MQTTCommandBackPower)
    _backlights->PowerOn();
  else
    _backlights->PowerOff();
}

void MQTTCommandProcessor::handleState()
{
  MQTTCommandStateReceived = false;
  randomSeed(millis());
  uint8_t idx;
  if (MQTTCommandState >= 90)
    idx = random(1, _tfts->NumberOfClockFaces + 1);
  else
    idx = (MQTTCommandState / 5) - 1;

  Serial.printf("Graphic change request from MQTT; command: %d, index: %d\n", MQTTCommandState, idx);
  _uclock->setClockGraphicsIdx(idx);
  _tfts->current_graphic = _uclock->getActiveGraphicIdx();
  refreshMainDisplay(true);
}

void MQTTCommandProcessor::handleMainBrightness()
{
  MQTTCommandMainBrightnessReceived = false;
  _tfts->dimming = MQTTCommandMainBrightness;
  _tfts->ProcessUpdatedDimming();
  refreshMainDisplay(false);
}

void MQTTCommandProcessor::handleBackBrightness()
{
  MQTTCommandBackBrightnessReceived = false;
  _backlights->setIntensity(uint8_t(MQTTCommandBackBrightness));
}

void MQTTCommandProcessor::handlePattern()
{
  MQTTCommandPatternReceived = false;
  for (int8_t i = 0; i < Backlights::num_patterns; i++)
  {
    if (strcmp(MQTTCommandPattern, (Backlights::patterns_str[i]).c_str()) == 0)
    {
      _backlights->setPattern(Backlights::patterns(i));
      break;
    }
  }
}

void MQTTCommandProcessor::handleBackPattern()
{
  MQTTCommandBackPatternReceived = false;
  for (int8_t i = 0; i < Backlights::num_patterns; i++)
  {
    if (strcmp(MQTTCommandBackPattern, (Backlights::patterns_str[i]).c_str()) == 0)
    {
      _backlights->setPattern(Backlights::patterns(i));
      break;
    }
  }
}

void MQTTCommandProcessor::handleBackColorPhase()
{
  MQTTCommandBackColorPhaseReceived = false;
  _backlights->setColorPhase(MQTTCommandBackColorPhase);
}

void MQTTCommandProcessor::handleBackSaturation()
{
  MQTTCommandBackSaturationReceived = false;
  _backlights->setSaturation(MQTTCommandBackSaturation);
}

void MQTTCommandProcessor::handleGraphic()
{
  MQTTCommandGraphicReceived = false;
  _uclock->setClockGraphicsIdx(MQTTCommandGraphic);
  _tfts->current_graphic = _uclock->getActiveGraphicIdx();
  refreshMainDisplay(true);
}

void MQTTCommandProcessor::handleMainGraphic()
{
  MQTTCommandMainGraphicReceived = false;
  _uclock->setClockGraphicsIdx(MQTTCommandMainGraphic);
  _tfts->current_graphic = _uclock->getActiveGraphicIdx();
  refreshMainDisplay(true);
}

void MQTTCommandProcessor::handleUseTwelveHours()
{
  MQTTCommandUseTwelveHoursReceived = false;
  _uclock->setTwelveHour(MQTTCommandUseTwelveHours);
}

void MQTTCommandProcessor::handleBlankZeroHours()
{
  MQTTCommandBlankZeroHoursReceived = false;
  _uclock->setBlankHoursZero(MQTTCommandBlankZeroHours);
}

void MQTTCommandProcessor::handlePulseBpm()
{
  MQTTCommandPulseBpmReceived = false;
  _backlights->setPulseRate(MQTTCommandPulseBpm);
}

void MQTTCommandProcessor::handleBreathBpm()
{
  MQTTCommandBreathBpmReceived = false;
  _backlights->setBreathRate(MQTTCommandBreathBpm);
}

void MQTTCommandProcessor::handleRainbowSec()
{
  MQTTCommandRainbowSecReceived = false;
  _backlights->setRainbowDuration(MQTTCommandRainbowSec);
}

#endif
