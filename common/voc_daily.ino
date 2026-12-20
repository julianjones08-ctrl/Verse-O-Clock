/****************************************************
 * Verse O' Clock - Daily verse mode
 * --------------------------------------------------
 * One verse a day, and the device asleep in between, for running from the
 * panel's battery. Included by voc_shared.ino; not a sketch of its own.
 *
 * A day in this mode
 * - A timer wakes the chip at DAILY_WAKE_HOUR. It draws the date and that
 *   day's verse with one full refresh, puts the panel into deep sleep, and
 *   goes back to deep sleep itself. Wi-Fi stays off: a few seconds awake.
 * - Every "Wi-Fi check-in" days the same wake also joins Wi-Fi, sets the
 *   clock from NTP and picks up a changed verse list.
 * - Pressing Reset (or switching the power on) starts the device normally,
 *   with Wi-Fi and the settings page, for DAILY_AWAKE_MS. Then it sleeps.
 *
 * Which verse: /daily.bin lists the verses in day order from a start date
 * (see helpers/build_curated.py), so a date always shows the same verse.
 *
 * Keeping time asleep: the chip's sleep clock runs off an RC oscillator that
 * can be off by a percent or so. Each check-in measures how far the clock
 * drifted since the last one; the rate is stored and used to correct both the
 * clock and the length of the next sleeps.
 *
 * Preference keys (namespace "voc")
 * - mode     (UChar)   0 = daily verse, 1 = clock.  Default: VOC_DAILY_SUPPORTED ? 0 : 1
 * - syncd    (UChar)   days between Wi-Fi check-ins. Default 7
 * - lastSync (ULong64) epoch of the last NTP sync
 * - lastSeen (ULong64) epoch of the last daily refresh (clock of last resort)
 * - drift    (Int)     sleep-clock error in ppm; positive = runs slow
 *
 * HTTP endpoints added here
 * - GET /daily_status : mode, what is on screen, next wake, clock drift
 * - GET /screen.bmp   : the screen as a 1-bit image (Daily verse mode)
 * - GET /wake_log     : the last few dozen wakes, one line each
 * - GET /sleep_now    : end the awake window now. For testing: secs=N sleeps
 *                       N seconds instead of until morning, net=1 makes the
 *                       next wake do a check-in, awake=1 restarts into the
 *                       awake window after it.
 ****************************************************/

#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_sntp.h>
#include <Fonts/FreeSerif12pt7b.h>
#include <Fonts/FreeSerif18pt7b.h>
#include <Fonts/FreeSerif24pt7b.h>

#define DAILY_WAKE_HOUR      3                       // local hour of the daily refresh
#define DAILY_AWAKE_MS       (5UL * 60UL * 1000UL)   // settings window after Reset / last page use
#define DAILY_AWAKE_MAX_MS   (30UL * 60UL * 1000UL)  // never stay up longer than this
#define DAILY_NO_WIFI_MS     (10UL * 60UL * 1000UL)  // Reset with Wi-Fi unreachable: give up after this
#define DAILY_WIFI_WAIT_MS   12000UL
#define DAILY_NTP_WAIT_MS    8000UL
#define DAILY_HARD_STOP_S    150                     // a quiet wake is cut off after this, whatever it is doing
#define DAILY_MIN_VALID_TIME 1750000000L             // anything earlier means "clock not set"
#define DAILY_DRIFT_MIN_S    (6L * 3600L)            // shortest interval a drift rate is learned from
#define DAILY_TEXT_W         704                     // keep in step with DAILY_TEXT_W in build_curated.py
#define DAILY_LOG_PATH       "/wake.log"

enum { MODE_DAILY = 0, MODE_CLOCK = 1 };

static const bool kDailySupported = (VOC_DAILY_SUPPORTED != 0);

// Kept through deep sleep, cleared by Reset or power-off.
RTC_DATA_ATTR static int64_t  rtcLastSetEpoch = 0;  // clock reading when it was last set or corrected
RTC_DATA_ATTR static int64_t  rtcSyncEpoch    = 0;  // last NTP sync since power-on
RTC_DATA_ATTR static uint8_t  rtcTrusted      = 0;  // the clock has been set from NTP (or by hand)
RTC_DATA_ATTR static uint8_t  rtcNetFails     = 0;  // check-ins failed in a row
RTC_DATA_ATTR static uint8_t  rtcLowBatt      = 0;  // wakes left to show "battery low" and stay off Wi-Fi
RTC_DATA_ATTR static uint32_t rtcTestSecs     = 0;  // /sleep_now?secs=
RTC_DATA_ATTR static uint8_t  rtcTestFlags    = 0;
enum { TEST_FORCE_NET = 1, TEST_AWAKE_AFTER = 2, TEST_SHORT_DRIFT = 4 };

// Kept through a brownout reset too (not initialised at boot).
#define DAILY_BROWN_MAGIC 0xB10C0FFEUL
RTC_NOINIT_ATTR static uint32_t rtcBrownMagic;
RTC_NOINIT_ATTR static uint32_t rtcBrownCount;

// Counts crash resets in a row (also survives them).
#define DAILY_CRASH_MAGIC 0xC8A5A11EUL
RTC_NOINIT_ATTR static uint32_t rtcCrashMagic;
RTC_NOINIT_ATTR static uint32_t rtcCrashCount;

static volatile bool gSntpSynced = false;
static void dailySntpCallback(struct timeval*) { gSntpSynced = true; }

