// MCBot for M5Stack Cardputer / Cardputer ADV
// Joins a Minecraft Java 26.1.x server with a premium account, opens the server selector,
// runs a command, shows the GUI on screen so you can pick a slot, and confirms.
#include <M5Cardputer.h>
#include <SD.h>
#include <SPI.h>
#include <WiFi.h>
#include <esp_system.h>
#if __has_include(<esp_core_dump.h>)
#include <esp_core_dump.h>
#define HAVE_COREDUMP 1
#endif
#include <new>
#include <time.h>

#include <algorithm>
#include <map>
#include <vector>

#include "auth.h"
#include "mc/bot.h"

// bigger stack for the loop task (TLS + inflate tables)
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

// ------------------------------------------------------------------ config
static const char* CFG_PATH = "/mcbot/config.txt";
static const char* CFG_TEMPLATE =
    "# MCBot - ustawienia. Linie z # to komentarze.\n"
    "wifi_ssid=\n"
    "wifi_pass=\n"
    "server=rgmc.pl\n"
    "# port=0 -> automatycznie (rekord SRV), tak jak robi gra\n"
    "port=0\n"
    "# 1 = po wejsciu wpisz /login <haslo> (np. AuthMe), 0 = nie\n"
    "login=0\n"
    "# haslo do /login - jesli puste, Cardputer zapyta o nie przy starcie\n"
    "login_password=\n"
    "# 1 = po wejsciu wykonaj scenariusz ponizej, 0 = tylko wejdz\n"
    "script=1\n"
    "# sloty liczone od 1, tak jak w grze (lewy gorny = 1)\n"
    "hotbar_slot=5\n"
    "selector_slot=11\n"
    "command=dzialka praca\n"
    "confirm_text=Podejmij\n"
    "confirm_slot=12\n"
    "# 1 = bot sam bierze pierwsza wolna (zielona) prace, 0 = Ty wybierasz na ekranie\n"
    "auto_job=1\n"
    "# ulubiona praca (slot), brana jesli wolna; 0 = obojetnie\n"
    "job_slot=0\n"
    "# przedmiot oznaczajacy wolna prace\n"
    "free_item=lime_wool,green_wool\n"
    "# opoznienia w sekundach\n"
    "join_delay=4\n"
    "switch_delay=6\n"
    "# 1 = po rozlaczeniu sam wchodzi ponownie (po reconnect_delay sekundach)\n"
    "auto_reconnect=1\n"
    "reconnect_delay=15\n"
    "# 1 = nie sprawdzaj certyfikatow HTTPS (tylko gdy logowanie nie dziala)\n"
    "tls_insecure=0\n";

static std::map<String, String> cfg;

static String cfgGet(const char* k, const char* def = "") {
  auto it = cfg.find(k);
  return it == cfg.end() ? String(def) : it->second;
}

static bool loadConfig() {
  File f = SD.open(CFG_PATH, FILE_READ);
  if (!f) return false;
  while (f.available()) {
    String line = f.readStringUntil('\n');
    line.trim();
    if (!line.length() || line[0] == '#') continue;
    int eq = line.indexOf('=');
    if (eq < 0) continue;
    String k = line.substring(0, eq), v = line.substring(eq + 1);
    k.trim();
    v.trim();
    cfg[k] = v;
  }
  f.close();
  return true;
}

// Config from an older version: append settings it doesn't have yet (with their comments),
// existing lines stay exactly as they are.
static void addMissingConfigKeys() {
  String add, comments;
  const char* p = CFG_TEMPLATE;
  while (*p) {
    const char* e = strchr(p, '\n');
    if (!e) e = p + strlen(p);
    String line = String(p).substring(0, e - p);
    p = *e ? e + 1 : e;
    if (line.startsWith("#")) {
      comments += line + "\n";
      continue;
    }
    int eq = line.indexOf('=');
    if (eq > 0 && cfg.find(line.substring(0, eq)) == cfg.end()) {
      add += comments + line + "\n";
      cfg[line.substring(0, eq)] = line.substring(eq + 1);
    }
    comments = "";
  }
  if (!add.length()) return;
  File f = SD.open(CFG_PATH, FILE_APPEND);
  if (f) {
    f.print("\n# --- nowe ustawienia (dopisane automatycznie) ---\n");
    f.print(add);
    f.close();
  }
}

