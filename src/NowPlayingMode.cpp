#include "NowPlayingMode.h"
#include "DisplayHelpers.h"

#define NP_RESYNC_TOLERANCE_MS 1000
#define NP_TIMEOUT_PLAYING_EXTRA_MS 60000UL // playing: remaining time at the last message + this
#define NP_TIMEOUT_PAUSED_MS 600000UL       // paused (or unknown duration): 10 minutes
#define NP_DIGIT_BUDGET_MS 12               // max time per loop spent on loading/pushing digit images
#define NP_HEAP_REPORT_MS 60000UL

// Tube 2 layout (135 x 240). Font 2 is 16 px high, ASCII only.
#define NP_FONT 2
#define NP_FONT_H 16
#define NP_X 4
#define NP_W (TFT_WIDTH - 2 * NP_X)
#define NP_TOP 8
#define NP_PITCH 20
#define NP_BAR_Y (TFT_HEIGHT - 10)
#define NP_BAR_H 4

// Marquee: one long line at a time, scrolling left, with a pause before the next one.
#define NP_MARQUEE_PX_PER_SEC 30
#define NP_MARQUEE_GAP 32
#define NP_MARQUEE_PAUSE_MS 2000

#define NP_RGB(r, g, b) uint16_t((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
#define NP_SOFT_WHITE NP_RGB(225, 225, 215)
#define NP_ACCENT NP_RGB(110, 150, 190) // muted blue
#define NP_GREY_1 NP_RGB(200, 200, 200)
#define NP_GREY_2 NP_RGB(150, 150, 150)
#define NP_OFF NP_RGB(70, 70, 70)
#define NP_DIVIDER NP_RGB(60, 60, 60)
#define NP_TRACK NP_RGB(45, 45, 45)

// Tubes 3-6 in drawing priority order: S ones, S tens, M ones, M tens.
static const uint8_t nowPlayingTubes[4] = {SECONDS_ONES, SECONDS_TENS, MINUTES_ONES, MINUTES_TENS};
#define NP_ICON_TUBE HOURS_TENS // tube 1
#define NP_INFO_TUBE HOURS_ONES // tube 2

// ---------------------------------------------------------------------------------------------------
// UTF-8 -> ASCII

static const char *const npLatin1[64] = { // U+00C0..U+00FF
    "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
    "D", "N", "O", "O", "O", "O", "O", "x", "O", "U", "U", "U", "U", "Y", "Th", "ss",
    "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
    "d", "n", "o", "o", "o", "o", "o", "/", "o", "u", "u", "u", "u", "y", "th", "y"};

static const char npLatinExtA[] = // U+0100..U+017F
    "AaAaAaCcCcCcCcDd"
    "DdEeEeEeEeEeGgGg"
    "GgGgHhHhIiIiIiIi"
    "IiIiJjKkkLlLlLlL"
    "lLlNnNnNnnNnOoOo"
    "OoOoRrRrRrSsSsSs"
    "SsTtTtTtUuUuUuUu"
    "UuUuWwYyYZzZzZzs";