// -----------------------
// Preferences
// -----------------------
static uint8_t getPrefsMode() {
  if (!kDailySupported) return MODE_CLOCK;
  prefs.begin("voc", true);
  uint8_t v = prefs.getUChar("mode", MODE_DAILY);
  prefs.end();
  return v == MODE_CLOCK ? MODE_CLOCK : MODE_DAILY;
}

static uint8_t getPrefsSyncDays() {
  prefs.begin("voc", true);
  uint8_t v = prefs.getUChar("syncd", 7);
  prefs.end();
  if (v < 1) v = 1;
  if (v > 30) v = 30;
  return v;
}

static uint64_t dailyGetU64(const char* key) {
  prefs.begin("voc", true);
  uint64_t v = prefs.getULong64(key, 0);
  prefs.end();
  return v;
}

static void dailyPutU64(const char* key, uint64_t v) {
  prefs.begin("voc", false);
  prefs.putULong64(key, v);
  prefs.end();
}

static int32_t dailyGetDriftPpm() {
  prefs.begin("voc", true);
  int32_t v = prefs.getInt("drift", 0);
  prefs.end();
  return v;
}

static bool dailyModeOn() { return getPrefsMode() == MODE_DAILY; }

// -----------------------
// Time helpers
// -----------------------
static bool dailyTimeValid(time_t t) { return t > (time_t)DAILY_MIN_VALID_TIME; }