static void saveConfigValue(const String& key, const String& value) {
  // rewrite the file, replacing (or appending) one key - other lines stay as they are
  String out;
  bool done = false;
  File f = SD.open(CFG_PATH, FILE_READ);
  if (f) {
    while (f.available()) {
      String line = f.readStringUntil('\n');
      String t = line;
      t.trim();
      if (!done && t.startsWith(key + "=")) {
        out += key + "=" + value + "\n";
        done = true;
      } else {
        out += line + "\n";
      }
    }
    f.close();
  }
  if (!done) out += key + "=" + value + "\n";
  f = SD.open(CFG_PATH, FILE_WRITE);
  if (f) {
    f.print(out);
    f.close();
  }
  cfg[key] = value;
}

// ------------------------------------------------------------------ crash diagnostics
// Survives a reset (not power-off): tells us at which step the previous run crashed.
RTC_NOINIT_ATTR static uint32_t g_stageMagic;
RTC_NOINIT_ATTR static uint32_t g_stage;
RTC_NOINIT_ATTR static uint32_t g_lastPkt;   // phase<<24 | packet id<<16 ... last handled packet
RTC_NOINIT_ATTR static uint32_t g_lastLen;
RTC_NOINIT_ATTR static uint32_t g_minHeap;
static void stage(uint32_t n) {
  g_stageMagic = 0xC0FFEE42;
  g_stage = n;
}
static const char* stageName(uint32_t n) {
  switch (n) {
    case 1: return "ekran";
    case 2: return "karta SD";
    case 3: return "config";
    case 4: return "WiFi";
    case 5: return "zegar (NTP)";
    case 6: return "logowanie Microsoft";
    case 7: return "laczenie z serwerem";
    case 8: return "dzialanie bota";
    default: return "?";
  }
}

// SD card has its own SPI bus (SPI3/HSPI). The display uses SPI2 (= default "SPI" on ESP32-S3),
// so the SD card must NOT use the global SPI object.
static SPIClass sdSpi(HSPI);

// ------------------------------------------------------------------ display helpers
// NOTE: must point at M5.Display, not M5Cardputer.Display - the latter is a reference member that is not
// initialised yet when this global is constructed (static init order), which crashed on the first draw.
static M5Canvas canvas(&M5.Display);
static const int W = 240, H = 135;

// UTF-8 -> ASCII for the built-in font (Polish letters lose their tails, symbols are dropped).
static String disp(const std::string& s) {
  String o;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) {
      if (c >= 0x20) o += (char)c;
      continue;
    }
    unsigned cp = 0;
    int extra = 0;
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    for (int k = 0; k < extra && i + 1 < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[++i] & 0x3F);
    switch (cp) {
      case 0x105: o += 'a'; break; case 0x104: o += 'A'; break;
      case 0x107: o += 'c'; break; case 0x106: o += 'C'; break;
      case 0x119: o += 'e'; break; case 0x118: o += 'E'; break;
      case 0x142: o += 'l'; break; case 0x141: o += 'L'; break;
      case 0x144: o += 'n'; break; case 0x143: o += 'N'; break;
      case 0xF3: o += 'o'; break; case 0xD3: o += 'O'; break;
      case 0x15B: o += 's'; break; case 0x15A: o += 'S'; break;
      case 0x17A: case 0x17C: o += 'z'; break; case 0x179: case 0x17B: o += 'Z'; break;
      case 0x2714: case 0x2713: o += 'v'; break;        // check marks
      case 0x2B50: case 0x2605: o += '*'; break;        // stars
      case 0xBB: o += ">>"; break; case 0xAB: o += "<<"; break;
      case 0x2022: case 0xB7: o += '-'; break;
      default: break;
    }
  }
  o.trim();
  return o;
}

static String clip(const String& s, int maxChars) {
  if ((int)s.length() <= maxChars) return s;
  return s.substring(0, maxChars - 1) + "~";
}

static uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) { return M5Cardputer.Display.color565(r, g, b); }

