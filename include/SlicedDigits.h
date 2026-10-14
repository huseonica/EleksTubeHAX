#ifndef SLICED_DIGITS_H
#define SLICED_DIGITS_H

/*
 * Draws M M S S on four tubes with the current clock face, in small time slices.
 *
 * Used by the countdown and now-playing modes: there isn't enough RAM to preload a face's 10 images,
 * so each digit image is decoded into the shared image buffer a few ms at a time and pushed in row
 * blocks, which keeps every main loop short.
 */

#include "GLOBAL_DEFINES.h"
#include "TFTs.h"

class SlicedDigits
{
public:
  // tubes: the four displays in drawing priority order: S ones, S tens, M ones, M tens.
  void begin(TFTs *tfts, const uint8_t tubes[4]);
  void reset();  // every tube needs drawing again
  void cancel(); // stop a load in progress (before someone else uses the image buffer)

  // seconds: 0..5999 (99:59). preload_step: the next value to preload once everything is drawn
  // (-1 counting down, +1 counting up, 0 none).
  void draw(uint16_t seconds, int8_t preload_step, uint32_t budget_ms);

private:
  TFTs *_tfts = nullptr;
  uint8_t _tubes[4];

  uint8_t _shown[4];
  uint8_t _face = 0;
  int8_t _job = -1; // index into _shown being drawn, -1 = none
  uint8_t _jobValue = 0;
  bool _jobPushing = false;
  uint16_t _pushRow = 0;
  uint8_t _loadingFile = 255;

  int8_t loadImage(uint8_t file_index, uint32_t budget_ms);
};

#endif // SLICED_DIGITS_H
