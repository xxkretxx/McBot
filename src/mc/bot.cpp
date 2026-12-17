#include "bot.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "crypto.h"
#include "nbt.h"

// ---- packet ids, protocol 775 ----
namespace L {  // login
enum { C_DISCONNECT = 0x00, C_ENCRYPTION = 0x01, C_SUCCESS = 0x02, C_COMPRESS = 0x03, C_PLUGIN_REQ = 0x04,
       C_COOKIE_REQ = 0x05 };
enum { S_START = 0x00, S_ENCRYPTION = 0x01, S_PLUGIN_RESP = 0x02, S_ACK = 0x03, S_COOKIE_RESP = 0x04 };
}  // namespace L
namespace C {  // configuration
enum { C_COOKIE_REQ = 0x00, C_DISCONNECT = 0x02, C_FINISH = 0x03, C_KEEPALIVE = 0x04, C_PING = 0x05,
       C_ADD_PACK = 0x09, C_TRANSFER = 0x0b, C_KNOWN_PACKS = 0x0e, C_CODE_OF_CONDUCT = 0x13 };
enum { S_SETTINGS = 0x00, S_COOKIE_RESP = 0x01, S_CUSTOM_PAYLOAD = 0x02, S_FINISH = 0x03, S_KEEPALIVE = 0x04,
       S_PONG = 0x05, S_PACK_RESP = 0x06, S_KNOWN_PACKS = 0x07, S_ACCEPT_COC = 0x09 };
}  // namespace C
namespace P {  // play
enum { C_CHUNK_BATCH_FINISHED = 0x0b, C_CLOSE_WINDOW = 0x11, C_WINDOW_ITEMS = 0x12, C_SET_SLOT = 0x14,
       C_COOKIE_REQ = 0x15, C_KICK = 0x20, C_KEEPALIVE = 0x2c, C_LOGIN = 0x31, C_OPEN_WINDOW = 0x3b, C_PING = 0x3d,
       C_POSITION = 0x48, C_ADD_PACK = 0x51, C_RESPAWN = 0x52, C_HELD_SLOT = 0x69, C_START_CONFIG = 0x76,
       C_SYSTEM_CHAT = 0x79, C_TRANSFER = 0x81 };
enum { S_TELEPORT_CONFIRM = 0x00, S_CHAT_COMMAND = 0x07, S_CHUNK_BATCH_RECEIVED = 0x0b, S_TICK_END = 0x0d,
       S_CONFIG_ACK = 0x10, S_WINDOW_CLICK = 0x12, S_CLOSE_WINDOW = 0x13, S_COOKIE_RESP = 0x15, S_KEEPALIVE = 0x1c,
       S_POSITION = 0x1e, S_POSITION_LOOK = 0x1f, S_PLAYER_LOADED = 0x2c, S_PONG = 0x2d, S_PACK_RESP = 0x31,
       S_HELD_SLOT = 0x35, S_USE_ITEM = 0x43 };
}  // namespace P

static Writer pkt(int id) {
  Writer w;
  w.varint(id);
  return w;
}

static std::string lowerAscii(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    // fold Polish letters to ASCII so "Podejmij prace" matches "Podejmij pracę"
    if (c == 0xC4 || c == 0xC5 || c == 0xC3) {
      if (i + 1 < s.size()) {
        unsigned char d = (unsigned char)s[i + 1];
        const char* map = nullptr;
        if (c == 0xC4) { if (d == 0x85 || d == 0x84) map = "a"; else if (d == 0x87 || d == 0x86) map = "c"; else if (d == 0x99 || d == 0x98) map = "e"; }
        if (c == 0xC5) { if (d == 0x82 || d == 0x81) map = "l"; else if (d == 0x84 || d == 0x83) map = "n"; else if (d == 0x9b || d == 0x9a) map = "s"; else if (d == 0xba || d == 0xb9 || d == 0xbc || d == 0xbb) map = "z"; }
        if (c == 0xC3) { if (d == 0xb3 || d == 0x93) map = "o"; }
        if (map) { o += map; i++; continue; }
      }
    }
    o += (char)tolower(c);
  }
  return o;
}