static long dailyEpochDay(const tm& t) {
  // Days since 1970-01-01 for a calendar date.
  int y = t.tm_year + 1900;
  int m = t.tm_mon + 1;
  int d = t.tm_mday;
  y -= (m <= 2) ? 1 : 0;
  long era = (y >= 0 ? y : y - 399) / 400;
  long yoe = y - era * 400;
  long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

static String dailyDateString(const tm& t) {
  static const char* DOW[] = {"Sunday","Monday","Tuesday","Wednesday","Thursday","Friday","Saturday"};
  static const char* MON[] = {"January","February","March","April","May","June","July",
                              "August","September","October","November","December"};
  return String(DOW[t.tm_wday]) + ", " + MON[t.tm_mon] + " " + String(t.tm_mday);
}

static String dailyStamp(time_t tt) {
  if (!dailyTimeValid(tt)) return String("(clock not set)");
  tm t;
  localtime_r(&tt, &t);
  char buf[24];
  snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
           t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  return String(buf);
}

static time_t dailyNextWake(time_t now) {
  // The next DAILY_WAKE_HOUR:00 local time. A target less than two hours away
  // is skipped: the screen already shows that day.
  tm t;
  localtime_r(&now, &t);
  t.tm_hour = DAILY_WAKE_HOUR;
  t.tm_min = 0;
  t.tm_sec = 0;
  t.tm_isdst = -1;
  time_t target = mktime(&t);
  if (target - now < 2 * 3600) {
    t.tm_mday += 1;
    t.tm_hour = DAILY_WAKE_HOUR;
    t.tm_min = 0;
    t.tm_sec = 0;
    t.tm_isdst = -1;
    target = mktime(&t);
  }
  return target;
}

static void dailyMarkClockSet(bool fromNtp) {
  // Called when the clock has just been set from a trusted source.
  time_t now = time(nullptr);
  rtcTrusted = 1;
  rtcLastSetEpoch = now;
  if (fromNtp) {
    rtcSyncEpoch = now;
    rtcNetFails = 0;
    dailyPutU64("lastSync", (uint64_t)now);
  }
}

static void dailyApplyDrift() {
  // After a sleep: move the clock by what the sleep oscillator is known to
  // lose or gain, so dates and wake times stay right between check-ins.
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  if (!dailyTimeValid(tv.tv_sec)) return;
  int32_t ppm = dailyGetDriftPpm();
  if (rtcLastSetEpoch > 0 && ppm != 0 && tv.tv_sec > rtcLastSetEpoch) {
    double corr = (double)(tv.tv_sec - rtcLastSetEpoch) * (double)ppm / 1e6;
    double t = (double)tv.tv_sec + (double)tv.tv_usec / 1e6 + corr;
    tv.tv_sec = (time_t)t;
    tv.tv_usec = (suseconds_t)((t - (double)tv.tv_sec) * 1e6);
    settimeofday(&tv, nullptr);
  }
  rtcLastSetEpoch = tv.tv_sec;
}

// -----------------------
// Verse of the day
// -----------------------
#pragma pack(push, 1)
struct DailyHeader {
  char     magic[4];   // "VOCD"
  uint16_t format;     // 1
  uint16_t count;      // verses in the cycle
  uint32_t anchorDay;  // days since 1970-01-01 of the day that shows entry 0
};
#pragma pack(pop)
static_assert(sizeof(DailyHeader) == 12, "DailyHeader size mismatch");

static bool dailyReadText(const VerseEntry& ve, String& out) {
  File ft = LittleFS.open("/texts.bin", "r");
  if (!ft) return false;
  bool ok = false;
  uint8_t* comp = (uint8_t*)malloc(ve.comp_len ? ve.comp_len : 1);
  if (comp && ft.seek(ve.text_offset, SeekSet) && ft.read(comp, ve.comp_len) == ve.comp_len) {
    ok = decodeUnishox(comp, ve.comp_len, ve.orig_len, out);
  }
  if (comp) free(comp);
  ft.close();
  return ok;
}

static bool dailyLoadVerse(long day, String& text, String& ref) {
  if (!haveVerseFiles()) return false;   // no toc.bin = no set, or one mid-update

  File fd = LittleFS.open("/daily.bin", "r");
  if (fd) {
    DailyHeader h;
    VerseEntry ve;
    bool ok = fd.read((uint8_t*)&h, sizeof(h)) == sizeof(h)
              && memcmp(h.magic, "VOCD", 4) == 0 && h.format == 1 && h.count > 0
              && fd.size() >= sizeof(h) + (size_t)h.count * sizeof(VerseEntry);
    if (ok) {
      long n = (day - (long)h.anchorDay) % (long)h.count;
      if (n < 0) n += h.count;
      ok = fd.seek(sizeof(h) + (size_t)n * sizeof(VerseEntry), SeekSet)
           && fd.read((uint8_t*)&ve, sizeof(ve)) == sizeof(ve);
    }
    fd.close();
    if (ok && dailyReadText(ve, text)) {
      ref = bookName(ve.book_id) + " " + String(ve.chapter) + ":" + String(ve.verse);
      return true;
    }
  }

  // A verse set without a daily order: step through the clock's time slots.
  if (!loadToc()) return false;
  long s = (day * 61L) % (long)SLOT_COUNT;   // 61 shares no factor with 23 * 59
  if (s < 0) s += SLOT_COUNT;
  uint16_t b = 0, c = 0, v = 0;
  if (!loadVerse((int)s, text, b, c, v)) return false;
  ref = bookName(b) + " " + String(c) + ":" + String(v);
  return true;
}

// -----------------------
// Drawing
// -----------------------
struct DailyView {
  String date;          // "Sunday, December 20"; empty = leave the date out
  String text, ref;     // the verse; empty text = show the notes instead
  String note1, note2;
  String footL, footR;  // small print at the bottom
};

static DailyView gDaily;        // what is on the panel now
static long gDailyShownDay = -1;

static int dailyTextWidth(const GFXfont* f, const char* s, int len) {
  // Advance width, the same arithmetic as daily_wrap() in build_curated.py.
  int w = 0;
  for (int i = 0; i < len; i++) {
    uint8_t c = (uint8_t)s[i];
    if (c < f->first || c > f->last) continue;
    w += f->glyph[c - f->first].xAdvance;
  }
  return w;
}

static int dailyWrap(const GFXfont* f, const String& s, String out[], int maxLines) {
  // Greedy word wrap to DAILY_TEXT_W. Returns the line count, or maxLines + 1
  // when the text needs more than maxLines.
  const int space = dailyTextWidth(f, " ", 1);
  const int L = (int)s.length();
  int n = 0, i = 0, curW = 0;
  String cur;
  while (i < L) {
    while (i < L && s[i] == ' ') i++;
    int j = i;
    while (j < L && s[j] != ' ') j++;
    if (j == i) break;
    int w = dailyTextWidth(f, s.c_str() + i, j - i);
    if (cur.length() && curW + space + w > DAILY_TEXT_W) {
      if (n >= maxLines) return maxLines + 1;
      out[n++] = cur;
      cur = s.substring(i, j);
      curW = w;
    } else if (cur.length()) {
      cur += ' ';
      cur += s.substring(i, j);
      curW += space + w;
    } else {
      cur = s.substring(i, j);
      curW = w;
    }
    i = j;
  }
  if (cur.length()) {
    if (n >= maxLines) return maxLines + 1;
    out[n++] = cur;
  }
  return n;
}

struct DailyFit {
  const GFXfont* font;     // verse type
  int lineH;               // baseline to baseline
  int maxLines;            // keep in step with DAILY_FITS in build_curated.py
  int ascent;              // height of a capital
  const GFXfont* refFont;
  int refGap;              // last verse baseline to reference baseline
};

static const DailyFit DAILY_FITS[] = {
  { &FreeSerif24pt7b, 54, 5, 32, &FreeSans18pt7b, 62 },
  { &FreeSerif18pt7b, 42, 7, 24, &FreeSans18pt7b, 54 },
  { &FreeSerif12pt7b, 30, 9, 16, &FreeSans12pt7b, 40 },
};
static const int DAILY_FIT_COUNT = sizeof(DAILY_FITS) / sizeof(DAILY_FITS[0]);
static const int DAILY_MAX_LINES = 9;

static void drawDaily(Adafruit_GFX& g, const DailyView& v) {
  // Draws the whole screen onto any GFX surface: the panel, or the canvas
  // behind /screen.bmp.
  const int W = g.width();
  const int H = g.height();
  const int M = 40;

  g.fillScreen(GxEPD_WHITE);
  g.setTextColor(GxEPD_BLACK);
  g.setTextWrap(false);

  auto centered = [&](const GFXfont* f, const String& s, int y) {
    g.setFont(f);
    g.setCursor((W - dailyTextWidth(f, s.c_str(), s.length())) / 2, y);
    g.print(s);
  };

  int top = 24;
  if (v.date.length()) {
    centered(&FreeSans18pt7b, v.date, 58);
    g.drawFastHLine(W / 2 - 90, 80, 180, GxEPD_BLACK);
    top = 84;
  }
  const int bottom = H - 40;

  if (v.text.length()) {
    String lines[DAILY_MAX_LINES];
    int n = 0;
    int pick = DAILY_FIT_COUNT - 1;
    for (int k = 0; k < DAILY_FIT_COUNT; k++) {
      n = dailyWrap(DAILY_FITS[k].font, v.text, lines, DAILY_FITS[k].maxLines);
      if (n <= DAILY_FITS[k].maxLines) { pick = k; break; }
    }
    const DailyFit& fit = DAILY_FITS[pick];
    if (n > fit.maxLines) n = fit.maxLines;   // longer than anything in the collection: show what fits

    int blockH = fit.ascent + (n - 1) * fit.lineH + (v.ref.length() ? fit.refGap : 0);
    int y = top + (bottom - top - blockH) / 2 + fit.ascent;
    if (y < top + fit.ascent) y = top + fit.ascent;
    for (int i = 0; i < n; i++) centered(fit.font, lines[i], y + i * fit.lineH);
    if (v.ref.length()) centered(fit.refFont, v.ref, y + (n - 1) * fit.lineH + fit.refGap);
  } else {
    int y = top + (bottom - top) / 2 - 10;
    if (v.note1.length()) centered(&FreeSans18pt7b, v.note1, y);
    if (v.note2.length()) centered(&FreeSans12pt7b, v.note2, y + 44);
  }

  g.setFont(&FreeSans9pt7b);
  if (v.footL.length()) {
    g.setCursor(M, H - 14);
    g.print(v.footL);
  }
  if (v.footR.length()) {
    g.setCursor(W - M - dailyTextWidth(&FreeSans9pt7b, v.footR.c_str(), v.footR.length()), H - 14);
    g.print(v.footR);
  }
}

static void dailyBuildView(DailyView& v, bool awake) {
  v = DailyView();

  time_t now = time(nullptr);
  if (!dailyTimeValid(now)) {
    // No clock at all (power was off and Wi-Fi is unreachable): carry on from
    // the last refresh, so the verses keep moving. The date is left off the
    // screen until the clock has been set properly.
    time_t seen = (time_t)dailyGetU64("lastSeen");
    if (dailyTimeValid(seen)) {
      setSystemTimeEpoch((uint64_t)seen);
      now = seen;
    }
  }
  tm t{};
  localtime_r(&now, &t);
  long day = dailyEpochDay(t);
  if (dailyTimeValid(now) && rtcTrusted) v.date = dailyDateString(t);
  gDailyShownDay = day;

  if (!fsMounted) {
    v.note1 = "Storage problem";
    v.note2 = "The verse files could not be read. Press Reset on the back to try again.";
  } else if (!dailyLoadVerse(day, v.text, v.ref)) {
    v.text = "";
    v.ref = "";
    v.note1 = "Getting verses...";
    v.note2 = "They download over Wi-Fi. Press Reset on the back if this stays here.";
  }

  if (rtcLowBatt) {
    v.footL = "Battery low - please plug in the USB-C charger.";
  } else if (awake && WiFi.status() == WL_CONNECTED) {
    v.footL = "Settings: http://" + WiFi.localIP().toString() + "/";
    v.footR = "Awake for a few minutes";
  }
}

static uint32_t dailyShow() {
  // One full refresh of gDaily. Returns how long the panel took, which is
  // also the check that it answered: a healthy refresh is one to five seconds.
  uint32_t t0 = millis();
  display.setFullWindow();
  display.firstPage();
  do {
    drawDaily(display, gDaily);
  } while (display.nextPage());
  gLastDrawMs = millis() - t0;
  return gLastDrawMs;
}

// -----------------------
// Wake log
// -----------------------
static void dailyLog(const String& line) {
  if (!fsMounted) return;
  size_t size = 0;
  File f = LittleFS.open(DAILY_LOG_PATH, "r");
  if (f) {
    size = f.size();
    if (size > 6000) {
      // Keep the newest lines.
      f.seek(size - 3500, SeekSet);
      f.readStringUntil('\n');
      String keep = f.readString();
      f.close();
      File w = LittleFS.open(DAILY_LOG_PATH, "w");
      if (w) { w.print(keep); w.close(); }
    } else {
      f.close();
    }
  }
  File a = LittleFS.open(DAILY_LOG_PATH, "a");
  if (a) {
    a.println(line);
    a.close();
  }
  Serial.println(String("[daily] ") + line);
}

// -----------------------
// Going to sleep
// -----------------------
static void dailyHardStop(void*) {
  // Something hung with the radio or the panel busy. Sleep anyway.
  esp_sleep_enable_timer_wakeup(6ULL * 3600ULL * 1000000ULL);
  esp_deep_sleep_start();
}

static void dailyArmHardStop() {
  esp_timer_create_args_t args = {};
  args.callback = &dailyHardStop;
  args.name = "dailystop";
  esp_timer_handle_t h = nullptr;
  if (esp_timer_create(&args, &h) == ESP_OK) {
    esp_timer_start_once(h, (uint64_t)DAILY_HARD_STOP_S * 1000000ULL);
  }
}

static void dailyDeepSleep(uint64_t seconds) {
  // The panel must already be hibernating. Parks the display pins, makes sure
  // the radio is off, and sleeps. Does not return.
  if (seconds < 20) seconds = 20;
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  closeVerseFiles();
  LittleFS.end();
  SPI.end();
  vocDevicePreSleep();
  Serial.flush();
  esp_sleep_enable_timer_wakeup(seconds * 1000000ULL);
  esp_deep_sleep_start();
  for (;;) {}
}

static void dailyFinish(const String& kind, const String& detail) {
  // Draw the day's verse without the settings line, power the panel down,
  // write the log line, and sleep until the next refresh. Does not return.
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);

  dailyBuildView(gDaily, false);
  uint32_t epdMs = dailyShow();
  display.hibernate();

  time_t now = time(nullptr);
  bool valid = dailyTimeValid(now);
  if (valid) dailyPutU64("lastSeen", (uint64_t)now);

  uint64_t secs;
  String next;
  if (rtcTestSecs) {
    secs = rtcTestSecs;
    next = "test sleep";
  } else if (valid && rtcTrusted) {
    time_t target = dailyNextWake(now);
    double d = (double)(target - now) / (1.0 + (double)dailyGetDriftPpm() / 1e6);
    secs = (uint64_t)(d > 60 ? d : 60);
    next = dailyStamp(target);
  } else {
    // No trustworthy clock: look for Wi-Fi again soon, then once a day.
    secs = (rtcNetFails <= 3 && !rtcLowBatt) ? 3600ULL : 24ULL * 3600ULL;
    next = "retry";
  }
  rtcTestSecs = 0;
  rtcCrashMagic = 0;   // this wake reached the end

  String line = dailyStamp(now) + " | " + kind;
  line += " | awake " + String(millis() / 1000.0f, 1) + " s";
  line += " | screen " + String(epdMs / 1000.0f, 2) + " s" + ((epdMs < 500 || epdMs > 9000) ? " (PANEL DID NOT ANSWER)" : "");
  if (detail.length()) line += " | " + detail;
  line += " | " + (gDaily.ref.length() ? gDaily.ref : String("no verse"));
  line += " | next " + next + " (" + String((unsigned long)secs) + " s)";
  dailyLog(line);

  dailyDeepSleep(secs);
}