// Returns the replacement for one code point: "" to drop it, nullptr if it has no ASCII equivalent.
static const char *npMapCodePoint(uint32_t cp, char *one)
{
  if (cp < 0x80)
  {
    if (cp == '\t' || cp == '\n' || cp == '\r')
      return " ";
    if (cp < 0x20 || cp == 0x7F)
      return "";
    one[0] = char(cp);
    one[1] = '\0';
    return one;
  }
  if (cp < 0xA0)
    return ""; // C1 controls
  if (cp < 0xC0)
  {
    switch (cp)
    {
    case 0xA0:
      return " ";
    case 0xA1:
      return "!";
    case 0xAB:
    case 0xBB:
      return "\"";
    case 0xB4:
      return "'";
    case 0xB7:
      return "-";
    case 0xBF:
      return "?";
    default:
      return ""; // currency, (c), (R), degree and other symbols
    }
  }
  if (cp < 0x100)
    return npLatin1[cp - 0xC0];
  if (cp < 0x180)
  {
    switch (cp)
    {
    case 0x132:
      return "IJ";
    case 0x133:
      return "ij";
    case 0x152:
      return "OE";
    case 0x153:
      return "oe";
    }
    one[0] = npLatinExtA[cp - 0x100];
    one[1] = '\0';
    return one;
  }
  switch (cp)
  {
  case 0x218:
    return "S";
  case 0x219:
    return "s";
  case 0x21A:
    return "T";
  case 0x21B:
    return "t";
  case 0x2018:
  case 0x2019:
  case 0x201A:
  case 0x201B:
  case 0x2032:
    return "'";
  case 0x201C:
  case 0x201D:
  case 0x201E:
  case 0x201F:
  case 0x2033:
    return "\"";
  case 0x2026:
    return "...";
  case 0x2022:
  case 0x2027:
  case 0x2212:
    return "-";
  case 0x2039:
    return "<";
  case 0x203A:
    return ">";
  case 0x202F:
  case 0x205F:
  case 0x3000:
    return " ";
  case 0xFEFF:
    return "";
  }
  if (cp >= 0x300 && cp <= 0x36F)
    return ""; // combining accents (decomposed text): keep the base letter
  if (cp >= 0x2000 && cp <= 0x200A)
    return " ";
  if ((cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2060 && cp <= 0x206F))
    return ""; // zero-width and direction marks
  if (cp >= 0x2010 && cp <= 0x2015)
    return "-";
  if (cp >= 0x2100 && cp <= 0x2BFF)
    return ""; // letterlike symbols, arrows, math, technical, box drawing, shapes, dingbats
  if (cp >= 0xFE00 && cp <= 0xFE0F)
    return ""; // variation selectors (emoji presentation)
  if (cp >= 0xFF01 && cp <= 0xFF5E)
  {
    one[0] = char(cp - 0xFEE0); // full-width ASCII
    one[1] = '\0';
    return one;
  }
  if (cp >= 0x1F000 && cp <= 0x1FAFF)
    return ""; // emoji, flags
  if (cp >= 0xE0000)
    return ""; // tags, private use
  return nullptr;
}

void nowPlayingFoldToAscii(const char *utf8, char *out, size_t out_size)
{
  if (out_size == 0)
    return;
  const uint8_t *p = reinterpret_cast<const uint8_t *>(utf8 ? utf8 : "");
  size_t o = 0;
  bool lastSpace = true; // also trims leading spaces
  bool lastUnknown = false;
  char one[2];

  while (*p && o + 1 < out_size)
  {
    uint32_t cp;
    uint8_t n;
    uint8_t b = *p;
    if (b < 0x80)
    {
      cp = b;
      n = 1;
    }
    else if ((b & 0xE0) == 0xC0)
    {
      cp = b & 0x1F;
      n = 2;
    }
    else if ((b & 0xF0) == 0xE0)
    {
      cp = b & 0x0F;
      n = 3;
    }
    else if ((b & 0xF8) == 0xF0)
    {
      cp = b & 0x07;
      n = 4;
    }
    else
    {
      cp = 0xFFFD; // stray continuation byte or invalid lead byte
      n = 1;
    }
    for (uint8_t i = 1; i < n; i++)
    {
      if ((p[i] & 0xC0) != 0x80) // also stops at the terminating '\0'
      {
        cp = 0xFFFD;
        n = i;
        break;
      }
      cp = (cp << 6) | (p[i] & 0x3F);
    }
    p += n;

    const char *rep = npMapCodePoint(cp, one);
    if (rep == nullptr)
    {
      if (lastUnknown)
        continue; // one '?' for a run of characters from another script
      rep = "?";
      lastUnknown = true;
    }
    else if (*rep)
    {
      lastUnknown = false;
    }

    for (; *rep && o + 1 < out_size; rep++)
    {
      if (*rep == ' ')
      {
        if (lastSpace)
          continue;
        lastSpace = true;
      }
      else
      {
        lastSpace = false;
      }
      out[o++] = *rep;
    }
  }
  while (o > 0 && out[o - 1] == ' ')
    o--;
  out[o] = '\0';
}

// ---------------------------------------------------------------------------------------------------

void NowPlayingMode::begin(TFTs *tfts, Clock *uclock)
{
  _tfts = tfts;
  _uclock = uclock;
  memset(&_msg, 0, sizeof(_msg));
  _digits.begin(tfts, nowPlayingTubes);
}

uint32_t NowPlayingMode::positionMs(uint32_t now)
{
  uint32_t pos = _posMs + (_playing ? now - _syncMillis : 0);
  if (_durationMs && pos > _durationMs)
    pos = _durationMs; // hold 00:00 until the next message
  return pos;
}