const char* Bot::stepName() const {
  switch (step) {
    case Step::Offline: return "Offline";
    case Step::Connecting: return "Laczenie";
    case Step::Login: return "Logowanie";
    case Step::Config: return "Konfiguracja";
    case Step::WaitJoin: return "Wchodzenie";
    case Step::JoinDelay: return "Czekam";
    case Step::WaitSelector: return "Menu serwerow";
    case Step::WaitSwitch: return "Zmiana serwera";
    case Step::SwitchDelay: return "Czekam";
    case Step::WaitJobs: return "Oferty pracy";
    case Step::UserPick: return "WYBIERZ PRACE";
    case Step::WaitConfirm: return "Potwierdzenie";
    case Step::ConfirmPick: return "WYBIERZ";
    case Step::RetryWait: return "Ponawiam";
    case Step::Done: return "Gotowe";
  }
  return "?";
}

void Bot::addLog(const std::string& s) {
  if (s.empty()) return;
  // split multi-line messages
  size_t st = 0;
  while (st <= s.size()) {
    size_t e = s.find('\n', st);
    if (e == std::string::npos) e = s.size();
    std::string line = s.substr(st, e - st);
    if (!line.empty()) log.push_back(line);
    st = e + 1;
  }
  while (log.size() > 40) log.pop_front();
  logVersion++;
}

void Bot::setStep(Step s, uint32_t timeoutMs) {
  step = s;
  stepAt_ = nowMs();
  deadline_ = timeoutMs ? stepAt_ + timeoutMs : 0;
}

bool Bot::start() {
  kickReason.clear();
  win = WindowView();
  win.version = 1;
  spawned_ = loadedSent_ = false;
  pendingClick_ = -1;
  retries_ = 0;
  joinCount_ = joinCountAtClick_ = 0;
  openCount_ = 0;
  loginAt_ = 0;
  loginSent_ = false;
  std::string host = cfg.host;
  uint16_t port = cfg.port;
  if (port == 0) {
    std::string th;
    uint16_t tp;
    if (resolveMinecraftSrv(cfg.dnsServer, cfg.host, th, tp)) {
      host = th;
      port = tp;
      addLog("SRV: " + th + ":" + std::to_string(tp));
    } else {
      port = 25565;
    }
  }
  setStep(Step::Connecting);
  status = "Lacze z " + host + ":" + std::to_string(port);
  std::string err;
  if (!conn_.connectTo(host, port, err)) {
    status = err;
    addLog(err);
    setStep(Step::Offline);
    return false;
  }
  phase_ = Phase::Handshake;
  conn_.want = [this](int id, size_t) { return wantPacket(id); };
  Writer hs = pkt(0x00);
  hs.varint(MC_PROTOCOL);
  hs.str(cfg.host);
  hs.i16((int16_t)port);
  hs.varint(2);  // login
  conn_.send(hs);
  Writer ls = pkt(L::S_START);
  ls.str(cfg.username);
  ls.bytes(cfg.uuid, 16);
  conn_.send(ls);
  phase_ = Phase::Login;
  setStep(Step::Login);
  status = "Logowanie...";
  lastRx_ = nowMs();
  return true;
}

void Bot::stop(const std::string& why) {
  if (!trace_.empty()) addLog("[" + std::to_string((int)phase_) + "] " + trace_);
  trace_.clear();
  addLog("pominiete paczki: " + std::to_string(conn_.skippedPackets));
  conn_.close();
  if (!why.empty()) {
    kickReason = why;
    addLog("Rozlaczono: " + why);
  }
  status = why.empty() ? "Rozlaczono" : why;
  setStep(Step::Offline);
  win.id = -1;
  win.version++;
}