// -----------------------
// Wi-Fi check-in (quiet wakes)
// -----------------------
static bool dailyNetDue() {
  if (getPrefsOffline()) return false;
  if (rtcTestFlags & TEST_FORCE_NET) return true;
  time_t now = time(nullptr);
  if (!dailyTimeValid(now) || !rtcTrusted) return true;
  if (!haveVerseFiles()) return true;
  time_t last = (time_t)dailyGetU64("lastSync");
  if (last == 0 || last > now) return true;
  // Six hours of slack, so a check-in lands on the Nth morning rather than the N+1th.
  return (now - last) >= (time_t)getPrefsSyncDays() * 86400 - 6 * 3600;
}

static String dailyNetSync() {
  // Joins Wi-Fi with the saved network, sets the clock, checks the verse
  // list. Returns a note for the wake log.
  uint32_t t0 = millis();
  WiFi.mode(WIFI_STA);
  WiFi.begin();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < DAILY_WIFI_WAIT_MS) delay(25);
  if (WiFi.status() != WL_CONNECTED) {
    if (rtcNetFails < 250) rtcNetFails++;
    return "wifi not found";
  }
  String note = "wifi " + String((millis() - t0) / 1000.0f, 1) + " s";

  // Verse list first, while SNTP is not running: this is also the first DNS
  // lookup of the session (see dnsPrime() in voc_shared.ino).
  bool touched = false;
  bool have = syncVerseContent(touched);
  note += String(", verses: ") + (have ? gContentMsg : String("none"));
  gDnsPrimed = true;

  // Clock. Note what the sleep clock said, to measure its drift.
  struct timeval before;
  gettimeofday(&before, nullptr);
  uint32_t m0 = millis();
  bool hadTime = dailyTimeValid(before.tv_sec) && rtcTrusted && rtcSyncEpoch > 0;
  int64_t prevSync = rtcSyncEpoch;

  gSntpSynced = false;
  applyTimezone(getPrefsTz(), true);
  while (!gSntpSynced && millis() - m0 < DAILY_NTP_WAIT_MS) delay(20);

  if (gSntpSynced) {
    struct timeval after;
    gettimeofday(&after, nullptr);
    double waited = (millis() - m0) / 1000.0;
    double expected = (double)before.tv_sec + before.tv_usec / 1e6 + waited;
    double err = ((double)after.tv_sec + after.tv_usec / 1e6) - expected;   // > 0: sleep clock ran slow
    note += ", ntp " + String((float)waited, 1) + " s";

    if (hadTime) {
      double elapsed = (double)after.tv_sec - (double)prevSync;
      long minElapsed = (rtcTestFlags & TEST_SHORT_DRIFT) ? 60 : DAILY_DRIFT_MIN_S;
      if (elapsed >= 60) {
        double residual = err / elapsed * 1e6;
        int32_t oldPpm = dailyGetDriftPpm();
        note += ", clock off " + String((float)err, 2) + " s over " + String((float)(elapsed / 3600.0), 2) + " h";
        if (elapsed >= minElapsed && fabs(residual) < 100000.0) {
          double np = (double)oldPpm + residual;
          if (np > 100000.0) np = 100000.0;
          if (np < -100000.0) np = -100000.0;
          int32_t newPpm = (int32_t)lround(np);
          note += " (rate " + String(oldPpm) + " -> " + String(newPpm) + " ppm)";
          if (abs(newPpm - oldPpm) >= 20) {
            prefs.begin("voc", false);
            prefs.putInt("drift", newPpm);
            prefs.end();
          }
        }
      }
    }
    dailyMarkClockSet(true);
  } else {
    if (rtcNetFails < 250) rtcNetFails++;
    note += ", no time server";
  }
  esp_sntp_stop();
  return note;
}