void NowPlayingMode::handleMessage(const NowPlayingMessage &m)
{
  uint32_t now = millis();

  if (strcmp(m.state, "stop") == 0)
  {
    if (_active)
      end("stop received");
    _hidden = false;
    return;
  }
  bool playing = (strcmp(m.state, "playing") == 0);
  if (!playing && strcmp(m.state, "paused") != 0)
    return; // the MQTT parser only lets playing / paused / stop through

  bool newTrack = !_active || strcmp(m.title, _msg.title) != 0;
  if (newTrack && _hidden)
    Serial.println("Now playing: new track, showing again.");
  if (newTrack)
    _hidden = false;

  // Position: count locally, resync on a jump of more than 1 s (or a new track / duration).
  uint32_t localPos = _active ? positionMs(now) : 0;
  uint32_t durationMs = m.durationMs > 0 ? uint32_t(m.durationMs) : 0;
  uint32_t msgPos = m.positionMs >= 0 ? uint32_t(m.positionMs) : (newTrack ? 0 : localPos);
  if (durationMs && msgPos > durationMs)
    msgPos = durationMs;
  bool jump = newTrack || durationMs != _durationMs || abs(int32_t(msgPos - localPos)) > NP_RESYNC_TOLERANCE_MS;
  if (jump && !newTrack)
    Serial.printf("Now playing resync: %u ms -> %u ms.\n", localPos, msgPos);
  _posMs = jump ? msgPos : localPos;
  _syncMillis = now;
  _durationMs = durationMs;

  if (!_active || playing != _playing)
  {
    _iconDirty = true;
    _shownSecond = -1; // progress bar color follows the state
    Serial.printf("Now playing: %s.\n", playing ? "playing" : "paused");
  }
  _playing = playing;

  bool textChanged = newTrack ||
                     strcmp(m.artist, _msg.artist) != 0 ||
                     strcmp(m.album, _msg.album) != 0 ||
                     strcmp(m.playlist, _msg.playlist) != 0 ||
                     strcmp(m.next, _msg.next) != 0 ||
                     strcmp(m.format, _msg.format) != 0 ||
                     strcmp(m.repeat, _msg.repeat) != 0 ||
                     m.index != _msg.index || m.total != _msg.total || m.shuffle != _msg.shuffle;
  memcpy(&_msg, &m, sizeof(_msg));
  if (textChanged)
    _layoutDirty = true;
  if (newTrack)
    Serial.printf("Now playing track: \"%s\" - \"%s\", %u/%u s.\n", _msg.title, _msg.artist, _posMs / 1000, _durationMs / 1000);

  _lastMsgMillis = now;
  if (playing && _durationMs)
    _timeoutMs = (_durationMs - positionMs(now)) + NP_TIMEOUT_PLAYING_EXTRA_MS;
  else
    _timeoutMs = NP_TIMEOUT_PAUSED_MS;
  _active = true;
}

void NowPlayingMode::hide()
{
  if (_showing)
  {
    Serial.println("Now playing hidden by button press.");
    _hidden = true;
    restore();
  }
}

void NowPlayingMode::redraw()
{
  if (_showing)
    _fullRedraw = true;
}

void NowPlayingMode::end(const char *reason)
{
  Serial.printf("Now playing ended: %s.\n", reason);
  _active = false;
  _hidden = false;
  memset(&_msg, 0, sizeof(_msg));
  if (_showing)
    restore();
  else
    freeStrip();
  reportHeap("after");
}

void NowPlayingMode::show()
{
  if (!_strip)
  {
    _strip = new TFT_eSprite(_tfts);
    _strip->setColorDepth(16);
    if (_strip->createSprite(NP_W, NP_FONT_H) == nullptr)
    {
      Serial.println("WARNING: Now playing: no RAM for the text strip, drawing directly.");
      delete _strip;
      _strip = nullptr;
    }
  }
  _showing = true;
  _fullRedraw = true;
  _lastHeapReport = millis();
  Serial.println("Now playing shown.");
  reportHeap("shown");
}

void NowPlayingMode::restore()
{
  _showing = false;
  _digits.cancel();
  freeStrip();
  if (_tfts->isEnabled())
    updateClockDisplay(*_tfts, *_uclock, TFTs::force);
}

void NowPlayingMode::freeStrip()
{
  if (_strip)
  {
    _strip->deleteSprite();
    delete _strip;
    _strip = nullptr;
  }
}