static uint16_t itemColor(const Item& it) {
  if (it.id == -1) return rgb(40, 40, 48);
  if (it.id == -2) return rgb(90, 90, 90);
  String n = itemRegistryName(it.id);
  struct C { const char* p; uint8_t r, g, b; };
  static const C colors[] = {
      {"light_blue", 90, 170, 230}, {"light_gray", 160, 160, 160}, {"white", 235, 235, 235},
      {"orange", 240, 130, 30},     {"magenta", 200, 70, 190},     {"yellow", 245, 215, 40},
      {"lime", 110, 210, 40},       {"pink", 240, 140, 170},       {"gray", 85, 85, 90},
      {"cyan", 30, 150, 160},       {"purple", 130, 50, 180},      {"blue", 50, 60, 170},
      {"brown", 120, 80, 45},       {"green", 70, 110, 30},        {"red", 190, 40, 40},
      {"black", 25, 25, 30},
  };
  for (auto& c : colors)
    if (n.startsWith(c.p)) return rgb(c.r, c.g, c.b);
  if (n.indexOf("diamond") >= 0) return rgb(80, 220, 210);
  if (n.indexOf("gold") >= 0) return rgb(235, 190, 40);
  if (n.indexOf("iron") >= 0 || n.indexOf("stone") >= 0) return rgb(140, 140, 140);
  if (n.indexOf("grass") >= 0) return rgb(80, 150, 60);
  if (n == "barrier") return rgb(220, 30, 30);
  if (n.indexOf("bed") >= 0) return rgb(170, 40, 40);
  if (n.indexOf("apple") >= 0) return rgb(230, 180, 40);
  if (n.indexOf("compass") >= 0 || n.indexOf("clock") >= 0) return rgb(200, 200, 210);
  return rgb(150, 120, 190);
}

static void header(const String& left, uint16_t bg) {
  canvas.fillRect(0, 0, W, 11, bg);
  canvas.setTextColor(TFT_BLACK, bg);
  canvas.drawString(clip(left, 39), 2, 2);
}

static void showMessage(const String& title, const String& l1, const String& l2 = "", const String& l3 = "",
                        const String& l4 = "") {
  canvas.fillScreen(TFT_BLACK);
  header(title, rgb(90, 200, 120));
  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  int y = 20;
  for (const String* s : {&l1, &l2, &l3, &l4}) {
    String t = *s;
    while (t.length()) {
      canvas.drawString(t.substring(0, 39), 2, y);
      t = t.length() > 39 ? t.substring(39) : "";
      y += 11;
    }
    y += 3;
  }
  canvas.pushSprite(0, 0);
}

// ------------------------------------------------------------------ keyboard
struct Keys {
  String chars;
  bool enter = false, del = false, tab = false, esc = false, any = false;
};

static Keys readKeys() {
  Keys k;
  M5Cardputer.update();
  if (M5Cardputer.Keyboard.isChange() && M5Cardputer.Keyboard.isPressed()) {
    auto st = M5Cardputer.Keyboard.keysState();
    for (auto c : st.word) {
      if (c == '`') k.esc = true;
      else k.chars += c;
    }
    k.enter = st.enter;
    k.del = st.del;
    k.tab = st.tab;
    k.any = true;
  }
  return k;
}

static String textInput(const String& title, const String& hint, bool hidden) {
  String val;
  bool dirty = true;
  for (;;) {
    Keys k = readKeys();
    if (k.any) {
      val += k.chars;
      if (k.del && val.length()) val.remove(val.length() - 1);
      if (k.enter) return val;
      dirty = true;
    }
    if (dirty) {
      String shown = val;
      if (hidden && val.length()) {
        shown = "";
        for (size_t i = 0; i + 1 < val.length(); i++) shown += '*';
        shown += val[val.length() - 1];
      }
      showMessage(title, hint, "> " + shown + "_", "", "Enter = OK, Del = usun");
      dirty = false;
    }
    delay(10);
  }
}

// ------------------------------------------------------------------ app
static McAuth auth;
static Bot bot;
static bool sdOk = false;
static int sel = 0;              // cursor in GUI
static uint32_t selWinVersion = 0;
static String input;             // command line
static uint32_t lastDraw = 0, lastLogVer = 0, lastWinVer = 0, offlineSince = 0, lastCountdown = 0;
static uint32_t reconnectFails = 0;
static Step lastStep = Step::Offline;
static String lastStatus;
static bool needRedraw = true;
static String numBuf;
static uint32_t numAt = 0;

static void hexToUuid(const String& hex, uint8_t out[16]) {
  for (int i = 0; i < 16; i++) out[i] = (uint8_t)strtoul(hex.substring(i * 2, i * 2 + 2).c_str(), nullptr, 16);
}

