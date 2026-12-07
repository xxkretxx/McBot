// Minecraft Java 26.1.x (protocol 775) headless client + the "praca" script.
#pragma once
#include <stdint.h>

#include <deque>
#include <functional>
#include <string>
#include <vector>

#include "conn.h"
#include "slot.h"

static const int MC_PROTOCOL = 775;  // Minecraft 26.1 / 26.1.1 / 26.1.2

struct BotConfig {
  std::string host = "rgmc.pl";
  uint16_t port = 0;          // 0 = use SRV record, fallback 25565
  std::string dnsServer;      // for the SRV lookup
  std::string username;
  uint8_t uuid[16] = {0};
  bool online = true;         // premium account (encryption + session join)
  // script (slot numbers are 1-based, like you count them in game)
  bool scriptEnabled = true;
  int hotbarSlot = 5;
  int selectorSlot = 11;
  std::string command = "dzialka praca";
  std::string confirmText = "Podejmij";
  int confirmSlot = 12;
  uint32_t joinDelayMs = 4000;
  uint32_t switchDelayMs = 6000;
  std::string loginPassword;  // non-empty: send "/login <password>" after joining
  bool autoJob = true;        // take the first free job by itself
  int preferredJob = 0;       // >0: try this slot (1-based) first if it is free
  std::string freeItems = "lime_wool,green_wool";  // item = free job (red_wool = taken)
};

struct WindowView {
  int id = -1;
  int type = -1;
  std::string title;
  int rows = 0;            // rows of the container part (0 if not a chest-like GUI)
  int containerSlots = 0;  // number of slots belonging to the container (without player inventory)
  std::vector<Item> items;
  int stateId = 0;
  bool ready = false;      // contents received
  uint32_t version = 0;    // bumps on every change (for redraw)
};

enum class Step {
  Offline, Connecting, Login, Config, WaitJoin, JoinDelay, WaitSelector, WaitSwitch, SwitchDelay,
  WaitJobs, UserPick, WaitConfirm, ConfirmPick, RetryWait, Done
};

enum class Phase { Handshake, Login, Config, Play };

class Bot {
 public:
  BotConfig cfg;
  // Called during login for premium servers. Must POST to sessionserver.mojang.com/session/minecraft/join.
  std::function<bool(const std::string& serverHash, std::string& err)> sessionJoin;
  std::function<uint32_t()> nowMs;
  // Called right before each packet is handled (used for crash diagnostics on the device).
  std::function<void(int phase, int id, size_t len)> onPacket;

  bool start();           // connect + login (blocking up to ~10 s for TCP connect)
  void loop();            // call as often as possible
  void stop(const std::string& why = "");
  bool connected() const { return conn_.isOpen(); }

  // UI actions
  void userClick(int slot);  // 0-based slot index in the open window
  void userCloseWindow();
  void sendCommand(std::string cmd, bool secret = false);
  void restartScript();
  void cancelAutoPick();      // user pressed a key while the auto pick was counting down
  bool autoPickPending() const { return autoPick_; }

  Step step = Step::Offline;
  bool jobTaken = false;     // set once "Podejmij prace" was clicked
  std::string status;
  std::string kickReason;
  WindowView win;
  std::deque<std::string> log;
  uint32_t logVersion = 0;
  const char* stepName() const;
  void addLog(const std::string& s);
  bool wantPacket(int id) const;

 private:
  void handle(int id, Reader& r);
  void handleLogin(int id, Reader& r);
  void handleConfig(int id, Reader& r);
  void handlePlay(int id, Reader& r);
  void sendClientInfo(int packetId);
  void sendBrand(int packetId);
  void clickSlot(int slot);
  void onWindowReady();
  void scriptTick(uint32_t now);
  void setStep(Step s, uint32_t timeoutMs = 0);

  Conn conn_;
  Phase phase_ = Phase::Handshake;
  uint32_t stepAt_ = 0, deadline_ = 0, lastMove_ = 0, lastTick_ = 0, lastRx_ = 0;
  int retries_ = 0;
  int seq_ = 0;
  bool spawned_ = false, loadedSent_ = false;
  int pendingClick_ = -1;
  bool autoPick_ = false;
  uint32_t loginAt_ = 0;
  bool loginSent_ = false;
  uint32_t lastRxBytes_ = 0;
  uint32_t retryAt_ = 0;
  int jobAttempts_ = 0;
  int findFreeJob() const;
  void retryJobs(uint32_t delayMs, const std::string& why);
  std::string trace_;  // packet ids seen (debug)
  uint32_t traceCount_ = 0;
  uint32_t clickAt_ = 0;
  int heldSlot_ = 0;
  double x_ = 0, y_ = 0, z_ = 0;
  float yaw_ = 0, pitch_ = 0;
  uint32_t joinCount_ = 0, joinCountAtClick_ = 0;
  uint32_t openCount_ = 0, clickedOpenCount_ = 0, openCountAtStep_ = 0;
};