uint16_t NowPlayingMode::dim(uint16_t color)
{
#ifndef DIM_SKIP_SOFTWARE_ALPHA
  if (_tfts->dimming < 255)
    return _tfts->alphaBlend(_tfts->dimming, color, TFT_BLACK);
#endif
  return color;
}

void NowPlayingMode::loop(bool allowed)
{
  if (!_active)
    return;

  uint32_t now = millis();
  if (now - _lastMsgMillis > _timeoutMs)
  {
    end("no update from Home Assistant");
    return;
  }

  if (!allowed || _hidden)
  {
    if (_showing && !allowed)
    {
      // The countdown takes the displays; it hands them back via its display-claim check.
      Serial.println("Now playing paused for the countdown.");
      _showing = false;
      _digits.cancel();
    }
    return;
  }
  if (!_showing)
    show();

  if (!_tfts->isEnabled())
  {
    _fullRedraw = true; // main display switched off from Home Assistant: draw everything when it's back
    return;
  }

  if (_fullRedraw)
  {
    _fullRedraw = false;
    _tfts->chip_select.setAll();
    _tfts->fillScreen(TFT_BLACK);
    _digits.reset();
    _iconDirty = true;
    _layoutDirty = true;
    return; // the steps below each get their own loop
  }
  if (_iconDirty)
  {
    _iconDirty = false;
    drawIcon();
    return;
  }
  if (_layoutDirty)
  {
    _layoutDirty = false;
    buildLayout();
    drawInfoStatic();
    _shownSecond = -1;
    return;
  }

  uint32_t pos = positionMs(now);
  uint32_t elapsed_s, digits_s;
  int8_t step = 0;
  if (_durationMs)
  {
    uint32_t duration_s = (_durationMs + 500) / 1000;
    uint32_t remaining_s = (_durationMs - pos + 999) / 1000;
    elapsed_s = duration_s > remaining_s ? duration_s - remaining_s : 0;
    digits_s = remaining_s;
    if (_playing)
      step = -1;
  }
  else
  {
    elapsed_s = pos / 1000;
    digits_s = elapsed_s;
    if (_playing)
      step = 1;
  }

  if (int32_t(elapsed_s) != _shownSecond)
  {
    _shownSecond = elapsed_s;
    drawTimeAndProgress(elapsed_s);
  }
  stepMarquee(now);
  _digits.draw(digits_s > 5999 ? 5999 : digits_s, step, NP_DIGIT_BUDGET_MS);

  if (now - _lastHeapReport >= NP_HEAP_REPORT_MS)
  {
    _lastHeapReport = now;
    reportHeap("during");
  }
}

// ---------------------------------------------------------------------------------------------------
// Drawing

void NowPlayingMode::drawIcon()
{
  _tfts->chip_select.setDigit(NP_ICON_TUBE);
  _tfts->fillScreen(TFT_BLACK);
  if (_playing)
  {
    // Triangle shifted right so its visual center sits in the middle of the tube.
    _tfts->fillTriangle(45, 75, 45, 165, 113, 120, dim(NP_SOFT_WHITE));
  }
  else
  {
    uint16_t c = dim(NP_ACCENT);
    _tfts->fillRoundRect(37, 78, 22, 84, 4, c);
    _tfts->fillRoundRect(76, 78, 22, 84, 4, c);
  }
}