void Bot::loop() {
  if (!conn_.isOpen()) {
    if (step != Step::Offline) stop(conn_.lastError().empty() ? "Polaczenie zerwane" : conn_.lastError());
    return;
  }
  for (int i = 0; i < 64; i++) {  // handle a burst of packets
    const uint8_t* pdata = nullptr;
    size_t plen = 0;
    int r = conn_.poll(pdata, plen, i == 0 ? 5 : 0);
    if (r < 0) {
      stop(conn_.lastError());
      return;
    }
    if (conn_.bigSkippedId >= 0) {
      addLog("Duza paczka id " + std::to_string(conn_.bigSkippedId) + " (" + std::to_string(conn_.bigSkippedLen / 1024) +
             " KB) - czytam tylko poczatek");
      conn_.bigSkippedId = -1;
    }
    if (r == 0) break;
    lastRx_ = nowMs();
    Reader rd(pdata, plen);
    int id = rd.varint();
    if (rd.err) continue;
    if (onPacket) onPacket((int)phase_, id, plen);
    // debug trace of the first packets of each phase (shown on screen)
    if (phase_ != Phase::Play || traceCount_ < 40) {
      char b[12];
      snprintf(b, sizeof(b), "%x ", id);
      trace_ += b;
      traceCount_++;
      if (trace_.size() > 36) {
        addLog(std::string(phase_ == Phase::Config ? "[C] " : phase_ == Phase::Play ? "[P] " : "[L] ") + trace_);
        trace_.clear();
      }
    }
    handle(id, rd);
    if (!conn_.isOpen()) {
      if (step != Step::Offline) stop(kickReason.empty() ? "Rozlaczono" : kickReason);
      return;
    }
  }
  uint32_t now = nowMs();
  if (now - lastRx_ > 35000) {
    stop("Timeout (brak danych z serwera)");
    return;
  }
  if (phase_ == Phase::Play && spawned_) {
    if (now - lastTick_ >= 50) {
      lastTick_ = now;
      Writer w = pkt(P::S_TICK_END);
      conn_.send(w);
    }
    if (now - lastMove_ >= 1000) {
      lastMove_ = now;
      Writer w = pkt(P::S_POSITION);
      w.f64(x_);
      w.f64(y_);
      w.f64(z_);
      w.u8(1);  // on ground
      conn_.send(w);
    }
  }
  if (loginAt_ && (int32_t)(now - loginAt_) >= 0) {
    loginAt_ = 0;
    sendCommand("login " + cfg.loginPassword, true);
  }
  if (pendingClick_ >= 0 && (int32_t)(now - clickAt_) >= 0) {
    int s = pendingClick_;
    pendingClick_ = -1;
    autoPick_ = false;
    clickSlot(s);
  }
  scriptTick(now);
}

void Bot::handle(int id, Reader& r) {
  switch (phase_) {
    case Phase::Login: handleLogin(id, r); break;
    case Phase::Config: handleConfig(id, r); break;
    case Phase::Play: handlePlay(id, r); break;
    default: break;
  }
}

bool Bot::wantPacket(int id) const {
  switch (phase_) {
    case Phase::Config:
      return id != 0x07 && id != 0x0d;  // registry data and tags are huge and not needed
    case Phase::Play:
      switch (id) {
        case P::C_KEEPALIVE: case P::C_PING: case P::C_LOGIN: case P::C_RESPAWN: case P::C_POSITION:
        case P::C_CHUNK_BATCH_FINISHED: case P::C_HELD_SLOT: case P::C_OPEN_WINDOW: case P::C_WINDOW_ITEMS:
        case P::C_SET_SLOT: case P::C_CLOSE_WINDOW: case P::C_KICK: case P::C_SYSTEM_CHAT: case P::C_START_CONFIG:
        case P::C_ADD_PACK: case P::C_COOKIE_REQ: case P::C_TRANSFER:
          return true;
        default:
          return false;
      }
    default:
      return true;
  }
}