// Scan for networks and let the user pick one with the arrows (like Bruce).
// Returns the SSID; prefixed with \x01 when the network has no password.
static String pickNetwork() {
  for (;;) {
    showMessage("WiFi", "Skanuje sieci...");
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    int n = WiFi.scanNetworks();
    struct Net { String ssid; int rssi; bool open; };
    std::vector<Net> nets;
    for (int i = 0; i < n; i++) {
      String ss = WiFi.SSID(i);
      if (!ss.length()) continue;
      bool dup = false;
      for (auto& x : nets) if (x.ssid == ss) { dup = true; if (WiFi.RSSI(i) > x.rssi) x.rssi = WiFi.RSSI(i); }
      if (!dup) nets.push_back({ss, WiFi.RSSI(i), WiFi.encryptionType(i) == WIFI_AUTH_OPEN});
    }
    WiFi.scanDelete();
    std::sort(nets.begin(), nets.end(), [](const Net& a, const Net& b) { return a.rssi > b.rssi; });
    int sel = 0, top = 0;
    const int rows = 10;
    int total = (int)nets.size() + 1;  // last entry = type the name by hand
    bool dirty = true;
    for (;;) {
      if (dirty) {
        canvas.fillScreen(TFT_BLACK);
        header("Wybierz WiFi (" + String(nets.size()) + ")", rgb(90, 200, 120));
        if (sel < top) top = sel;
        if (sel >= top + rows) top = sel - rows + 1;
        for (int i = top; i < total && i < top + rows; i++) {
          int y = 13 + (i - top) * 10;
          bool on = i == sel;
          if (on) canvas.fillRect(0, y - 1, W, 10, rgb(40, 70, 120));
          canvas.setTextColor(on ? TFT_WHITE : TFT_LIGHTGREY, on ? rgb(40, 70, 120) : TFT_BLACK);
          if (i < (int)nets.size()) {
            const Net& x = nets[i];
            int bars = x.rssi > -55 ? 4 : x.rssi > -67 ? 3 : x.rssi > -78 ? 2 : 1;
            String b = String("....").substring(0, 4 - bars);
            String sig = String("||||").substring(0, bars) + b;
            canvas.drawString(clip(x.ssid, 30), 2, y);
            canvas.drawString(sig + (x.open ? " o" : " *"), 196, y);
          } else {
            canvas.drawString("[ wpisz nazwe recznie ]", 2, y);
          }
        }
        canvas.setTextColor(rgb(120, 120, 120), TFT_BLACK);
        canvas.drawString("; . wybor  Enter OK  R skanuj", 2, H - 8);
        canvas.pushSprite(0, 0);
        dirty = false;
      }
      Keys k = readKeys();
      if (k.any) {
        dirty = true;
        for (size_t i = 0; i < k.chars.length(); i++) {
          char c = k.chars[i];
          if (c == ';' || c == ',') sel--;
          else if (c == '.' || c == '/') sel++;
          else if (c == 'r' || c == 'R') { sel = -100; break; }
        }
        if (sel == -100) break;  // rescan
        if (sel < 0) sel = total - 1;
        if (sel >= total) sel = 0;
        if (k.enter) {
          if (sel < (int)nets.size()) return nets[sel].open ? String("\x01") + nets[sel].ssid : nets[sel].ssid;
          return textInput("WiFi", "Wpisz nazwe sieci WiFi:", false);
        }
      }
      delay(10);
    }
  }
}

