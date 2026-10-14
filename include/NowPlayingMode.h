#ifndef NOW_PLAYING_MODE_H
#define NOW_PLAYING_MODE_H

/*
 * "Now playing" screen, driven by Home Assistant over MQTT.
 *
 * Display-only and RAM-only, like the countdown: nothing is written to NVS, and it falls back to the
 * clock on "stop", on a button press, or when Home Assistant stops sending updates.
 *   Tube 1: play triangle / pause bars.
 *   Tube 2: title, artist, album, playlist, then elapsed / total, track number, shuffle/repeat,
 *           next track, format and a progress bar.
 *   Tubes 3-6: time remaining as M M S S with the current clock face.
 * The LED backlight is left alone. The alarm countdown has priority over this mode.
 */

#include "GLOBAL_DEFINES.h"
#include "TFTs.h"
#include "Clock.h"
#include "SlicedDigits.h"

// One nowplaying/set message, strings already folded to printable ASCII.
struct NowPlayingMessage
{
  char state[8]; // playing | paused | stop
  char title[100];
  char artist[100];
  char album[100];
  char playlist[64];
  char next[112];
  char format[32];
  char repeat[8]; // off | all | one, empty = unknown
  int32_t positionMs; // -1 = missing
  int32_t durationMs; // <= 0 = unknown
  int16_t index;    // -1 = missing
  int16_t total;    // -1 = missing
  int8_t shuffle;   // -1 = missing, 0, 1
};

// Copies UTF-8 text as printable ASCII: common accented Latin letters lose their accents, typographic
// punctuation becomes plain, emoji and symbols are dropped and other scripts become a single '?'.
void nowPlayingFoldToAscii(const char *utf8, char *out, size_t out_size);

class NowPlayingMode
{
public:
  void begin(TFTs *tfts, Clock *uclock);
  void handleMessage(const NowPlayingMessage &msg);
  void loop(bool allowed); // allowed: false while the countdown owns the displays
  void hide();             // button press: back to the clock until the next track
  void redraw();           // displays were re-enabled or the brightness changed

  bool isActive() { return _active; }
  bool isShowing() { return _showing; }
  bool isHidden() { return _active && _hidden; }
  bool wantsDisplay() { return _active && !_hidden; }
  const char *getStateStr() { return !_active ? "none" : (_playing ? "playing" : "paused"); }
  const char *getTitle() { return _active ? _msg.title : ""; }

private:
  TFTs *_tfts = nullptr;
  Clock *_uclock = nullptr;
  TFT_eSprite *_strip = nullptr; // one text line, for flicker-free redraws

  bool _active = false;
  bool _playing = false;
  bool _hidden = false;
  bool _showing = false;
  bool _fullRedraw = false;

  NowPlayingMessage _msg;

  // Position model: position(now) = _posMs + (playing ? now - _syncMillis : 0).
  uint32_t _posMs = 0;
  uint32_t _syncMillis = 0;
  uint32_t _durationMs = 0; // 0 = unknown: tubes 3-6 count the elapsed time instead
  uint32_t _lastMsgMillis = 0;
  uint32_t _timeoutMs = 0;

  // Tube 2 layout, rebuilt on every track/text change.
  struct Line
  {
    const char *text;
    int16_t y;
    int16_t width;
    uint16_t color;
    bool bold;
  };
  static const uint8_t maxLines = 8;
  Line _lines[maxLines];
  uint8_t _lineCount = 0;
  char _titleFirst[100]; // first line of a wrapped title
  char _nextText[120];
  int16_t _dividerY = 0;
  int16_t _timeY = 0;
  int16_t _flagsY = -1; // -1 = no track number / shuffle / repeat line
  bool _layoutDirty = true;
  bool _flagsDirty = true;
  bool _iconDirty = true;
  int32_t _shownSecond = -1; // elapsed second last drawn on the time line and progress bar

  // Marquee: one long line scrolls at a time, the others show their start.
  int8_t _marqueeLine = -1; // line scrolling now, -1 = pausing between lines
  int8_t _marqueeLast = -1; // line that scrolled last
  uint32_t _marqueeStart = 0;
  int16_t _marqueeOffset = 0;

  SlicedDigits _digits;
  uint32_t _lastHeapReport = 0;

  uint32_t positionMs(uint32_t now);
  void end(const char *reason);
  void show();
  void restore();
  void freeStrip();
  uint16_t dim(uint16_t color);

  void buildLayout();
  void drawIcon();
  void drawInfoStatic();
  void drawFlags();
  void drawTimeAndProgress(uint32_t elapsed_s);
  void drawLine(const Line &line, int16_t offset);
  void stepMarquee(uint32_t now);
  void reportHeap(const char *when);
};

#endif // NOW_PLAYING_MODE_H