// --------------------------------------------------------------------------- LOGIN
void Bot::handleLogin(int id, Reader& r) {
  switch (id) {
    case L::C_DISCONNECT: {
      std::string reason = jsonTextToPlain(r.str());
      kickReason = reason;
      stop(reason);
      break;
    }
    case L::C_ENCRYPTION: {
      std::string serverId = r.str();
      int32_t pkLen = r.varint();
      if (pkLen <= 0 || !r.need((size_t)pkLen)) { stop("Zly pakiet szyfrowania"); return; }
      std::vector<uint8_t> pubKey(r.cur(), r.cur() + pkLen);
      r.pos += pkLen;
      int32_t vtLen = r.varint();
      if (vtLen < 0 || !r.need((size_t)vtLen)) { stop("Zly pakiet szyfrowania"); return; }
      std::vector<uint8_t> verify(r.cur(), r.cur() + vtLen);
      r.pos += vtLen;
      bool shouldAuth = r.boolean();
      uint8_t secret[16];
      cryptoRandom(secret, 16);
      if (shouldAuth) {
        if (!cfg.online || !sessionJoin) { stop("Serwer wymaga konta premium"); return; }
        status = "Autoryzacja w Mojang...";
        std::string hash = minecraftServerHash(serverId, secret, 16, pubKey.data(), pubKey.size());
        std::string err;
        if (!sessionJoin(hash, err)) { stop("Sesja: " + err); return; }
        lastRx_ = nowMs();
      }
      std::vector<uint8_t> encSecret, encVerify;
      if (!rsaEncryptPkcs1(pubKey.data(), pubKey.size(), secret, 16, encSecret) ||
          !rsaEncryptPkcs1(pubKey.data(), pubKey.size(), verify.data(), verify.size(), encVerify)) {
        stop("Blad RSA");
        return;
      }
      Writer w = pkt(L::S_ENCRYPTION);
      w.varint((int32_t)encSecret.size());
      w.bytes(encSecret.data(), encSecret.size());
      w.varint((int32_t)encVerify.size());
      w.bytes(encVerify.data(), encVerify.size());
      conn_.send(w);
      conn_.enableEncryption(secret);
      status = "Szyfrowanie OK";
      break;
    }
    case L::C_COMPRESS:
      conn_.setCompression(r.varint());
      break;
    case L::C_PLUGIN_REQ: {
      int32_t msgId = r.varint();
      Writer w = pkt(L::S_PLUGIN_RESP);
      w.varint(msgId);
      w.boolean(false);  // not understood
      conn_.send(w);
      break;
    }
    case L::C_COOKIE_REQ: {
      std::string key = r.str();
      Writer w = pkt(L::S_COOKIE_RESP);
      w.str(key);
      w.boolean(false);
      conn_.send(w);
      break;
    }
    case L::C_SUCCESS: {
      r.skip(16);
      std::string name = r.str();
      addLog("Zalogowano jako " + name);
      Writer w = pkt(L::S_ACK);
      conn_.send(w);
      phase_ = Phase::Config;
      setStep(Step::Config);
      status = "Konfiguracja...";
      sendBrand(C::S_CUSTOM_PAYLOAD);
      sendClientInfo(C::S_SETTINGS);
      break;
    }
  }
}

void Bot::sendBrand(int packetId) {
  Writer w = pkt(packetId);
  w.str("minecraft:brand");
  w.str("vanilla");
  conn_.send(w);
}

void Bot::sendClientInfo(int packetId) {
  Writer w = pkt(packetId);
  w.str("pl_pl");
  w.u8(2);        // view distance (small = less data)
  w.varint(0);    // chat: full
  w.boolean(true);
  w.u8(0x7f);     // skin parts
  w.varint(1);    // right hand
  w.boolean(false);
  w.boolean(true);
  w.varint(2);    // particles minimal
  conn_.send(w);
}

