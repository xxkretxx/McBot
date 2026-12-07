// Microsoft -> Xbox Live -> Minecraft login on the ESP32 (device code flow, like on consoles).
#pragma once
#include <Arduino.h>
#include <WiFiClientSecure.h>

#include <functional>
#include <string>

struct McAccount {
  String name;
  String uuid;          // 32 hex chars, no dashes
  String mcToken;
  uint32_t mcExpires = 0;  // unix time
  String refreshToken;  // Microsoft (live.com) refresh token
};

class McAuth {
 public:
  McAccount acc;
  bool insecureTls = false;
  String path = "/mcbot/konto.json";

  // UI hooks
  std::function<void(const String& code, const String& url)> onCode;
  std::function<void(const String& msg)> onStatus;
  std::function<bool()> keepWaiting;  // return false to cancel device-code waiting

  bool load();
  bool save();
  void forget();
  // Makes sure acc.mcToken is valid (refreshes or asks for device-code login).
  bool ensure(String& err);
  // Called by the bot during login to a premium server.
  bool sessionJoin(const std::string& serverHash, std::string& err);

 private:
  bool ensureInner(String& err);
  bool deviceCodeLogin(String& msToken, String& err);
  bool refreshMs(String& msToken, String& err);
  bool xboxToMinecraft(const String& msToken, String& err);
  bool fetchProfile(String& err);
  int post(const String& url, const String& body, const char* ctype, String& resp, const char* hName = nullptr,
           const String& hVal = String());
  int get(const String& url, const String& bearer, String& resp);
  String netErr_;  // details of the last failed connection (TLS error, free RAM)
  void noteNetErr(WiFiClientSecure& c, int code);
};