static bool connectWifi() {
  String ssid = cfgGet("wifi_ssid"), pass = cfgGet("wifi_pass");
  if (!ssid.length()) {
    ssid = pickNetwork();
    bool open = ssid.startsWith("\x01");
    if (open) ssid = ssid.substring(1);
    pass = open ? String("") : textInput("WiFi", "Haslo do \"" + ssid + "\":", true);
    if (sdOk) {
      saveConfigValue("wifi_ssid", ssid);
      saveConfigValue("wifi_pass", pass);
    }
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(ssid.c_str(), pass.c_str());
  uint32_t t = millis();
  while (WiFi.status() != WL_CONNECTED) {
    showMessage("WiFi", "Lacze z " + ssid + " ...", String((millis() - t) / 1000) + " s", "",
                "Esc = zmien siec");
    Keys k = readKeys();
    if (k.esc || millis() - t > 25000) {
      WiFi.disconnect();
      if (sdOk) saveConfigValue("wifi_ssid", "");
      showMessage("WiFi", "Nie udalo sie polaczyc.", "Restart za 3 s - wpiszesz siec od nowa.");
      delay(3000);
      ESP.restart();
    }
    delay(200);
  }
  stage(5);
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  t = millis();
  while (time(nullptr) < 1700000000 && millis() - t < 15000) {
    showMessage("WiFi", "Polaczono: " + WiFi.localIP().toString(), "Synchronizuje zegar...");
    delay(250);
  }
  return true;
}

static bool doAuth() {
  auth.insecureTls = cfgGet("tls_insecure", "0") == "1";
  auth.onStatus = [](const String& m) { showMessage("Konto Microsoft", m); };
  auth.onCode = [](const String& code, const String& url) {
    canvas.fillScreen(TFT_BLACK);
    header("Zaloguj konto Microsoft", rgb(90, 200, 120));
    canvas.setTextColor(TFT_WHITE, TFT_BLACK);
    canvas.drawString("Na telefonie wejdz na:", 4, 18);
    canvas.setTextColor(TFT_YELLOW, TFT_BLACK);
    canvas.drawString("microsoft.com/link", 4, 31);
    canvas.setTextColor(TFT_WHITE, TFT_BLACK);
    canvas.drawString("i wpisz kod:", 4, 46);
    canvas.setTextSize(3);
    canvas.setTextColor(TFT_GREEN, TFT_BLACK);
    canvas.drawString(code, 4, 60);
    canvas.setTextSize(1);
    canvas.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    canvas.drawString("Zaloguj sie kontem z Minecraftem.", 4, 96);
    canvas.drawString("Robisz to tylko raz.  Esc = anuluj", 4, 108);
    canvas.pushSprite(0, 0);
  };
  auth.keepWaiting = []() { return !readKeys().esc; };
  String err;
  if (!auth.ensure(err)) {
    showMessage("Blad logowania", err, "", "Enter = sprobuj ponownie", "Del = zapomnij konto");
    for (;;) {
      Keys k = readKeys();
      if (k.enter) return false;
      if (k.del) {
        auth.forget();
        return false;
      }
      delay(20);
    }
  }
  return true;
}

static void configureBot() {
  BotConfig& c = bot.cfg;
  c.host = cfgGet("server", "rgmc.pl").c_str();
  c.port = (uint16_t)cfgGet("port", "0").toInt();
  c.dnsServer = WiFi.dnsIP().toString().c_str();
  c.username = auth.acc.name.c_str();
  hexToUuid(auth.acc.uuid, c.uuid);
  c.online = true;
  c.scriptEnabled = cfgGet("script", "1") == "1";
  c.hotbarSlot = cfgGet("hotbar_slot", "5").toInt();
  c.selectorSlot = cfgGet("selector_slot", "11").toInt();
  c.command = cfgGet("command", "dzialka praca").c_str();
  c.confirmText = cfgGet("confirm_text", "Podejmij").c_str();
  c.confirmSlot = cfgGet("confirm_slot", "12").toInt();
  c.joinDelayMs = (uint32_t)(cfgGet("join_delay", "4").toFloat() * 1000);
  c.switchDelayMs = (uint32_t)(cfgGet("switch_delay", "6").toFloat() * 1000);
  c.loginPassword = cfgGet("login", "0") == "1" ? cfgGet("login_password").c_str() : "";
  c.autoJob = cfgGet("auto_job", "1") == "1";
  c.preferredJob = cfgGet("job_slot", "0").toInt();
  c.freeItems = cfgGet("free_item", "lime_wool,green_wool").c_str();
}

// interactive=false is used by auto-reconnect: never blocks on an error screen, just tries again later.
static bool connectBot(bool interactive = true) {
  String err;
  if (WiFi.status() != WL_CONNECTED) {
    showMessage("WiFi", "Brak WiFi - lacze ponownie...");
    WiFi.reconnect();
    uint32_t t = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t < 15000) delay(200);
    if (WiFi.status() != WL_CONNECTED) {
      bot.addLog("Brak WiFi, sprobuje pozniej");
      return false;
    }
  }
  if (interactive) {
    while (!auth.ensure(err)) {
      if (!doAuth()) continue;
    }
  } else if (!auth.ensure(err)) {
    bot.addLog(std::string("Logowanie: ") + err.c_str());
    return false;
  }
  configureBot();
  stage(7);
  showMessage("MCBot", "Lacze z " + String(bot.cfg.host.c_str()) + " ...", "Konto: " + auth.acc.name);
  bool ok = bot.start();
  stage(8);
  needRedraw = true;
  return ok;
}