// --------------------------------------------------------------------------- CONFIG
void Bot::handleConfig(int id, Reader& r) {
  switch (id) {
    case C::C_COOKIE_REQ: {
      std::string key = r.str();
      Writer w = pkt(C::S_COOKIE_RESP);
      w.str(key);
      w.boolean(false);
      conn_.send(w);
      break;
    }
    case C::C_DISCONNECT: {
      std::string reason = nbtReadText(r);
      kickReason = reason;
      stop(reason);
      break;
    }
    case C::C_FINISH: {
      addLog("[C] " + trace_ + "| koniec konfig.");
      trace_.clear();
      traceCount_ = 0;
      Writer w = pkt(C::S_FINISH);
      conn_.send(w);
      phase_ = Phase::Play;
      if (step == Step::Config) setStep(Step::WaitJoin, 30000);
      status = "Wchodze na serwer...";
      break;
    }
    case C::C_KEEPALIVE: {
      int64_t v = r.i64();
      Writer w = pkt(C::S_KEEPALIVE);
      w.i64(v);
      conn_.send(w);
      break;
    }
    case C::C_PING: {
      int32_t v = r.i32();
      Writer w = pkt(C::S_PONG);
      w.i32(v);
      conn_.send(w);
      break;
    }
    case C::C_ADD_PACK: {
      uint8_t uuid[16];
      if (!r.need(16)) break;
      memcpy(uuid, r.cur(), 16);
      int results[] = {3, 4, 0};  // accepted, downloaded, loaded
      for (int res : results) {
        Writer w = pkt(C::S_PACK_RESP);
        w.bytes(uuid, 16);
        w.varint(res);
        conn_.send(w);
      }
      break;
    }
    case C::C_KNOWN_PACKS: {
      // Echo the server's list: "we know these packs".
      Writer w = pkt(C::S_KNOWN_PACKS);
      int32_t n = r.varint();
      std::vector<std::string> v;
      for (int32_t i = 0; i < n && !r.err && i < 64; i++) {
        v.push_back(r.str());
        v.push_back(r.str());
        v.push_back(r.str());
      }
      w.varint((int32_t)(v.size() / 3));
      for (auto& s : v) w.str(s);
      conn_.send(w);
      break;
    }
    case C::C_CODE_OF_CONDUCT: {
      Writer w = pkt(C::S_ACCEPT_COC);
      conn_.send(w);
      break;
    }
    case C::C_TRANSFER:
      addLog("Serwer chce przeniesienia (transfer) - nieobslugiwane");
      break;
    case 0x12:  // show_dialog
      addLog("Serwer pokazal okno dialogowe (konfig)");
      break;
    default:
      break;  // registry data, tags, feature flags... not needed
  }
}