// -----------------------
// Quiet wake: timer (or brownout) start in Daily verse mode
// -----------------------
static void dailyCrashGuard() {
  // Three crash or watchdog resets in a row: stop trying for six hours rather
  // than restart over and over on battery. Reset or power-off clears the count,
  // and so does any wake that reaches the end.
  esp_reset_reason_t r = esp_reset_reason();
  bool crash = (r == ESP_RST_PANIC || r == ESP_RST_INT_WDT || r == ESP_RST_TASK_WDT || r == ESP_RST_WDT);
  if (!crash) {
    if (r != ESP_RST_DEEPSLEEP) rtcCrashMagic = 0;
    return;
  }
  rtcCrashCount = (rtcCrashMagic == DAILY_CRASH_MAGIC) ? rtcCrashCount + 1 : 1;
  rtcCrashMagic = DAILY_CRASH_MAGIC;
  if (rtcCrashCount >= 3) {
    rtcCrashCount = 0;
    esp_sleep_enable_timer_wakeup(6ULL * 3600ULL * 1000000ULL);
    esp_deep_sleep_start();
  }
}

static bool dailyBootIsBrownout() {
  if (esp_reset_reason() != ESP_RST_BROWNOUT) {
    rtcBrownMagic = 0;
    return false;
  }
  rtcBrownCount = (rtcBrownMagic == DAILY_BROWN_MAGIC) ? rtcBrownCount + 1 : 1;
  rtcBrownMagic = DAILY_BROWN_MAGIC;
  return true;
}