void NowPlayingMode::buildLayout()
{
  _lineCount = 0;
  int16_t y = NP_TOP;
  auto add = [&](const char *text, uint16_t color, bool bold)
  {
    if (!*text || _lineCount >= maxLines)
      return;
    Line &l = _lines[_lineCount++];
    l.text = text;
    l.y = y;
    l.width = _tfts->textWidth(text, NP_FONT) + (bold ? 1 : 0);
    l.color = color;
    l.bold = bold;
    y += NP_PITCH;
  };

  // Title: up to 2 lines, broken at a space; a second line that's still too long scrolls.
  const char *title = _msg.title;
  if (*title && _tfts->textWidth(title, NP_FONT) + 1 > NP_W)
  {
    size_t len = strlen(title);
    size_t brk = 0;
    char tmp[sizeof(_titleFirst)];
    for (size_t i = 1; i <= len && i < sizeof(tmp); i++)
    {
      if (title[i] != ' ' && title[i] != '\0')
        continue;
      memcpy(tmp, title, i);
      tmp[i] = '\0';
      if (_tfts->textWidth(tmp, NP_FONT) + 1 > NP_W)
        break;
      brk = i;
    }
    if (brk == 0)
    {
      // First word alone is too wide: break inside it.
      for (size_t i = 1; i < len && i < sizeof(tmp); i++)
      {
        memcpy(tmp, title, i);
        tmp[i] = '\0';
        if (_tfts->textWidth(tmp, NP_FONT) + 1 > NP_W)
          break;
        brk = i;
      }
    }
    memcpy(_titleFirst, title, brk);
    _titleFirst[brk] = '\0';
    const char *rest = title + brk;
    while (*rest == ' ')
      rest++;
    add(_titleFirst, NP_SOFT_WHITE, true);
    add(rest, NP_SOFT_WHITE, true);
  }
  else
  {
    add(title, NP_SOFT_WHITE, true);
  }
  add(_msg.artist, NP_GREY_1, false);
  add(_msg.album, NP_GREY_2, false);
  add(_msg.playlist, NP_ACCENT, false);

  _dividerY = y + 1;
  y += 8;
  _timeY = y;
  y += NP_PITCH;
  if (_msg.index >= 0 || _msg.shuffle >= 0 || _msg.repeat[0])
  {
    _flagsY = y;
    y += NP_PITCH;
  }
  else
  {
    _flagsY = -1;
  }
  _nextText[0] = '\0';
  if (_msg.next[0])
    snprintf(_nextText, sizeof(_nextText), "Next: %s", _msg.next);
  add(_nextText, NP_GREY_2, false);
  add(_msg.format, NP_ACCENT, false);

  _marqueeLine = -1;
  _marqueeLast = -1;
  _marqueeStart = millis() + NP_MARQUEE_PAUSE_MS;
}

// Draws one line, scrolled left by offset pixels (wrapping around with a gap).
void NowPlayingMode::drawLine(const Line &line, int16_t offset)
{
  _tfts->chip_select.setDigit(NP_INFO_TUBE);
  uint16_t color = dim(line.color);
  if (_strip)
  {
    _strip->fillSprite(TFT_BLACK);
    _strip->setTextFont(NP_FONT);
    _strip->setTextColor(color);
    for (int16_t x = -offset; x < NP_W; x += line.width + NP_MARQUEE_GAP)
    {
      _strip->drawString(line.text, x, 0);
      if (line.bold)
        _strip->drawString(line.text, x + 1, 0);
      if (offset == 0)
        break;
    }
    _strip->pushSprite(NP_X, line.y);
  }
  else
  {
    _tfts->fillRect(NP_X, line.y, NP_W, NP_FONT_H, TFT_BLACK);
    _tfts->setTextFont(NP_FONT);
    _tfts->setTextColor(color);
    _tfts->drawString(line.text, NP_X, line.y);
  }
}

void NowPlayingMode::drawInfoStatic()
{
  _tfts->chip_select.setDigit(NP_INFO_TUBE);
  _tfts->fillScreen(TFT_BLACK);
  for (uint8_t i = 0; i < _lineCount; i++)
    drawLine(_lines[i], 0);
  _tfts->chip_select.setDigit(NP_INFO_TUBE);
  _tfts->drawFastHLine(NP_X, _dividerY, NP_W, dim(NP_DIVIDER));
  drawFlags();
}