// --------------------------------------------------------------------------- PLAY
void Bot::handlePlay(int id, Reader& r) {
  switch (id) {
    case P::C_KEEPALIVE: {
      int64_t v = r.i64();
      Writer w = pkt(P::S_KEEPALIVE);
      w.i64(v);
      conn_.send(w);
      break;
    }
    case P::C_PING: {
      int32_t v = r.i32();
      Writer w = pkt(P::S_PONG);
      w.i32(v);
      conn_.send(w);
      break;
    }
    case P::C_LOGIN:
      joinCount_++;
      spawned_ = false;
      loadedSent_ = false;
      win.id = -1;
      win.version++;
      addLog(joinCount_ == 1 ? "Wszedlem na serwer" : "Zmiana serwera");
      if (step == Step::WaitJoin) setStep(Step::WaitJoin, 30000);
      break;
    case P::C_RESPAWN:
      loadedSent_ = false;
      break;
    case P::C_POSITION: {
      int32_t tid = r.varint();
      double x = r.f64(), y = r.f64(), z = r.f64();
      r.f64(); r.f64(); r.f64();
      float yaw = r.f32(), pitch = r.f32();
      uint32_t flags = (uint32_t)r.i32();
      if (r.err) break;
      x_ = (flags & 0x01) ? x_ + x : x;
      y_ = (flags & 0x02) ? y_ + y : y;
      z_ = (flags & 0x04) ? z_ + z : z;
      yaw_ = (flags & 0x08) ? yaw_ + yaw : yaw;
      pitch_ = (flags & 0x10) ? pitch_ + pitch : pitch;
      Writer c = pkt(P::S_TELEPORT_CONFIRM);
      c.varint(tid);
      conn_.send(c);
      Writer m = pkt(P::S_POSITION_LOOK);
      m.f64(x_);
      m.f64(y_);
      m.f64(z_);
      m.f32(yaw_);
      m.f32(pitch_);
      m.u8(0);
      conn_.send(m);
      if (!loadedSent_) {
        Writer l = pkt(P::S_PLAYER_LOADED);
        conn_.send(l);
        loadedSent_ = true;
      }
      if (!spawned_) {
        spawned_ = true;
        lastMove_ = nowMs();
        if (!cfg.loginPassword.empty() && !loginSent_) {
          loginAt_ = nowMs() + 1500;  // like a player: a moment after spawning
          loginSent_ = true;
        }
        if (step == Step::WaitJoin) {
          status = "Na serwerze";
          if (cfg.scriptEnabled) setStep(Step::JoinDelay);
          else setStep(Step::Done);
        }
      }
      break;
    }
    case P::C_CHUNK_BATCH_FINISHED: {
      Writer w = pkt(P::S_CHUNK_BATCH_RECEIVED);
      w.f32(5.0f);
      conn_.send(w);
      break;
    }
    case P::C_HELD_SLOT:
      heldSlot_ = r.varint();
      break;
    case P::C_OPEN_WINDOW: {
      win = WindowView();
      win.id = r.varint();
      win.type = r.varint();
      win.title = nbtReadText(r);
      win.rows = (win.type >= 0 && win.type <= 5) ? win.type + 1 : 0;
      win.ready = false;
      win.version = ++openCount_ * 1000;
      addLog("[Okno] " + win.title);
      break;
    }
    case P::C_WINDOW_ITEMS: {
      int wid = r.varint();
      if (wid != win.id || wid == 0) break;
      win.stateId = r.varint();
      int32_t n = r.varint();
      if (n < 0 || n > 200) break;
      win.items.assign((size_t)n, Item());
      for (int32_t i = 0; i < n; i++) {
        if (!readSlot(r, win.items[(size_t)i])) {
          for (int32_t j = i; j < n; j++) win.items[(size_t)j].id = -2;
          break;
        }
      }
      win.containerSlots = n > 36 ? n - 36 : n;
      bool first = !win.ready;
      win.ready = true;
      win.version++;
      if (first) onWindowReady();
      break;
    }
    case P::C_SET_SLOT: {
      int wid = r.varint();
      int sid = r.varint();
      int slot = r.i16();
      if (wid != win.id || wid == 0 || slot < 0 || slot >= (int)win.items.size()) break;
      win.stateId = sid;
      Item it;
      if (readSlot(r, it)) win.items[(size_t)slot] = it;
      win.version++;
      break;
    }
    case P::C_CLOSE_WINDOW: {
      int wid = r.varint();
      if (wid == win.id) {
        win.id = -1;
        win.version++;
      }
      break;
    }
    case P::C_KICK: {
      std::string reason = nbtReadText(r);
      kickReason = reason;
      stop(reason);
      break;
    }
    case P::C_SYSTEM_CHAT: {
      std::string msg = nbtReadText(r);
      bool actionBar = r.boolean();
      if (!actionBar) addLog(msg);
      // Server answered "Oferty Pracy" in chat but the GUI may not follow - if no window in 2.5 s, retry
      if (step == Step::WaitJobs && lowerAscii(msg).find("oferty pracy") != std::string::npos) {
        uint32_t soon = nowMs() + 2500;
        if (!deadline_ || (int32_t)(deadline_ - soon) > 0) deadline_ = soon;
      }
      break;
    }
    case P::C_START_CONFIG: {
      Writer w = pkt(P::S_CONFIG_ACK);
      conn_.send(w);
      phase_ = Phase::Config;
      spawned_ = false;
      sendBrand(C::S_CUSTOM_PAYLOAD);
      sendClientInfo(C::S_SETTINGS);
      break;
    }
    case P::C_ADD_PACK: {
      uint8_t uuid[16];
      if (!r.need(16)) break;
      memcpy(uuid, r.cur(), 16);
      int results[] = {3, 4, 0};
      for (int res : results) {
        Writer w = pkt(P::S_PACK_RESP);
        w.bytes(uuid, 16);
        w.varint(res);
        conn_.send(w);
      }
      break;
    }
    case P::C_COOKIE_REQ: {
      std::string key = r.str();
      Writer w = pkt(P::S_COOKIE_RESP);
      w.str(key);
      w.boolean(false);
      conn_.send(w);
      break;
    }
    case P::C_TRANSFER:
      addLog("Serwer chce przeniesienia (transfer) - nieobslugiwane");
      break;
    default:
      break;
  }
}

// --------------------------------------------------------------------------- ACTIONS
void Bot::clickSlot(int slot) {
  if (win.id <= 0 || !win.ready) return;
  Writer w = pkt(P::S_WINDOW_CLICK);
  w.varint(win.id);
  w.varint(win.stateId);
  w.i16((int16_t)slot);
  w.u8(0);        // left button
  w.varint(0);    // mode: pickup (normal click)
  w.varint(0);    // no changed slots (server will resync)
  w.boolean(false);  // empty cursor
  conn_.send(w);
  clickedOpenCount_ = openCount_;
  addLog("Klik slot " + std::to_string(slot + 1) + ": " + itemDisplayName(win.items.size() > (size_t)slot ? win.items[(size_t)slot] : Item()));
}