static void dailyQuietWake(int panelSlept, bool brown) {
  dailyArmHardStop();

  if (brown && rtcBrownCount >= 2) {
    // Even drawing the screen browned out. Leave the battery alone.
    esp_sleep_enable_timer_wakeup(12ULL * 3600ULL * 1000000ULL);
    esp_deep_sleep_start();
  }

  setCpuFrequencyMhz(80);
  bool low = brown || rtcLowBatt > 0;
  if (brown) rtcLowBatt = 3;                 // stay off Wi-Fi for three days
  else if (rtcLowBatt > 0) rtcLowBatt--;

  vocDeviceBegin();
  fsMounted = LittleFS.begin(false, "/littlefs", 10, "littlefs");
  applyTimezone(getPrefsTz(), false);
  dailyApplyDrift();

  String detail;
  if (panelSlept == 0) detail = "PANEL WAS NOT ASLEEP";
  else if (panelSlept == 1) detail = "panel slept";
  if (low) detail += String(detail.length() ? ", " : "") + "battery low";

  if (!low && dailyNetDue()) {
    setCpuFrequencyMhz(160);
    String note = dailyNetSync();
    detail += String(detail.length() ? ", " : "") + note;
  }

  if (rtcTestFlags & TEST_AWAKE_AFTER) {
    // Test hook: log this wake, then start again with the settings page up.
    dailyBuildView(gDaily, false);
    uint32_t epdMs = dailyShow();
    display.hibernate();
    dailyLog(dailyStamp(time(nullptr)) + " | timer (test) | awake " + String(millis() / 1000.0f, 1) + " s | screen "
             + String(epdMs / 1000.0f, 2) + " s | " + detail + " | " + gDaily.ref + " | next: restart");
    Serial.flush();
    ESP.restart();
  }
  rtcTestFlags = 0;

  dailyFinish(brown ? "brownout" : "timer", detail);
}

// -----------------------
// Awake window: normal start in Daily verse mode (Reset, power-on, after OTA)
// -----------------------
static uint32_t gDailyAwakeBase = 0;       // millis() when this awake window began
static uint32_t gDailyAwakeTouch = 0;      // millis() of the last settings-page use
static bool gDailyDirty = true;
static bool gDailyShown = false;
static bool gDailySleepRequested = false;
static bool gDailySyncNoted = false;

static void dailyTouch() { gDailyAwakeTouch = millis(); }

static void dailyAwakeBegin() {
  gDailyAwakeBase = millis();
  gDailyAwakeTouch = gDailyAwakeBase;
  gDailyDirty = true;
  gDailyShown = false;
  gDailySleepRequested = false;
}

static long dailyAwakeLeftMs() {
  uint32_t ms = millis();
  long a = (long)DAILY_AWAKE_MS - (long)(ms - gDailyAwakeTouch);
  long b = (long)DAILY_AWAKE_MAX_MS - (long)(ms - gDailyAwakeBase);
  long left = a < b ? a : b;
  return left > 0 ? left : 0;
}

static void dailyNoWifiTick() {
  // loop() calls this while Wi-Fi is down. A device that knows a network but
  // cannot reach it must not sit in the setup portal until the battery is flat.
  if (!kDailySupported || !dailyModeOn() || !wm.getWiFiIsSaved()) return;
  if (millis() - gDailyAwakeBase < DAILY_NO_WIFI_MS) return;
  if (rtcNetFails < 250) rtcNetFails++;
  if (!fsMounted) fsMounted = mountFS();
  dailyFinish("start", "wifi not found");
}