// "3/108" on the left, SHUF and REP / REP1 on the right (bright = on, dark = off).
void NowPlayingMode::drawFlags()
{
  if (_flagsY < 0)
    return;
  char index[16] = "";
  if (_msg.index >= 0 && _msg.total > 0)
    snprintf(index, sizeof(index), "%d/%d", _msg.index, _msg.total);
  else if (_msg.index >= 0)
    snprintf(index, sizeof(index), "%d", _msg.index);

  const char *rep = nullptr;
  bool repOn = false;
  if (_msg.repeat[0])
  {
    repOn = strcmp(_msg.repeat, "off") != 0;
    rep = strcmp(_msg.repeat, "one") == 0 ? "REP1" : "REP";
  }

  TFT_eSPI *g = _strip ? static_cast<TFT_eSPI *>(_strip) : static_cast<TFT_eSPI *>(_tfts);
  int16_t x0 = _strip ? 0 : NP_X;
  int16_t y0 = _strip ? 0 : _flagsY;
  _tfts->chip_select.setDigit(NP_INFO_TUBE);
  if (_strip)
    _strip->fillSprite(TFT_BLACK);
  else
    _tfts->fillRect(NP_X, _flagsY, NP_W, NP_FONT_H, TFT_BLACK);
  g->setTextFont(NP_FONT);

  g->setTextColor(dim(NP_GREY_1));
  g->drawString(index, x0, y0);
  int16_t x = x0 + NP_W;
  if (rep)
  {
    x -= _tfts->textWidth(rep, NP_FONT);
    g->setTextColor(dim(repOn ? NP_ACCENT : NP_OFF));
    g->drawString(rep, x, y0);
    x -= 8;
  }
  if (_msg.shuffle >= 0)
  {
    x -= _tfts->textWidth("SHUF", NP_FONT);
    g->setTextColor(dim(_msg.shuffle ? NP_ACCENT : NP_OFF));
    g->drawString("SHUF", x, y0);
  }
  if (_strip)
    _strip->pushSprite(NP_X, _flagsY);
}

static void npFormatTime(char *out, size_t size, uint32_t s)
{
  if (s >= 3600)
    snprintf(out, size, "%u:%02u:%02u", s / 3600, (s / 60) % 60, s % 60);
  else
    snprintf(out, size, "%u:%02u", s / 60, s % 60);
}

void NowPlayingMode::drawTimeAndProgress(uint32_t elapsed_s)
{
  char elapsed[12], total[12], text[28];
  npFormatTime(elapsed, sizeof(elapsed), elapsed_s);
  if (_durationMs)
  {
    npFormatTime(total, sizeof(total), (_durationMs + 500) / 1000);
    snprintf(text, sizeof(text), "%s / %s", elapsed, total);
  }
  else
  {
    snprintf(text, sizeof(text), "%s", elapsed);
  }
  Line line = {text, _timeY, 0, NP_SOFT_WHITE, false};
  drawLine(line, 0);

  if (_durationMs)
  {
    uint32_t duration_s = (_durationMs + 500) / 1000;
    int16_t fill = duration_s ? int16_t(uint32_t(NP_W) * (elapsed_s > duration_s ? duration_s : elapsed_s) / duration_s) : 0;
    _tfts->chip_select.setDigit(NP_INFO_TUBE);
    if (fill > 0)
      _tfts->fillRect(NP_X, NP_BAR_Y, fill, NP_BAR_H, dim(_playing ? NP_SOFT_WHITE : NP_ACCENT));
    if (fill < NP_W)
      _tfts->fillRect(NP_X + fill, NP_BAR_Y, NP_W - fill, NP_BAR_H, dim(NP_TRACK));
  }
}

void NowPlayingMode::stepMarquee(uint32_t now)
{
  if (!_strip)
    return;
  if (_marqueeLine < 0)
  {
    if (int32_t(now - _marqueeStart) < 0)
      return; // pause between lines
    for (uint8_t n = 1; n <= _lineCount; n++)
    {
      uint8_t i = (_marqueeLast + n + _lineCount) % _lineCount;
      if (_lines[i].width > NP_W)
      {
        _marqueeLine = i;
        _marqueeStart = now;
        _marqueeOffset = 0;
        break;
      }
    }
    if (_marqueeLine < 0)
    {
      _marqueeStart = now + NP_MARQUEE_PAUSE_MS; // nothing too long: look again later
      return;
    }
  }

  const Line &line = _lines[_marqueeLine];
  int32_t offset = int32_t((now - _marqueeStart) * NP_MARQUEE_PX_PER_SEC / 1000);
  if (offset >= line.width + NP_MARQUEE_GAP)
  {
    drawLine(line, 0); // back at the start: next line after a pause
    _marqueeLast = _marqueeLine;
    _marqueeLine = -1;
    _marqueeStart = now + NP_MARQUEE_PAUSE_MS;
    return;
  }
  if (offset != _marqueeOffset)
  {
    _marqueeOffset = offset;
    drawLine(line, offset);
  }
}

void NowPlayingMode::reportHeap(const char *when)
{
  Serial.printf("Now playing heap %s: free %u, min free %u, largest block %u bytes.\n", when,
                ESP.getFreeHeap(), ESP.getMinFreeHeap(), ESP.getMaxAllocHeap());
}