void Bot::userClick(int slot) {
  if (win.id <= 0 || !win.ready) return;
  clickSlot(slot);
  if (step == Step::UserPick) setStep(Step::WaitConfirm, 10000);
  else if (step == Step::ConfirmPick) { setStep(Step::Done); jobTaken = true; status = "Gotowe!"; }
}

void Bot::userCloseWindow() {
  if (win.id <= 0) return;
  Writer w = pkt(P::S_CLOSE_WINDOW);
  w.varint(win.id);
  conn_.send(w);
  win.id = -1;
  win.version++;
  if (step == Step::UserPick || step == Step::ConfirmPick) setStep(Step::Done);
}

void Bot::sendCommand(std::string cmd, bool secret) {
  if (phase_ != Phase::Play) return;
  while (!cmd.empty() && cmd[0] == '/') cmd.erase(0, 1);
  if (cmd.empty()) return;
  Writer w = pkt(P::S_CHAT_COMMAND);
  w.str(cmd);
  conn_.send(w);
  addLog(secret ? std::string("> /login ****") : "> /" + cmd);
}

int Bot::findFreeJob() const {
  auto isFree = [this](int i) {
    if (i < 0 || i >= win.containerSlots || i >= (int)win.items.size()) return false;
    const Item& it = win.items[(size_t)i];
    if (it.empty() || it.id < 0) return false;
    std::string n = itemRegistryName(it.id);
    size_t st = 0;
    while (st <= cfg.freeItems.size()) {
      size_t e = cfg.freeItems.find(',', st);
      if (e == std::string::npos) e = cfg.freeItems.size();
      std::string w = cfg.freeItems.substr(st, e - st);
      while (!w.empty() && w[0] == ' ') w.erase(0, 1);
      while (!w.empty() && w.back() == ' ') w.pop_back();
      if (!w.empty() && n == w) return true;
      st = e + 1;
    }
    return false;
  };
  if (isFree(cfg.preferredJob - 1)) return cfg.preferredJob - 1;
  for (int i = 0; i < win.containerSlots; i++)
    if (isFree(i)) return i;
  return -1;
}

void Bot::retryJobs(uint32_t delayMs, const std::string& why) {
  retryAt_ = nowMs() + delayMs;
  setStep(Step::RetryWait);
  status = why + " - ponawiam za " + std::to_string(delayMs / 1000) + " s";
  addLog(status);
}

void Bot::cancelAutoPick() {
  if (!autoPick_) return;
  autoPick_ = false;
  pendingClick_ = -1;
  setStep(Step::UserPick);
  status = "Wybierz prace strzalkami + Enter";
}

void Bot::restartScript() {
  if (phase_ != Phase::Play || !spawned_) return;
  retries_ = 0;
  setStep(Step::JoinDelay);
}

void Bot::onWindowReady() {
  uint32_t now = nowMs();
  switch (step) {
    case Step::WaitSelector: {
      int s = cfg.selectorSlot - 1;
      if (s >= 0 && s < win.containerSlots) {
        pendingClick_ = s;
        clickAt_ = now + 800;
        joinCountAtClick_ = joinCount_;
        setStep(Step::WaitSwitch, 20000);
        status = "Wybieram serwer...";
      }
      break;
    }
    case Step::WaitJobs: {
      if (!cfg.autoJob) {
        setStep(Step::UserPick);
        status = "Wybierz prace strzalkami + Enter";
        break;
      }
      int a = findFreeJob();
      if (a < 0) {
        userCloseWindow();
        retryJobs(30000, "Brak wolnych (zielonych) prac");
        break;
      }
      pendingClick_ = a;
      clickAt_ = now + 600;
      autoPick_ = true;
      jobAttempts_++;
      setStep(Step::WaitConfirm, 8000);
      status = "Biore prace ze slotu " + std::to_string(a + 1);
      addLog(status);
      break;
    }
    case Step::WaitConfirm: {
      if (openCount_ <= clickedOpenCount_) break;  // just a refresh of the old window
      std::string want = lowerAscii(cfg.confirmText);
      int found = -1;
      for (int i = 0; i < win.containerSlots && i < (int)win.items.size(); i++) {
        if (!want.empty() && lowerAscii(itemDisplayName(win.items[(size_t)i])).find(want) != std::string::npos) {
          found = i;
          break;
        }
      }
      bool looksLikeConfirm = lowerAscii(win.title).find("potwierdz") != std::string::npos;
      if (found < 0 && !looksLikeConfirm && findFreeJob() >= 0) {
        // we got the job list again instead of the confirmation -> the job was taken, try another one
        addLog("Praca zajeta - probuje inna");
        setStep(Step::WaitJobs);
        onWindowReady();
        break;
      }
      if (found < 0 && looksLikeConfirm) {
        int s = cfg.confirmSlot - 1;
        if (s >= 0 && s < win.containerSlots && s < (int)win.items.size() && !win.items[(size_t)s].empty()) found = s;
      }
      if (found >= 0) {
        pendingClick_ = found;
        clickAt_ = now + 700;
        setStep(Step::Done);
        jobTaken = true;
        jobAttempts_ = 0;
        status = "Podejmuje prace - gotowe!";
      } else {
        setStep(Step::ConfirmPick);
        status = "Nie znalazlem przycisku - wybierz sam";
      }
      break;
    }
    default:
      break;
  }
}