static bool dailyLoopTick() {
  // Called from loop() once Wi-Fi is up. Returns true when Daily verse mode
  // owns the screen (the clock face is not drawn).
  if (!kDailySupported || !dailyModeOn()) return false;

  uint32_t ms = millis();
  if (gSntpSynced && !gDailySyncNoted) {
    gDailySyncNoted = true;
    dailyMarkClockSet(true);
    gDailyDirty = true;
  }

  bool offline = getPrefsOffline();
  bool timeReady = gDailySyncNoted || offline || (ms - gDailyAwakeBase) > 20000UL;
  bool contentReady = offline || lastContentAttemptMs != 0;

  if (timeReady && contentReady) {
    time_t now = time(nullptr);
    if (gDailyShown && dailyTimeValid(now)) {
      tm t;
      localtime_r(&now, &t);
      if (dailyEpochDay(t) != gDailyShownDay) gDailyDirty = true;   // midnight passed while awake
    }
    if (gDailyDirty) {
      gDailyDirty = false;
      dailyBuildView(gDaily, true);
      dailyShow();
      gDailyShown = true;
    }
  }

  bool busy = (gOtaState == OTA_RUNNING) || gContentCheckRequested;
  bool expired = dailyAwakeLeftMs() == 0;
  if (!busy && (gDailySleepRequested || expired) && (gDailyShown || (ms - gDailyAwakeBase) > 60000UL)) {
    const char* why = "start";
    if (esp_reset_reason() == ESP_RST_SW) why = "restart";
    dailyFinish(why, gDailySyncNoted ? "clock set" : "clock not set");
  }
  return true;
}

// -----------------------
// HTTP
// -----------------------
static void handleDailyStatus() {
  time_t now = time(nullptr);
  String json = "{";
  json += String("\"supported\":") + (kDailySupported ? "true" : "false");
  json += String(",\"mode\":\"") + (dailyModeOn() ? "daily" : "clock") + "\"";
  json += ",\"now\":\"" + dailyStamp(now) + "\"";
  json += String(",\"clock_set\":") + (rtcTrusted ? "true" : "false");
  json += ",\"date\":\"" + jsonEscape(gDaily.date) + "\"";
  json += ",\"ref\":\"" + jsonEscape(gDaily.ref) + "\"";
  json += ",\"text\":\"" + jsonEscape(gDaily.text) + "\"";
  json += ",\"note\":\"" + jsonEscape(gDaily.note1) + "\"";
  json += ",\"awake_left_s\":" + String(dailyModeOn() ? dailyAwakeLeftMs() / 1000 : 0);
  json += ",\"next_wake\":\"" + (dailyTimeValid(now) ? dailyStamp(dailyNextWake(now)) : String("")) + "\"";
  json += ",\"sync_days\":" + String(getPrefsSyncDays());
  json += ",\"last_sync\":\"" + dailyStamp((time_t)dailyGetU64("lastSync")) + "\"";
  json += ",\"drift_ppm\":" + String(dailyGetDriftPpm());
  json += ",\"last_draw_ms\":" + String(gLastDrawMs);
  json += ",\"heap\":" + String(ESP.getFreeHeap());
  json += "}";
  server.send(200, "application/json", json);
}

static void handleScreenBmp() {
  // The screen as a 1-bit BMP, drawn by the same code that draws the panel.
  if (!dailyModeOn() || !gDailyShown) {
    server.send(404, "text/plain", "The preview is available in Daily verse mode, once the screen has been drawn.");
    return;
  }
  const int W = display.width();
  const int H = display.height();
  GFXcanvas1 canvas(W, H);
  if (!canvas.getBuffer()) {
    server.send(503, "text/plain", "Not enough memory for the preview right now.");
    return;
  }
  drawDaily(canvas, gDaily);

  const uint32_t rowBytes = ((W + 31) / 32) * 4;
  const uint32_t canvasRow = (W + 7) / 8;
  const uint32_t dataSize = rowBytes * H;
  uint8_t hdr[62];
  memset(hdr, 0, sizeof(hdr));
  auto put32 = [&](int at, uint32_t v) { hdr[at] = v; hdr[at + 1] = v >> 8; hdr[at + 2] = v >> 16; hdr[at + 3] = v >> 24; };
  hdr[0] = 'B'; hdr[1] = 'M';
  put32(2, sizeof(hdr) + dataSize);
  put32(10, sizeof(hdr));
  put32(14, 40);
  put32(18, (uint32_t)W);
  put32(22, (uint32_t)(-H));        // negative height: rows run top to bottom
  hdr[26] = 1;                      // planes
  hdr[28] = 1;                      // bits per pixel
  put32(34, dataSize);
  put32(38, 4724); put32(42, 4724); // ~120 dpi
  put32(46, 2); put32(50, 2);
  hdr[58] = hdr[59] = hdr[60] = 0xFF;   // palette: 0 = black, 1 = white

  server.setContentLength(sizeof(hdr) + dataSize);
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "image/bmp", "");
  server.sendContent((const char*)hdr, sizeof(hdr));
  const uint8_t* buf = canvas.getBuffer();
  if (rowBytes == canvasRow) {
    for (uint32_t off = 0; off < dataSize; off += 2000) {
      uint32_t n = dataSize - off < 2000 ? dataSize - off : 2000;
      server.sendContent((const char*)(buf + off), n);
    }
  } else {
    uint8_t row[rowBytes];
    for (int y = 0; y < H; y++) {
      memset(row, 0, rowBytes);
      memcpy(row, buf + (size_t)y * canvasRow, canvasRow);
      server.sendContent((const char*)row, rowBytes);
    }
  }
}

static void handleWakeLog() {
  dailyTouch();
  File f = fsMounted ? LittleFS.open(DAILY_LOG_PATH, "r") : File();
  if (!f) {
    server.send(200, "text/plain", "No wakes recorded yet.\n");
    return;
  }
  String s = f.readString();
  f.close();
  server.send(200, "text/plain", s);
}

