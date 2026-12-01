#include "Drive.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <SDCardManager.h>

#include <vector>

#include "Net.h"
#include "Storage.h"
#include "xcore/Util.h"

#if __has_include("OAuthDefaults.h")
#include "OAuthDefaults.h"
#endif

namespace drive {

namespace {

constexpr const char* kDeviceCodeUrl = "https://oauth2.googleapis.com/device/code";
constexpr const char* kTokenUrl = "https://oauth2.googleapis.com/token";
// drive.file: the app can only see and change files it created itself. It is
// also the only Drive scope Google allows for the device flow.
constexpr const char* kScope = "https://www.googleapis.com/auth/drive.file";
constexpr const char* kFilesUrl = "https://www.googleapis.com/drive/v3/files";
constexpr const char* kUploadUrl = "https://www.googleapis.com/upload/drive/v3/files";
constexpr const char* kFolderName = "XType";
constexpr const char* kFolderMime = "application/vnd.google-apps.folder";
constexpr const char* kNoteMime = "application/rtf";
constexpr const char* kNoteFormat = "rtf";  // what the files recorded in the manifest hold
constexpr const char* kForm = "application/x-www-form-urlencoded";
constexpr const char* kJson = "application/json; charset=UTF-8";
constexpr int kMaxPollNetworkErrors = 5;

struct Config {
  String clientId;
  String clientSecret;
};

struct Session {
  Config cfg;
  String accessToken;
  Ui* ui = nullptr;
};

#ifndef XTYPE_DEFAULT_GOOGLE_CLIENT_ID
#define XTYPE_DEFAULT_GOOGLE_CLIENT_ID ""
#endif
#ifndef XTYPE_DEFAULT_GOOGLE_CLIENT_SECRET
#define XTYPE_DEFAULT_GOOGLE_CLIENT_SECRET ""
#endif

#if __has_include("OAuthDefaults.h")
String decodeDefault(const uint8_t* enc, size_t len) {
  String out;
  out.reserve(len);
  for (size_t i = 0; i < len; ++i) {
    const uint8_t mask = static_cast<uint8_t>(
        drive_defaults::kMaskBase + i * drive_defaults::kMaskStep);
    out += static_cast<char>(enc[i] ^ mask);
  }
  return out;
}
#endif

bool loadConfig(Config& cfg) {
  FsFile f = SdMan.open(storage::kConfigPath, O_RDONLY);
  if (f) {
    JsonDocument doc;
    const DeserializationError err = deserializeJson(doc, f);
    f.close();
    if (!err) {
      cfg.clientId = doc["google_client_id"] | "";
      cfg.clientSecret = doc["google_client_secret"] | "";
      cfg.clientId.trim();
      cfg.clientSecret.trim();
    }
  }
  if (cfg.clientId.length() == 0 || cfg.clientSecret.length() == 0) {
    cfg.clientId = XTYPE_DEFAULT_GOOGLE_CLIENT_ID;
    cfg.clientSecret = XTYPE_DEFAULT_GOOGLE_CLIENT_SECRET;
    cfg.clientId.trim();
    cfg.clientSecret.trim();
  }
#if __has_include("OAuthDefaults.h")
  if (cfg.clientId.length() == 0 || cfg.clientSecret.length() == 0) {
    if (drive_defaults::kClientIdLen > 0 && drive_defaults::kClientSecretLen > 0) {
      cfg.clientId = decodeDefault(drive_defaults::kClientIdEnc, drive_defaults::kClientIdLen);
      cfg.clientSecret =
          decodeDefault(drive_defaults::kClientSecretEnc, drive_defaults::kClientSecretLen);
      cfg.clientId.trim();
      cfg.clientSecret.trim();
    }
  }
#endif
  return cfg.clientId.length() > 0 && cfg.clientSecret.length() > 0;
}

String enc(const String& v) { return String(xcore::urlEncode(std::string(v.c_str())).c_str()); }

std::string describe(const net::Response& r) {
  char buf[96];
  if (r.status < 0) {
    snprintf(buf, sizeof(buf), "Network error (%d). Check the Wi-Fi connection and try again.", r.status);
    return buf;
  }
  // Prefer Google's own error text when the body carries one.
  JsonDocument doc;
  if (!deserializeJson(doc, r.body)) {
    const char* msg = doc["error"]["message"] | static_cast<const char*>(nullptr);
    if (!msg) msg = doc["error_description"] | static_cast<const char*>(nullptr);
    if (!msg && doc["error"].is<const char*>()) msg = doc["error"].as<const char*>();
    if (msg) {
      std::string s = "Google said: ";
      s += msg;
      if (s.size() > 200) s.resize(200);
      return s;
    }
  }
  snprintf(buf, sizeof(buf), "Google returned HTTP %d.", r.status);
  return buf;
}

// Waits `ms`, polling for cancel. Returns false if cancelled.
bool waitMs(Session& s, uint32_t ms) {
  const uint32_t start = millis();
  while (millis() - start < ms) {
    if (s.ui->cancelled()) return false;
    delay(50);
  }
  return true;
}

// --- OAuth ---------------------------------------------------------------------

// Device flow: show a code, wait for the user to approve it on another device.
bool deviceSignIn(Session& s, std::string& err) {
  s.ui->status("Contacting Google...");
  const String body = "client_id=" + enc(s.cfg.clientId) + "&scope=" + enc(kScope);
  const net::Response r = net::request("POST", kDeviceCodeUrl, "", kForm, body);
  if (!r.ok()) {
    err = describe(r);
    return false;
  }
  JsonDocument doc;
  if (deserializeJson(doc, r.body)) {
    err = "Unexpected reply from Google.";
    return false;
  }
  const String deviceCode = doc["device_code"] | "";
  const String userCode = doc["user_code"] | "";
  const String url = doc["verification_url"] | "https://www.google.com/device";
  uint32_t intervalMs = (doc["interval"] | 5) * 1000u;
  const uint32_t expiresMs = (doc["expires_in"] | 1800) * 1000u;
  if (!deviceCode.length() || !userCode.length()) {
    err = "Unexpected reply from Google.";
    return false;
  }
  s.ui->showSignIn(url.c_str(), userCode.c_str());

  const String pollBody = "client_id=" + enc(s.cfg.clientId) + "&client_secret=" + enc(s.cfg.clientSecret) +
                          "&device_code=" + enc(deviceCode) +
                          "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code";
  const uint32_t start = millis();
  int networkErrors = 0;
  while (millis() - start < expiresMs) {
    if (!waitMs(s, intervalMs)) {
      err = "Sign-in cancelled.";
      return false;
    }
    const net::Response p = net::request("POST", kTokenUrl, "", kForm, pollBody);
    if (p.status < 0) {
      if (++networkErrors > kMaxPollNetworkErrors) {
        err = describe(p);
        return false;
      }
      continue;
    }
    networkErrors = 0;
    JsonDocument tok;
    if (deserializeJson(tok, p.body)) continue;
    const String access = tok["access_token"] | "";
    if (access.length()) {
      const String refresh = tok["refresh_token"] | "";
      if (!refresh.length()) {
        err = "Google did not return a refresh token.";
        return false;
      }
      storage::saveRefreshToken(refresh.c_str());
      s.accessToken = access;
      return true;
    }
    const String error = tok["error"] | "";
    if (error == "authorization_pending") continue;
    if (error == "slow_down") {
      intervalMs += 5000;
      continue;
    }
    if (error == "access_denied") {
      err = "Sign-in was declined on the phone.";
    } else if (error == "expired_token") {
      err = "The sign-in code expired. Run sync again for a new one.";
    } else {
      err = describe(p);
    }
    return false;
  }
  err = "The sign-in code expired. Run sync again for a new one.";
  return false;
}

enum class RefreshOutcome { Ok, NeedSignIn, Error };

RefreshOutcome refreshAccess(Session& s, std::string& err) {
  const std::string refresh = storage::loadRefreshToken();
  if (refresh.empty()) return RefreshOutcome::NeedSignIn;
  const String body = "client_id=" + enc(s.cfg.clientId) + "&client_secret=" + enc(s.cfg.clientSecret) +
                      "&refresh_token=" + enc(refresh.c_str()) + "&grant_type=refresh_token";
  const net::Response r = net::request("POST", kTokenUrl, "", kForm, body);
  JsonDocument doc;
  const bool parsed = !deserializeJson(doc, r.body);
  if (r.ok() && parsed) {
    s.accessToken = doc["access_token"] | "";
    if (s.accessToken.length()) return RefreshOutcome::Ok;
  }
  // invalid_grant: the token was revoked or has expired; sign in again.
  if (parsed && String(doc["error"] | "") == "invalid_grant") {
    storage::saveRefreshToken("");
    return RefreshOutcome::NeedSignIn;
  }
  err = describe(r);
  return RefreshOutcome::Error;
}

bool authorize(Session& s, std::string& err) {
  switch (refreshAccess(s, err)) {
    case RefreshOutcome::Ok:
      return true;
    case RefreshOutcome::Error:
      return false;
    case RefreshOutcome::NeedSignIn:
      break;
  }
  return deviceSignIn(s, err);
}

// --- Drive API -------------------------------------------------------------------

// API call that renews the access token once if Google rejects it.
net::Response api(Session& s, const char* method, const String& url, const char* contentType, const String& body) {
  net::Response r = net::request(method, url, s.accessToken, contentType, body);
  if (r.status == 401) {
    std::string err;
    if (refreshAccess(s, err) == RefreshOutcome::Ok) r = net::request(method, url, s.accessToken, contentType, body);
  }
  return r;
}

net::Response apiUpload(Session& s, const String& url, FsFile& file, size_t size) {
  net::Response r = net::upload("PATCH", url, s.accessToken, kNoteMime, file, size);
  if (r.status == 401) {
    std::string err;
    if (refreshAccess(s, err) == RefreshOutcome::Ok && file.seekSet(0)) {
      r = net::upload("PATCH", url, s.accessToken, kNoteMime, file, size);
    }
  }
  return r;
}

// Quotes a value for a Drive search query (q=) string literal.
String queryLiteral(const String& v) {
  String out = "'";
  for (size_t i = 0; i < v.length(); ++i) {
    const char c = v[i];
    if (c == '\'' || c == '\\') out += '\\';
    out += c;
  }
  out += "'";
  return out;
}

// Finds a file id by search query; "" if none. `ok` is false on an API error.
String findOne(Session& s, const String& query, bool& ok, std::string& err) {
  const String url = String(kFilesUrl) + "?spaces=drive&pageSize=1&fields=files(id)&q=" + enc(query);
  const net::Response r = api(s, "GET", url, nullptr, "");
  ok = r.ok();
  if (!ok) {
    err = describe(r);
    return "";
  }
  JsonDocument doc;
  if (deserializeJson(doc, r.body)) return "";
  return doc["files"][0]["id"] | "";
}

String createFile(Session& s, const String& name, const char* mime, const String& parent, std::string& err) {
  JsonDocument meta;
  meta["name"] = name;
  meta["mimeType"] = mime;
  if (parent.length()) meta["parents"][0] = parent;
  String body;
  serializeJson(meta, body);
  const net::Response r = api(s, "POST", String(kFilesUrl) + "?fields=id", kJson, body);
  if (!r.ok()) {
    err = describe(r);
    return "";
  }
  JsonDocument doc;
  if (deserializeJson(doc, r.body)) {
    err = "Unexpected reply from Google.";
    return "";
  }
  const String id = doc["id"] | "";
  if (!id.length()) err = "Unexpected reply from Google.";
  return id;
}

// Returns the id of a usable "XType" folder: the remembered one if it still
// exists, else one found by name, else a new one.
String ensureFolder(Session& s, const String& remembered, std::string& err) {
  if (remembered.length()) {
    const net::Response r = api(s, "GET", String(kFilesUrl) + "/" + enc(remembered) + "?fields=id,trashed", nullptr, "");
    if (r.ok()) {
      JsonDocument doc;
      if (!deserializeJson(doc, r.body) && !(doc["trashed"] | false)) return remembered;
    } else if (r.status != 404) {
      err = describe(r);
      return "";
    }
  }
  bool ok = false;
  const String query = "name = " + queryLiteral(kFolderName) + " and mimeType = " + queryLiteral(kFolderMime) +
                       " and trashed = false";
  const String found = findOne(s, query, ok, err);
  if (!ok) return "";
  if (found.length()) return found;
  return createFile(s, kFolderName, kFolderMime, "", err);
}

// Checksum, length and word count of a note file, in one pass.
bool fileChecksum(const std::string& path, uint32_t& crc, uint32_t& size, uint32_t& words) {
  FsFile f = SdMan.open(path.c_str(), O_RDONLY);
  if (!f) return false;
  char chunk[512];
  crc = 0;
  size = 0;
  for (;;) {
    const int n = f.read(chunk, sizeof(chunk));
    if (n < 0) {
      f.close();
      return false;
    }
    if (n == 0) break;
    crc = xcore::crc32Update(crc, chunk, static_cast<size_t>(n));
    size += static_cast<uint32_t>(n);
  }
  f.close();
  words = storage::countWordsInFile(path);
  return true;
}

bool saveManifest(JsonDocument& manifest) {
  const std::string tmp = std::string(storage::kSyncPath) + ".tmp";
  FsFile f = SdMan.open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
  if (!f) return false;
  bool ok = serializeJson(manifest, f) > 0;
  ok = ok && f.sync();
  ok = f.close() && ok;
  if (!ok) {
    SdMan.remove(tmp.c_str());
    return false;
  }
  return SdMan.replaceFile(tmp.c_str(), storage::kSyncPath);
}

void loadManifest(JsonDocument& manifest) {
  SdMan.recoverWrittenFile(storage::kSyncPath);
  FsFile f = SdMan.open(storage::kSyncPath, O_RDONLY);
  if (f) {
    if (deserializeJson(manifest, f)) manifest.clear();
    f.close();
  }
  if (!manifest["files"].is<JsonObject>()) manifest["files"].to<JsonObject>();
}

// Uploads one note. Returns true on success and records it in the manifest.
bool uploadNote(Session& s, JsonDocument& manifest, const String& folderId, const std::string& name, uint32_t crc,
                uint32_t size, std::string& err) {
  const String driveName = String(name.c_str()) + ".rtf";
  JsonObject files = manifest["files"].as<JsonObject>();
  String id = files[name.c_str()]["id"] | "";

  // The note was renamed on the device since it was last uploaded: give the
  // Drive file its new name, so the rename does not leave a second copy behind.
  if (id.length() && (files[name.c_str()]["rename"] | false)) {
    JsonDocument meta;
    meta["name"] = driveName;
    String body;
    serializeJson(meta, body);
    const net::Response r = api(s, "PATCH", String(kFilesUrl) + "/" + enc(id) + "?fields=id", kJson, body);
    if (r.status == 404) {
      id = "";  // gone from Drive: upload as a new file under the new name
    } else if (!r.ok()) {
      err = describe(r);
      return false;
    }
  }

  for (int attempt = 0; attempt < 2; ++attempt) {
    if (!id.length()) {
      // No record of this note: adopt a same-named file already in the folder
      // (e.g. after the SD card's sync record was lost) before creating one.
      bool ok = false;
      const String query = "name = " + queryLiteral(driveName) + " and " + queryLiteral(folderId) +
                           " in parents and trashed = false";
      id = findOne(s, query, ok, err);
      if (!ok) return false;
      if (!id.length()) id = createFile(s, driveName, kNoteMime, folderId, err);
      if (!id.length()) return false;
    }
    FsFile f = SdMan.open(storage::notePath(name).c_str(), O_RDONLY);
    if (!f) {
      err = "Could not read the note from the SD card.";
      return false;
    }
    const String url = String(kUploadUrl) + "/" + enc(id) + "?uploadType=media&fields=id";
    const net::Response r = apiUpload(s, url, f, size);
    f.close();
    if (r.ok()) {
      JsonObject entry = files[name.c_str()].to<JsonObject>();  // also clears a pending rename
      entry["id"] = id;
      entry["crc"] = crc;
      entry["size"] = size;
      return true;
    }
    if (r.status == 404 && attempt == 0) {
      id = "";  // deleted on Drive: make a new file
      continue;
    }
    err = describe(r);
    return false;
  }
  return false;
}

}  // namespace

void noteRenamed(const std::string& from, const std::string& to) {
  JsonDocument manifest;
  loadManifest(manifest);
  JsonObject files = manifest["files"].as<JsonObject>();
  JsonObject old = files[from.c_str()].as<JsonObject>();
  if (old.isNull()) return;  // never uploaded: nothing on Drive to rename
  files[to.c_str()].set(old);
  files[to.c_str()]["rename"] = true;
  files.remove(from.c_str());
  saveManifest(manifest);
}

bool configured() {
  Config cfg;
  return loadConfig(cfg);
}

bool signedIn() { return !storage::loadRefreshToken().empty(); }

void signOut() {
  storage::saveRefreshToken("");
  // The folder and file ids on record belong to the account being left. Without
  // them the next sync finds or makes the folder in whichever account signs in,
  // and uploads every note to it.
  JsonDocument manifest;
  loadManifest(manifest);
  manifest["files"].to<JsonObject>();
  manifest["folderId"] = "";
  saveManifest(manifest);
}

Result sync(Ui& ui) {
  Result res;
  Session s;
  s.ui = &ui;
  if (!loadConfig(s.cfg)) {
    res.message = "Google sign-in is not set up yet. Add your client ID and secret to /XType/config.json on the SD "
                  "card (see the setup guide).";
    return res;
  }

  std::string err;
  if (!authorize(s, err)) {
    res.message = err;
    return res;
  }
  if (ui.cancelled()) {
    res.message = "Sync cancelled.";
    return res;
  }

  ui.status("Checking the Drive folder...");
  JsonDocument manifest;
  loadManifest(manifest);
  const String folderId = ensureFolder(s, manifest["folderId"] | "", err);
  if (!folderId.length()) {
    res.message = err.empty() ? "Could not create the Drive folder." : err;
    return res;
  }
  if (String(manifest["format"] | "") != kNoteFormat) {
    // The records are of the Markdown files of earlier versions. Those stay in
    // Drive as they are; the notes go up again as new Rich Text files.
    manifest["files"].to<JsonObject>();
    manifest["format"] = kNoteFormat;
  }
  if (String(manifest["folderId"] | "") != folderId) {
    // A different folder means the recorded file ids belong to the old one.
    manifest["files"].to<JsonObject>();
    manifest["folderId"] = folderId;
  }

  const std::vector<std::string> notes = storage::listNotes();

  // Drop records of notes that no longer exist on the card.
  {
    JsonObject files = manifest["files"].as<JsonObject>();
    std::vector<std::string> stale;
    for (JsonPair kv : files) {
      const std::string key = kv.key().c_str();
      bool present = false;
      for (const auto& n : notes) present = present || n == key;
      if (!present) stale.push_back(key);
    }
    for (const auto& key : stale) files.remove(key.c_str());
  }

  // Work out what needs uploading first, so progress can say "3 of 7".
  struct Pending {
    std::string name;
    uint32_t crc;
    uint32_t size;
    uint32_t words;
  };
  std::vector<Pending> pending;
  // What to show in the menus afterwards: when each note's Drive copy was last
  // known to match the card, and how many words it had.
  std::vector<storage::SyncRecord> synced;
  for (const auto& name : notes) {
    uint32_t crc = 0;
    uint32_t size = 0;
    uint32_t words = 0;
    if (!fileChecksum(storage::notePath(name), crc, size, words)) {
      ++res.failed;
      continue;
    }
    JsonObject entry = manifest["files"][name.c_str()].as<JsonObject>();
    const bool same = !entry.isNull() && String(entry["id"] | "").length() > 0 && (entry["crc"] | 0u) == crc &&
                      (entry["size"] | 0u) == size && !(entry["rename"] | false);
    if (same) {
      ++res.unchanged;
      // Uploaded by a build that did not record the time: the copies match now.
      if (entry["at"].isNull()) entry["at"] = storage::now();
      synced.push_back({name, words, entry["at"] | 0u});
    } else {
      pending.push_back({name, crc, size, words});
    }
  }

  bool cancelled = false;
  for (size_t i = 0; i < pending.size(); ++i) {
    if (ui.cancelled()) {
      cancelled = true;
      break;
    }
    char line[160];
    snprintf(line, sizeof(line), "Uploading %u of %u: %s", static_cast<unsigned>(i + 1),
             static_cast<unsigned>(pending.size()), pending[i].name.c_str());
    ui.status(line);
    if (uploadNote(s, manifest, folderId, pending[i].name, pending[i].crc, pending[i].size, err)) {
      ++res.uploaded;
      const uint32_t at = storage::now();
      manifest["files"][pending[i].name.c_str()]["at"] = at;
      synced.push_back({pending[i].name, pending[i].words, at});
      // Record progress after every file so an interrupted sync resumes where it stopped.
      saveManifest(manifest);
    } else {
      ++res.failed;
    }
  }
  saveManifest(manifest);
  storage::recordSynced(synced);

  char summary[200];
  if (cancelled) {
    snprintf(summary, sizeof(summary), "Sync cancelled. %d uploaded before stopping.", res.uploaded);
  } else if (res.failed > 0) {
    snprintf(summary, sizeof(summary), "%d uploaded, %d already up to date, %d FAILED. %s", res.uploaded, res.unchanged,
             res.failed, err.c_str());
  } else if (res.uploaded == 0) {
    snprintf(summary, sizeof(summary), "Everything is already backed up (%d notes).", res.unchanged);
  } else {
    snprintf(summary, sizeof(summary), "%d uploaded, %d already up to date.", res.uploaded, res.unchanged);
  }
  res.message = summary;
  res.ok = !cancelled && res.failed == 0;
  return res;
}

}  // namespace drive