void Bot::scriptTick(uint32_t now) {
  bool timedOut = deadline_ && (int32_t)(now - deadline_) >= 0;
  switch (step) {
    case Step::WaitJoin:
      if (timedOut) stop("Nie udalo sie wejsc na serwer");
      break;
    case Step::JoinDelay:
      if (now - stepAt_ >= cfg.joinDelayMs) {
        int hs = cfg.hotbarSlot - 1;
        if (hs < 0 || hs > 8) hs = 0;
        Writer h = pkt(P::S_HELD_SLOT);
        h.i16((int16_t)hs);
        conn_.send(h);
        heldSlot_ = hs;
        Writer u = pkt(P::S_USE_ITEM);
        u.varint(0);  // main hand
        u.varint(++seq_);
        u.f32(yaw_);
        u.f32(pitch_);
        conn_.send(u);
        addLog("Uzywam przedmiotu ze slotu " + std::to_string(hs + 1));
        openCountAtStep_ = openCount_;
        setStep(Step::WaitSelector, 8000);
        status = "Otwieram menu...";
      }
      break;
    case Step::WaitSelector:
      if (timedOut) {
        if (++retries_ <= 3) {
          setStep(Step::JoinDelay);
          stepAt_ = now - cfg.joinDelayMs + 1000;
        } else {
          status = "Menu sie nie otworzylo";
          setStep(Step::Done);
        }
      }
      break;
    case Step::WaitSwitch:
      if (joinCount_ > joinCountAtClick_ && spawned_) {
        setStep(Step::SwitchDelay);
        status = "Przeniesiono, czekam...";
      } else if (timedOut) {
        setStep(Step::SwitchDelay);  // maybe it was the same server
      }
      break;
    case Step::SwitchDelay:
      if (now - stepAt_ >= cfg.switchDelayMs) {
        retries_ = 0;
        openCountAtStep_ = openCount_;
        sendCommand(cfg.command);
        setStep(Step::WaitJobs, 10000);
        status = "Otwieram oferty pracy...";
      }
      break;
    case Step::WaitJobs:
      if (timedOut) {
        if (++retries_ <= 5) {  // the GUI sometimes doesn't open - just try again soon
          sendCommand(cfg.command);
          setStep(Step::WaitJobs, 8000);
        } else {
          retryJobs(30000, "Nie otworzyly sie oferty");
        }
      }
      break;
    case Step::WaitConfirm:
      if (timedOut) {
        if (win.id > 0) userCloseWindow();
        if (jobAttempts_ < 5) {
          retryJobs(1500, "Brak potwierdzenia (ktos byl szybszy?)");
        } else {
          jobAttempts_ = 0;
          retryJobs(30000, "Nie udalo sie wziac pracy");
        }
      }
      break;
    case Step::RetryWait:
      if ((int32_t)(now - retryAt_) >= 0) {
        retries_ = 0;
        sendCommand(cfg.command);
        setStep(Step::WaitJobs, 10000);
        status = "Otwieram oferty pracy...";
      }
      break;
    default:
      break;
  }
}