static void handleSleepNow() {
  if (!dailyModeOn()) {
    server.send(200, "application/json", "{\"ok\":false,\"err\":\"Not in Daily verse mode\"}");
    return;
  }
  if (server.hasArg("secs")) {
    long s = server.arg("secs").toInt();
    if (s >= 20 && s <= 7L * 86400L) {
      rtcTestSecs = (uint32_t)s;
      rtcTestFlags |= TEST_SHORT_DRIFT;
    }
  }
  if (server.hasArg("net")) rtcTestFlags |= TEST_FORCE_NET;
  if (server.hasArg("awake")) rtcTestFlags |= TEST_AWAKE_AFTER;
  gDailySleepRequested = true;
  server.send(200, "application/json", "{\"ok\":true}");
}

static void dailySendSettings() {
  // The "How it runs" card on the settings page.
  if (!kDailySupported) return;
  bool daily = dailyModeOn();
  uint8_t sd = getPrefsSyncDays();

  sendChunk(F("<h2>How it runs</h2><div class='card'>"));
  sendChunk(F("<label style='margin-top:0'>Mode:</label><select name='mode'>"));
  sendChunk(String("<option value='daily'") + (daily ? " selected" : "") + ">Daily verse - one verse a day, asleep in between (battery)</option>");
  sendChunk(String("<option value='clock'") + (daily ? "" : " selected") + ">Clock - the time and a verse every minute (keep it plugged in)</option>");
  sendChunk(F("</select>"));
  sendChunk(F("<label>Wi-Fi check-in (Daily verse mode):</label><select name='syncd'>"));
  static const uint8_t OPTS[] = {1, 3, 7, 14, 30};
  static const char* const NAMES[] = {"Every day", "Every 3 days", "Once a week", "Every 2 weeks", "Once a month"};
  for (int i = 0; i < 5; i++) {
    sendChunk(String("<option value='") + String(OPTS[i]) + "'" + (sd == OPTS[i] ? " selected" : "") + ">" + NAMES[i] + "</option>");
  }
  sendChunk(F("</select>"));
  sendChunk(F("<div class='hint'>In Daily verse mode the screen changes at 3:00 AM and the clock is asleep the rest of the day, "
              "so this page only opens for a few minutes after you press <b>Reset</b> on the back. At a check-in it also joins "
              "Wi-Fi to set its clock and pick up changes to the verse list.</div>"));
  if (daily) {
    sendChunk(F("<div class='btnrow'><span id='dAwake' class='pill'>Awake</span>"
                "<button type='button' class='smallbtn' onclick='dailySleep()'>Sleep now</button>"
                "<a class='smallbtn' style='text-decoration:none' href='/wake_log' target='_blank'>Wake history</a></div>"
                "<div class='hint' id='dInfo'></div>"
                "<img id='dShot' alt='What the screen shows' style='display:none;width:100%;margin-top:10px;border:1px solid var(--border);border-radius:8px;background:#fff'/>"));
    sendChunk(F("<script>"
                "function dailyPoll(){fetch('/daily_status',{cache:'no-store'}).then(function(r){return r.json();}).then(function(j){"
                "var a=document.getElementById('dAwake'),i=document.getElementById('dInfo'),s=document.getElementById('dShot');"
                "if(a){var m=Math.floor(j.awake_left_s/60),x=j.awake_left_s%60;a.textContent='Asleep again in '+m+':'+(x<10?'0':'')+x;}"
                "if(i)i.textContent='On screen: '+(j.ref||j.note||'...')+'. Next change: '+(j.next_wake||'when the clock is set')+'. Last check-in: '+j.last_sync+'.';"
                "if(s&&s.dataset.ref!==j.ref+j.date&&(j.ref||j.note)){s.dataset.ref=j.ref+j.date;s.src='/screen.bmp?'+Date.now();s.style.display='block';}"
                "}).catch(function(){var a=document.getElementById('dAwake');if(a)a.textContent='Asleep (press Reset on the back to wake)';});}"
                "function dailySleep(){fetch('/sleep_now',{cache:'no-store'}).then(function(){var a=document.getElementById('dAwake');if(a)a.textContent='Going to sleep...';});}"
                "document.addEventListener('DOMContentLoaded',function(){dailyPoll();setInterval(dailyPoll,5000);});"
                "</script>"));
  }
  sendChunk(F("</div>"));
}

static void dailySaveSettings() {
  // Called from handleSave() with the "voc" preferences already written.
  if (!kDailySupported) return;
  bool was = dailyModeOn();
  prefs.begin("voc", false);
  if (server.hasArg("mode")) prefs.putUChar("mode", server.arg("mode") == "clock" ? MODE_CLOCK : MODE_DAILY);
  if (server.hasArg("syncd")) {
    int d = server.arg("syncd").toInt();
    if (d >= 1 && d <= 30) prefs.putUChar("syncd", (uint8_t)d);
  }
  prefs.end();

  bool now = dailyModeOn();
  if (now && !was) dailyAwakeBegin();
  if (!now && was) {
    // Back to the clock face: start it with a full refresh.
    didFirstFullRefresh = false;
    lastRenderedMinute = -1;
  }
  gDailyDirty = true;
  dailyTouch();
}

static void dailyRegisterHandlers() {
  server.on("/daily_status", HTTP_GET, handleDailyStatus);
  server.on("/screen.bmp", HTTP_GET, handleScreenBmp);
  server.on("/wake_log", HTTP_GET, handleWakeLog);
  server.on("/sleep_now", HTTP_GET, handleSleepNow);
}
