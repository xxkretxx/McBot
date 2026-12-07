#include "auth.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <SD.h>
#include <WiFiClientSecure.h>
#include <time.h>

#include "certs.h"

// Public "Minecraft for Nintendo Switch" title id - the same one prismarine-auth/mineflayer use for
// device-code logins (login.live.com flow). No secret involved.
static const char* CLIENT_ID = "00000000441cc96b";
static const char* SCOPE = "service::user.auth.xboxlive.com::MBI_SSL";

static String urlEncode(const String& s) {
  String o;
  const char* hex = "0123456789ABCDEF";
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') o += c;
    else {
      o += '%';
      o += hex[(c >> 4) & 15];
      o += hex[c & 15];
    }
  }
  return o;
}

static uint32_t nowUnix() { return (uint32_t)time(nullptr); }

void McAuth::noteNetErr(WiFiClientSecure& c, int code) {
  if (code > 0) return;
  char buf[96] = {0};
  int e = c.lastError(buf, sizeof(buf));
  netErr_ = String(" [") + (e ? String(buf) : String("brak polaczenia")) + ", RAM " + String(ESP.getFreeHeap() / 1024) +
            "KB, blok " + String(ESP.getMaxAllocHeap() / 1024) + "KB]";
}

int McAuth::post(const String& url, const String& body, const char* ctype, String& resp, const char* hName,
                 const String& hVal) {
  WiFiClientSecure client;
  if (insecureTls) client.setInsecure();
  else client.setCACert(ROOT_CAS);
  HTTPClient http;
  http.setTimeout(20000);
  if (!http.begin(client, url)) return -1;
  http.addHeader("Content-Type", ctype);
  http.addHeader("Accept", "application/json");
  if (hName) http.addHeader(hName, hVal);
  int code = http.POST(body);
  resp = code > 0 ? http.getString() : String();
  http.end();
  noteNetErr(client, code);
  return code;
}

int McAuth::get(const String& url, const String& bearer, String& resp) {
  WiFiClientSecure client;
  if (insecureTls) client.setInsecure();
  else client.setCACert(ROOT_CAS);
  HTTPClient http;
  http.setTimeout(20000);
  if (!http.begin(client, url)) return -1;
  http.addHeader("Authorization", String("Bearer ") + bearer);
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  resp = code > 0 ? http.getString() : String();
  http.end();
  noteNetErr(client, code);
  return code;
}

bool McAuth::load() {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  JsonDocument d;
  DeserializationError e = deserializeJson(d, f);
  f.close();
  if (e) return false;
  acc.name = d["name"] | "";
  acc.uuid = d["uuid"] | "";
  acc.mcToken = d["mc_token"] | "";
  acc.mcExpires = d["mc_expires"] | 0;
  acc.refreshToken = d["refresh_token"] | "";
  return acc.refreshToken.length() > 0;
}

bool McAuth::save() {
  SD.mkdir("/mcbot");
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  JsonDocument d;
  d["name"] = acc.name;
  d["uuid"] = acc.uuid;
  d["mc_token"] = acc.mcToken;
  d["mc_expires"] = acc.mcExpires;
  d["refresh_token"] = acc.refreshToken;
  serializeJson(d, f);
  f.close();
  return true;
}

void McAuth::forget() {
  acc = McAccount();
  SD.remove(path);
}

bool McAuth::refreshMs(String& msToken, String& err) {
  String body = "client_id=" + String(CLIENT_ID) + "&scope=" + urlEncode(SCOPE) +
                "&grant_type=refresh_token&refresh_token=" + urlEncode(acc.refreshToken);
  String resp;
  int code = post("https://login.live.com/oauth20_token.srf", body, "application/x-www-form-urlencoded", resp);
  if (code != 200) {
    err = "Odswiezenie tokenu MS: HTTP " + String(code);
    return false;
  }
  JsonDocument d;
  if (deserializeJson(d, resp)) { err = "Zly JSON (MS)"; return false; }
  msToken = d["access_token"] | "";
  String rt = d["refresh_token"] | "";
  if (rt.length()) acc.refreshToken = rt;
  return msToken.length() > 0;
}

bool McAuth::deviceCodeLogin(String& msToken, String& err) {
  String body = "client_id=" + String(CLIENT_ID) + "&scope=" + urlEncode(SCOPE) + "&response_type=device_code";
  String resp;
  int code = post("https://login.live.com/oauth20_connect.srf", body, "application/x-www-form-urlencoded", resp);
  if (code != 200) {
    err = "Kod logowania: HTTP " + String(code);
    return false;
  }
  JsonDocument d;
  if (deserializeJson(d, resp)) { err = "Zly JSON (kod)"; return false; }
  String userCode = d["user_code"] | "";
  String deviceCode = d["device_code"] | "";
  String uri = d["verification_uri"] | "https://www.microsoft.com/link";
  int interval = d["interval"] | 5;
  int expires = d["expires_in"] | 900;
  if (!userCode.length()) { err = "Brak kodu"; return false; }
  if (onCode) onCode(userCode, uri);
  uint32_t start = millis();
  uint32_t lastPoll = millis();
  while (millis() - start < (uint32_t)expires * 1000) {
    if (keepWaiting && !keepWaiting()) { err = "Anulowano"; return false; }
    if (millis() - lastPoll < (uint32_t)interval * 1000) { delay(50); continue; }
    lastPoll = millis();
    String pb = "client_id=" + String(CLIENT_ID) + "&device_code=" + urlEncode(deviceCode) +
                "&grant_type=" + urlEncode("urn:ietf:params:oauth:grant-type:device_code");
    String pr;
    int pc = post("https://login.live.com/oauth20_token.srf?client_id=" + String(CLIENT_ID), pb,
                  "application/x-www-form-urlencoded", pr);
    JsonDocument t;
    if (pc <= 0 || deserializeJson(t, pr)) continue;
    String e = t["error"] | "";
    if (e == "authorization_pending") continue;
    if (e == "slow_down") { interval += 5; continue; }
    if (e.length()) { err = "Logowanie: " + e; return false; }
    msToken = t["access_token"] | "";
    acc.refreshToken = t["refresh_token"] | "";
    if (msToken.length()) return true;
  }
  err = "Kod wygasl";
  return false;
}

