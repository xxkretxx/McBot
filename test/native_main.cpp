// PC test runner: drives the same protocol/bot code as the Cardputer against test/server.js.
#include <chrono>
#include <cstdio>
#include <thread>

#include "../src/mc/bot.h"

static uint32_t nowMs() {
  using namespace std::chrono;
  return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

int main(int argc, char** argv) {
  Bot bot;
  bot.nowMs = nowMs;
  bot.cfg.host = "127.0.0.1";
  bot.cfg.port = 25599;
  bot.cfg.username = "Tester";
  for (int i = 0; i < 16; i++) bot.cfg.uuid[i] = (uint8_t)(i * 17);
  bot.cfg.joinDelayMs = 800;
  bot.cfg.switchDelayMs = 800;
  if (getenv("MCPASS")) bot.cfg.loginPassword = getenv("MCPASS");
  int pick = argc > 1 ? atoi(argv[1]) : 4;  // 1-based job slot "chosen by the user"
  bot.sessionJoin = [](const std::string& hash, std::string&) {
    printf("CLIENT_HASH %s\n", hash.c_str());
    return true;
  };
  if (!bot.start()) {
    printf("start failed: %s\n", bot.status.c_str());
    return 1;
  }
  uint32_t t0 = nowMs(), lastLog = 0;
  Step last = Step::Offline;
  size_t printed = 0;
  uint32_t lastWinVer = 0;
  while (nowMs() - t0 < 60000) {
    bot.loop();
    while (printed < bot.log.size()) printf("LOG %s\n", bot.log[printed++].c_str());
    if (bot.log.size() < printed) printed = bot.log.size();
    if (bot.step != last) {
      printf("STEP %s | %s\n", bot.stepName(), bot.status.c_str());
      last = bot.step;
    }
    if (bot.win.id > 0 && bot.win.ready && bot.win.version != lastWinVer) {
      lastWinVer = bot.win.version;
      printf("WINDOW '%s' rows=%d slots=%d\n", bot.win.title.c_str(), bot.win.rows, bot.win.containerSlots);
      for (int i = 0; i < bot.win.containerSlots; i++) {
        const Item& it = bot.win.items[i];
        if (it.empty()) continue;
        printf("  [%2d] %s (%s)%s%s\n", i + 1, itemDisplayName(it).c_str(), itemRegistryName(it.id),
               it.lore.empty() ? "" : " | ", it.lore.empty() ? "" : it.lore[0].c_str());
      }
    }
    if (bot.step == Step::UserPick) {
      std::this_thread::sleep_for(std::chrono::milliseconds(300));
      printf("USER picks slot %d\n", pick);
      bot.userClick(pick - 1);
    }
    if (bot.step == Step::Offline && !bot.connected()) {
      printf("OFFLINE: %s\n", bot.status.c_str());
      break;
    }
    for (auto& l : bot.log)
      if (l.find("Zatrudni") != std::string::npos) {
        printf("RESULT_OK\n");
        return 0;
      }
    (void)lastLog;
  }
  printf("RESULT_FAIL\n");
  return 1;
}