static void drawWindow() {
  const WindowView& w = bot.win;
  canvas.fillScreen(TFT_BLACK);
  bool pick = bot.step == Step::UserPick || bot.step == Step::ConfirmPick;
  header(disp(w.title) + (pick ? "  <wybierz>" : ""), pick ? rgb(255, 200, 60) : rgb(120, 170, 255));
  int slots = w.containerSlots;
  int rows = w.rows ? w.rows : (slots + 8) / 9;
  if (rows > 6) rows = 6;
  if (rows < 1) rows = 1;
  int cw = 26, ch = rows <= 4 ? 17 : 14;
  int gx = (W - 9 * cw) / 2, gy = 13;
  if (sel >= slots) sel = slots - 1;
  if (sel < 0) sel = 0;
  for (int i = 0; i < rows * 9 && i < slots; i++) {
    int x = gx + (i % 9) * cw, y = gy + (i / 9) * ch;
    const Item& it = i < (int)w.items.size() ? w.items[i] : Item();
    canvas.fillRect(x + 1, y + 1, cw - 2, ch - 2, itemColor(it));
    if (!it.empty() && it.id != -2) {
      String nm = disp(itemDisplayName(it));
      if (nm.length()) {
        canvas.setTextColor(TFT_BLACK);
        canvas.drawString(nm.substring(0, 1), x + 3, y + (ch - 8) / 2);
      }
    }
    if (i == sel) {
      canvas.drawRect(x, y, cw, ch, TFT_WHITE);
      canvas.drawRect(x + 1, y + 1, cw - 2, ch - 2, TFT_WHITE);
    }
  }
  int iy = gy + rows * ch + 2;
  const Item& s = sel < (int)w.items.size() ? w.items[sel] : Item();
  canvas.setTextColor(TFT_YELLOW, TFT_BLACK);
  String nm = s.empty() ? String("(pusto)") : disp(itemDisplayName(s));
  canvas.drawString(clip("#" + String(sel + 1) + " " + nm, 39), 2, iy);
  canvas.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  int ly = iy + 9;
  for (size_t i = 0; i < s.lore.size() && ly < H - 9; i++, ly += 9) canvas.drawString(clip(disp(s.lore[i]), 39), 2, ly);
  canvas.setTextColor(rgb(120, 120, 120), TFT_BLACK);
  String help = numBuf.length() ? ("slot: " + numBuf) : String(";.,/ ruch  Enter klik  Esc zamknij");
  canvas.drawString(help, 2, H - 8);
  canvas.pushSprite(0, 0);
}

static void drawMain() {
  canvas.fillScreen(TFT_BLACK);
  uint16_t hc = bot.connected() ? rgb(90, 200, 120) : rgb(230, 90, 90);
  header(String(bot.stepName()) + " | " + auth.acc.name, hc);
  canvas.setTextColor(TFT_YELLOW, TFT_BLACK);
  canvas.drawString(clip(disp(bot.status), 39), 2, 14);
  canvas.setTextColor(TFT_WHITE, TFT_BLACK);
  // last log lines, wrapped
  std::vector<String> lines;
  for (auto& l : bot.log) {
    String t = disp(l);
    while (t.length() > 39) {
      lines.push_back(t.substring(0, 39));
      t = t.substring(39);
    }
    if (t.length()) lines.push_back(t);
  }
  int maxLines = 10;
  int start = lines.size() > (size_t)maxLines ? lines.size() - maxLines : 0;
  int y = 25;
  for (size_t i = start; i < lines.size(); i++, y += 9) canvas.drawString(lines[i], 2, y);
  canvas.fillRect(0, H - 11, W, 11, rgb(30, 30, 40));
  canvas.setTextColor(TFT_CYAN, rgb(30, 30, 40));
  if (!bot.connected()) canvas.drawString("Enter = polacz ponownie", 2, H - 9);
  else if (input.length()) canvas.drawString(clip("/" + input + "_", 39), 2, H - 9);
  else canvas.drawString("pisz komende + Enter, Tab = skrypt", 2, H - 9);
  canvas.pushSprite(0, 0);
}

