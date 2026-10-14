#include "SlicedDigits.h"

#define SLICED_DIGITS_PUSH_ROWS 80

void SlicedDigits::begin(TFTs *tfts, const uint8_t tubes[4])
{
  _tfts = tfts;
  for (uint8_t i = 0; i < 4; i++)
    _tubes[i] = tubes[i];
  reset();
}

void SlicedDigits::reset()
{
  for (uint8_t i = 0; i < 4; i++)
    _shown[i] = TFTs::blanked;
  _job = -1;
  _face = _tfts ? _tfts->current_graphic : 0;
}

void SlicedDigits::cancel()
{
  if (_loadingFile != 255)
    _tfts->CancelImageLoad();
  _loadingFile = 255;
  _job = -1;
}

// Returns 1 when the image is in the buffer, 0 while still loading, -1 on error.
int8_t SlicedDigits::loadImage(uint8_t file_index, uint32_t budget_ms)
{
  if (_tfts->IsImageInBuffer(file_index))
    return 1;
  if (_loadingFile != file_index)
  {
    _loadingFile = file_index;
    if (!_tfts->BeginImageLoad(file_index))
    {
      _loadingFile = 255;
      return -1;
    }
  }
  if (!_tfts->ContinueImageLoad(budget_ms))
    return 0;
  _loadingFile = 255;
  return _tfts->IsImageInBuffer(file_index) ? 1 : -1;
}

void SlicedDigits::draw(uint16_t seconds, int8_t preload_step, uint32_t budget_ms)
{
  if (seconds > 5999)
    seconds = 5999;
  uint8_t target[4] = {
      uint8_t(seconds % 10),
      uint8_t((seconds % 60) / 10),
      uint8_t((seconds / 60) % 10),
      uint8_t((seconds / 600) % 10)};

  uint8_t face = _tfts->current_graphic;
  if (face != _face)
  {
    // Clock face changed (menu or Home Assistant): redraw all four tubes with the new one.
    cancel();
    reset();
  }

  uint32_t started = millis();
  while (millis() - started < budget_ms)
  {
    uint32_t budget_left = budget_ms - (millis() - started);

    if (_job >= 0 && target[_job] != _jobValue)
      _job = -1; // value changed while drawing: start over with the new one

    if (_job < 0)
    {
      for (int8_t i = 0; i < 4; i++)
      {
        if (_shown[i] != target[i])
        {
          _job = i;
          _jobValue = target[i];
          _jobPushing = false;
          break;
        }
      }
      if (_job < 0)
      {
        // Everything is up to date: preload the next seconds digit so the next tick is only a push.
        if (preload_step < 0 && seconds > 1)
          loadImage(face * 10 + (seconds - 1) % 10, budget_left);
        else if (preload_step > 0 && seconds < 5999)
          loadImage(face * 10 + (seconds + 1) % 10, budget_left);
        return;
      }
    }

    uint8_t tube = _tubes[_job];
    if (!_jobPushing)
    {
      int8_t loaded = loadImage(face * 10 + _jobValue, budget_left);
      if (loaded == 0)
        return;
      if (loaded < 0)
      {
        // Missing or broken image: leave the tube black instead of retrying every loop.
        _tfts->chip_select.setDigit(tube);
        _tfts->fillScreen(TFT_BLACK);
        _shown[_job] = _jobValue;
        _job = -1;
        continue;
      }
      _jobPushing = true;
      _pushRow = 0;
    }

    _tfts->chip_select.setDigit(tube);
    _tfts->PushBufferRows(_pushRow, SLICED_DIGITS_PUSH_ROWS);
    _pushRow += SLICED_DIGITS_PUSH_ROWS;
    if (_pushRow >= TFT_HEIGHT)
    {
      _shown[_job] = _jobValue;
      _job = -1;
    }
  }
}