bool McAuth::xboxToMinecraft(const String& msToken, String& err) {
  if (onStatus) onStatus("Xbox Live...");
  JsonDocument ub;
  ub["Properties"]["AuthMethod"] = "RPS";
  ub["Properties"]["SiteName"] = "user.auth.xboxlive.com";
  ub["Properties"]["RpsTicket"] = String("t=") + msToken;
  ub["RelyingParty"] = "http://auth.xboxlive.com";
  ub["TokenType"] = "JWT";
  String body, resp;
  serializeJson(ub, body);
  int code = post("https://user.auth.xboxlive.com/user/authenticate", body, "application/json", resp,
                  "x-xbl-contract-version", "1");
  if (code != 200) { err = "Xbox (user): HTTP " + String(code); return false; }
  JsonDocument ur;
  if (deserializeJson(ur, resp)) { err = "Zly JSON (xbox)"; return false; }
  String xblToken = ur["Token"] | "";

  JsonDocument xb;
  xb["Properties"]["SandboxId"] = "RETAIL";
  xb["Properties"]["UserTokens"][0] = xblToken;
  xb["RelyingParty"] = "rp://api.minecraftservices.com/";
  xb["TokenType"] = "JWT";
  body = "";
  serializeJson(xb, body);
  code = post("https://xsts.auth.xboxlive.com/xsts/authorize", body, "application/json", resp, "x-xbl-contract-version",
              "1");
  JsonDocument xr;
  deserializeJson(xr, resp);
  if (code != 200) {
    uint32_t xerr = xr["XErr"].as<uint32_t>();
    if (xerr == 2148916233UL) err = "Konto nie ma profilu Xbox (wejdz raz na minecraft.net)";
    else if (xerr == 2148916238UL) err = "Konto dziecka - potrzebna zgoda rodzica (Microsoft Family)";
    else err = "XSTS: HTTP " + String(code) + " XErr " + String(xerr);
    return false;
  }
  String xsts = xr["Token"] | "";
  String uhs = xr["DisplayClaims"]["xui"][0]["uhs"] | "";

  if (onStatus) onStatus("Minecraft...");
  JsonDocument mb;
  mb["identityToken"] = String("XBL3.0 x=") + uhs + ";" + xsts;
  body = "";
  serializeJson(mb, body);
  code = post("https://api.minecraftservices.com/authentication/login_with_xbox", body, "application/json", resp);
  if (code != 200) { err = "Minecraft login: HTTP " + String(code); return false; }
  JsonDocument mr;
  if (deserializeJson(mr, resp)) { err = "Zly JSON (mc)"; return false; }
  acc.mcToken = mr["access_token"] | "";
  uint32_t exp = mr["expires_in"] | 86400;
  acc.mcExpires = nowUnix() + exp;
  return acc.mcToken.length() > 0;
}

bool McAuth::fetchProfile(String& err) {
  String resp;
  int code = get("https://api.minecraftservices.com/minecraft/profile", acc.mcToken, resp);
  if (code == 404) { err = "To konto nie ma kupionego Minecrafta Java"; return false; }
  if (code != 200) { err = "Profil: HTTP " + String(code); return false; }
  JsonDocument d;
  if (deserializeJson(d, resp)) { err = "Zly JSON (profil)"; return false; }
  acc.uuid = d["id"] | "";
  acc.name = d["name"] | "";
  return acc.uuid.length() == 32;
}

bool McAuth::ensure(String& err) {
  netErr_ = "";
  bool r = ensureInner(err);
  if (!r && netErr_.length()) err += netErr_;
  return r;
}

bool McAuth::ensureInner(String& err) {
  if (acc.mcToken.length() && acc.uuid.length() == 32 && acc.mcExpires > nowUnix() + 3600) return true;
  String ms;
  bool ok = false;
  if (acc.refreshToken.length()) {
    if (onStatus) onStatus("Odswiezam logowanie...");
    ok = refreshMs(ms, err);
  }
  if (!ok) {
    if (onStatus) onStatus("Pobieram kod logowania...");
    if (!deviceCodeLogin(ms, err)) return false;
  }
  save();  // keep the new refresh token even if later steps fail
  if (!xboxToMinecraft(ms, err)) return false;
  if (onStatus) onStatus("Profil...");
  if (!fetchProfile(err)) return false;
  save();
  return true;
}

bool McAuth::sessionJoin(const std::string& serverHash, std::string& err) {
  JsonDocument d;
  d["accessToken"] = acc.mcToken;
  d["selectedProfile"] = acc.uuid;
  d["serverId"] = serverHash.c_str();
  String body, resp;
  serializeJson(d, body);
  netErr_ = "";
  int code = post("https://sessionserver.mojang.com/session/minecraft/join", body, "application/json", resp);
  if (code == 204 || code == 200) return true;
  err = "HTTP " + std::to_string(code);
  if (code <= 0) err += netErr_.c_str();
  if (code == 403) err += " (token wygasl - zrestartuj)";
  return false;
}