void setup() {
  auto mcfg = M5.config();
  M5Cardputer.begin(mcfg, true);
  // Landscape: Cardputer normally uses rotation 1; if the panel reports portrait, try the others.
  for (int r : {1, 3, 0, 2}) {
    M5.Display.setRotation(r);
    if (M5.Display.width() > M5.Display.height()) break;
  }
  M5Cardputer.Display.setBrightness(80);
  canvas.setColorDepth(8);
  canvas.createSprite(W, H);
  if (!canvas.getBuffer()) M5.Display.fillScreen(TFT_RED);  // out of RAM - should never happen
  canvas.setTextSize(1);

  esp_reset_reason_t rr = esp_reset_reason();
  bool crashed = rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT ||
                 rr == ESP_RST_BROWNOUT;
  if (crashed && g_stageMagic == 0xC0FFEE42) {
    showMessage("Poprzednio sie wywalil", String("Etap: ") + stageName(g_stage) + " (" + String(g_stage) + ")",
                "Powod: " + String((int)rr) + " pakiet " + String(g_lastPkt >> 24) + "/0x" + String((g_lastPkt >> 16) & 0xff, HEX) +
                    " " + String(g_lastLen) + "B",
                "Wolny RAM min: " + String(g_minHeap / 1024) + " KB", "Zdjecie i wyslij :)  Enter = dalej");
    uint32_t t0 = millis();
    while (!readKeys().enter && millis() - t0 < 60000) delay(20);
  }
#ifdef HAVE_COREDUMP
  // exact crash location (program counter + call chain) saved by the system in flash
  if (esp_core_dump_image_check() == ESP_OK) {
    esp_core_dump_summary_t* sum = (esp_core_dump_summary_t*)malloc(sizeof(esp_core_dump_summary_t));
    if (sum && esp_core_dump_get_summary(sum) == ESP_OK) {
      char l1[48], l2[48], l3[48];
      snprintf(l1, sizeof(l1), "PC %08lx  %s", (unsigned long)sum->exc_pc, sum->exc_task);
      String bt;
      for (uint32_t i = 0; i < sum->exc_bt_info.depth && i < 6; i++) {
        char b[12];
        snprintf(b, sizeof(b), "%08lx ", (unsigned long)sum->exc_bt_info.bt[i]);
        bt += b;
      }
      snprintf(l2, sizeof(l2), "%s", bt.substring(0, 36).c_str());
      snprintf(l3, sizeof(l3), "%s", bt.length() > 36 ? bt.substring(36, 72).c_str() : "");
      showMessage("Szczegoly bledu", l1, l2, l3, "Zdjecie i wyslij :)  Enter = dalej");
      uint32_t t0 = millis();
      while (!readKeys().enter && millis() - t0 < 60000) delay(20);
    }
    free(sum);
    esp_core_dump_image_erase();
  }
#endif
  stage(1);
  showMessage("MCBot", "Start...", "Plytka: " + String((int)M5.getBoard()) + "  ekran: " + String(M5.Display.width()) + "x" + String(M5.Display.height()) + " r" + String(M5.Display.getRotation()));
  stage(2);
  sdSpi.begin(40, 39, 14, 12);
  sdOk = SD.begin(12, sdSpi, 20000000);
  stage(3);
  if (sdOk) {
    SD.mkdir("/mcbot");  // only our own folder; nothing else on the card is touched
    if (!loadConfig()) {
      File f = SD.open(CFG_PATH, FILE_WRITE);
      if (f) {
        f.print(CFG_TEMPLATE);
        f.close();
      }
      loadConfig();
    }
    if (cfgGet("reconnect_delay").length() == 0) {  // config from an older version -> turn reconnect on
      saveConfigValue("auto_reconnect", "1");
      saveConfigValue("reconnect_delay", "15");
    }
    addMissingConfigKeys();
    auth.load();
  } else {
    showMessage("MCBot", "Brak karty SD - ustawienia nie", "zostana zapamietane.", "", "Enter = dalej");
    while (!readKeys().enter) delay(20);
  }

  if (cfgGet("login", "0") == "1" && cfgGet("login_password").length() == 0) {
    String pw = textInput("Haslo /login", "Haslo do /login na serwerze:", true);
    if (sdOk) saveConfigValue("login_password", pw);
    else cfg["login_password"] = pw;
  }
  stage(4);
  connectWifi();
  stage(6);
  while (!doAuth()) {
  }
  bot.nowMs = []() { return (uint32_t)millis(); };
  g_lastPkt = 0;
  g_lastLen = 0;
  g_minHeap = ESP.getFreeHeap();
  bot.onPacket = [](int phase, int id, size_t len) {
    g_lastPkt = ((uint32_t)phase << 24) | ((uint32_t)(id & 0xff) << 16);
    g_lastLen = (uint32_t)len;
    uint32_t h = ESP.getMinFreeHeap();
    if (h < g_minHeap) g_minHeap = h;
  };
  bot.sessionJoin = [](const std::string& h, std::string& e) { return auth.sessionJoin(h, e); };
  connectBot();
}

void loop() {
  Keys k = readKeys();
  try {
    bot.loop();
  } catch (const std::bad_alloc&) {
    bot.stop("Brak pamieci RAM (wolne: " + std::to_string(ESP.getFreeHeap() / 1024) + " KB)");
  }
  bool winOpen = bot.win.id > 0 && bot.win.ready;

  if (bot.win.version / 1000 != selWinVersion) {  // a new window was opened -> reset cursor
    selWinVersion = bot.win.version / 1000;
    sel = 0;
    numBuf = "";
  }

  if (k.any && bot.autoPickPending()) {  // any key during the 2 s countdown = choose yourself
    bot.cancelAutoPick();
    k = Keys();
    needRedraw = true;
  }
  if (k.any) {
    needRedraw = true;
    if (winOpen) {
      int slots = bot.win.containerSlots;
      for (size_t i = 0; i < k.chars.length(); i++) {
        char c = k.chars[i];
        if (c == ';') sel -= 9;
        else if (c == '.') sel += 9;
        else if (c == ',') sel -= 1;
        else if (c == '/') sel += 1;
        else if (c >= '0' && c <= '9') {
          if (millis() - numAt > 1500) numBuf = "";
          numBuf += c;
          numAt = millis();
          int n = numBuf.toInt();
          if (n >= 1 && n <= slots) sel = n - 1;
        }
      }
      if (sel < 0) sel = 0;
      if (sel >= slots) sel = slots - 1;
      if (k.enter) {
        numBuf = "";
        bot.userClick(sel);
      }
      if (k.esc) bot.userCloseWindow();
    } else if (!bot.connected()) {
      if (k.enter) connectBot();
    } else {
      for (size_t i = 0; i < k.chars.length(); i++)
        if (!(input.length() == 0 && k.chars[i] == '/')) input += k.chars[i];
      if (k.del && input.length()) input.remove(input.length() - 1);
      if (k.esc) input = "";
      if (k.enter && input.length()) {
        bot.sendCommand(input.c_str());
        input = "";
      }
      if (k.tab) bot.restartScript();
    }
  }

  // auto reconnect
  if (!bot.connected()) {
    if (!offlineSince) {
      offlineSince = millis();
      // Blocked by an anti-bot (e.g. Sonar)? Then stop retrying - hammering only makes the block longer.
      String why = String(bot.kickReason.c_str());
      why.toLowerCase();
      if (why.indexOf("sonar") >= 0 || why.indexOf("denied") >= 0 || why.indexOf("verif") >= 0 ||
          why.indexOf("antibot") >= 0 || why.indexOf("antybot") >= 0 || why.indexOf("blacklist") >= 0) {
        cfg["auto_reconnect"] = "0";
        bot.status = "Serwer blokuje boty - nie lacze ponownie";
        bot.addLog("Antybot serwera zablokowal wejscie. Auto-reconnect wylaczony.");
      }
    }
    if (cfgGet("auto_reconnect", "1") == "1") {
      // 15 s, then longer after repeated failures (max 2 min) so the server doesn't block us
      uint32_t base = (uint32_t)cfgGet("reconnect_delay", "15").toInt() * 1000;
      uint32_t wait = base * (1u << (reconnectFails < 3 ? reconnectFails : 3));
      if (wait > 120000) wait = 120000;
      uint32_t left = millis() - offlineSince < wait ? (wait - (millis() - offlineSince)) / 1000 : 0;
      if (left != lastCountdown) {
        lastCountdown = left;
        bot.status = "Ponowne laczenie za " + std::to_string(left) + " s (Esc = stop)";
      }
      if (k.esc) {
        cfg["auto_reconnect"] = "0";
        bot.status = "Auto-reconnect wylaczony (Enter = polacz)";
      } else if (left == 0) {
        offlineSince = 0;
        reconnectFails++;
        connectBot(false);
      }
    }
  } else {
    offlineSince = 0;
    if (bot.step != Step::Connecting && bot.step != Step::Login && bot.step != Step::Config) reconnectFails = 0;
  }

  if (bot.logVersion != lastLogVer || bot.win.version != lastWinVer || bot.step != lastStep ||
      lastStatus != bot.status.c_str()) {
    lastLogVer = bot.logVersion;
    lastWinVer = bot.win.version;
    lastStep = bot.step;
    lastStatus = bot.status.c_str();
    needRedraw = true;
  }
  if (needRedraw && millis() - lastDraw > 60) {
    lastDraw = millis();
    needRedraw = false;
    if (bot.win.id > 0 && bot.win.ready) drawWindow();
    else drawMain();
  }
}
