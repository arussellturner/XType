#include "xcore/FileShare.h"

#include <cstdio>
#include <cstring>

#include "xcore/Util.h"

namespace xcore::share {

namespace {

char lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool equalsNoCase(const std::string& a, const char* b) {
  const size_t n = strlen(b);
  if (a.size() != n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (lower(a[i]) != lower(b[i])) return false;
  }
  return true;
}

bool endsWithNoCase(const std::string& s, const char* suffix) {
  const size_t n = strlen(suffix);
  if (s.size() < n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (lower(s[s.size() - n + i]) != lower(suffix[i])) return false;
  }
  return true;
}

// The card's file system also opens a file by its generated 8.3 alias
// ("XTYPE~1", "CONFIG~1.JSO"), which no comparison of names can map back to
// the long name. A name of that shape is refused outright.
bool looksLikeShortAlias(const std::string& name) {
  const size_t tilde = name.find('~');
  if (tilde == std::string::npos || tilde + 1 >= name.size()) return false;
  if (name[tilde + 1] < '0' || name[tilde + 1] > '9') return false;
  const size_t dot = name.rfind('.');
  const size_t base = dot == std::string::npos ? name.size() : dot;
  const size_t ext = dot == std::string::npos ? 0 : name.size() - dot - 1;
  return base <= 8 && ext <= 3;
}

// One name of a path: something the card can hold and opens as itself.
bool goodName(const std::string& name) {
  if (name.empty() || name.size() > 255) return false;
  if (name == "." || name == "..") return false;
  if (name.front() == ' ' || name.back() == ' ' || name.back() == '.') return false;
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (c < 0x20 || c == 0x7F) return false;
    if (strchr("\\/\"*:<>?|", ch)) return false;
  }
  return !looksLikeShortAlias(name);
}

}  // namespace

bool cleanPath(const std::string& raw, std::string* out) {
  if (raw.empty() || raw[0] != '/' || raw.size() > 512) return false;
  std::string clean;
  size_t i = 0;
  while (i < raw.size()) {
    while (i < raw.size() && raw[i] == '/') ++i;
    if (i >= raw.size()) break;
    size_t e = raw.find('/', i);
    if (e == std::string::npos) e = raw.size();
    const std::string name = raw.substr(i, e - i);
    if (!goodName(name)) return false;
    clean += '/';
    clean += name;
    i = e;
  }
  if (clean.empty()) clean = "/";
  *out = clean;
  return true;
}

Area areaOf(const std::string& path) {
  if (path.empty() || path[0] != '/') return Area::Denied;
  std::string first;
  std::string second;
  size_t n = 0;
  size_t i = 1;
  while (i < path.size()) {
    size_t e = path.find('/', i);
    if (e == std::string::npos) e = path.size();
    const std::string name = path.substr(i, e - i);
    if (hiddenName(name)) return Area::Denied;  // this covers /.crosspoint
    if (n == 0) first = name;
    if (n == 1) second = name;
    ++n;
    i = e + 1;
  }
  if (n == 0) return Area::Card;
  if (equalsNoCase(first, "XType")) {
    return (n >= 2 && n <= 3 && equalsNoCase(second, "notes")) ? Area::Notes : Area::Denied;
  }
  return Area::Card;
}

bool hiddenName(const std::string& name) {
  if (name.empty()) return true;
  if (name[0] == '.') return true;  // dot-files, "._" resource forks, .Trashes, .crosspoint
  if (equalsNoCase(name, "System Volume Information")) return true;
  if (equalsNoCase(name, "$RECYCLE.BIN") || equalsNoCase(name, "Thumbs.db") || equalsNoCase(name, "desktop.ini")) {
    return true;
  }
  if (endsWithNoCase(name, kPartExt)) return true;
  // What saving a note leaves beside it for a moment (or after a power cut).
  if (endsWithNoCase(name, ".tmp") || endsWithNoCase(name, ".bak")) return true;
  return false;
}

std::string uploadName(const std::string& sent) {
  size_t cut = sent.find_last_of("/\\");
  std::string name = cut == std::string::npos ? sent : sent.substr(cut + 1);
  if (name.size() > 200 || !goodName(name) || hiddenName(name)) return {};
  return name;
}

std::string noteUploadName(const std::string& name) {
  if (name.empty() || hiddenName(name) || !goodName(name)) return {};
  const char* ext = nullptr;
  if (endsWithNoCase(name, ".rtf")) ext = ".rtf";
  if (endsWithNoCase(name, ".md") || endsWithNoCase(name, ".txt")) ext = ".md";
  if (!ext) return {};
  // A note's name is what the device can show and type: the same rule as for
  // a name typed on it.
  const std::string base = sanitizeNoteName(noteBaseName(name));
  return base.empty() ? std::string() : base + ext;
}

std::string noteRenameName(const std::string& currentFileName, const std::string& wanted) {
  const char* ext = nullptr;
  if (endsWithNoCase(currentFileName, ".rtf")) ext = ".rtf";
  if (endsWithNoCase(currentFileName, ".md")) ext = ".md";
  if (!ext) return {};
  std::string name = wanted;
  if (endsWithNoCase(name, ext)) name.resize(name.size() - strlen(ext));
  const std::string base = sanitizeNoteName(name);
  return base.empty() ? std::string() : base + ext;
}

bool isOrUnder(const std::string& path, const std::string& dir) {
  if (dir == "/") return true;
  if (path.size() < dir.size()) return false;
  for (size_t i = 0; i < dir.size(); ++i) {
    if (lower(path[i]) != lower(dir[i])) return false;
  }
  return path.size() == dir.size() || path[dir.size()] == '/';
}

std::string noteBaseName(const std::string& fileName) {
  const size_t dot = fileName.rfind('.');
  std::string base = dot == std::string::npos ? fileName : fileName.substr(0, dot);
  while (!base.empty() && (base.back() == ' ' || base.back() == '.')) base.pop_back();
  return base;
}

std::string join(const std::string& dir, const std::string& name) {
  if (dir.empty() || dir == "/") return "/" + name;
  return dir + "/" + name;
}

std::string parentOf(const std::string& path) {
  const size_t cut = path.rfind('/');
  if (cut == std::string::npos || cut == 0) return "/";
  return path.substr(0, cut);
}

std::string nameOf(const std::string& path) {
  const size_t cut = path.rfind('/');
  return cut == std::string::npos ? path : path.substr(cut + 1);
}

size_t NoteTextFilter::feed(const char* in, size_t n, char* out) {
  size_t kept = 0;
  for (size_t i = 0; i < n; ++i) {
    const char ch = in[i];
    const unsigned char c = static_cast<unsigned char>(ch);
    if (ch == '\n') {
      lineStart_ = true;
    } else if (c >= 0x01 && c <= 0x07) {  // a paragraph's kind: only as its first byte
      if (!lineStart_) continue;
      lineStart_ = false;
    } else if ((c >= 0x10 && c <= 0x1F) || ch == '\t' || (c >= 0x20 && c != 0x7F)) {
      lineStart_ = false;
    } else {
      continue;
    }
    out[kept++] = ch;
  }
  return kept;
}

std::string jsonString(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 2);
  out += '"';
  for (const char ch : s) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (ch == '"' || ch == '\\') {
      out += '\\';
      out += ch;
    } else if (c < 0x20 || c == 0x7F) {
      char esc[8];
      snprintf(esc, sizeof(esc), "\\u%04x", static_cast<unsigned>(c));
      out += esc;
    } else {
      out += ch;
    }
  }
  out += '"';
  return out;
}

std::string jsonEntry(const std::string& name, bool isDir, uint64_t size) {
  char tail[48];
  snprintf(tail, sizeof(tail), ",\"d\":%d,\"s\":%llu}", isDir ? 1 : 0, static_cast<unsigned long long>(size));
  return "{\"n\":" + jsonString(name) + tail;
}

const char* contentType(const std::string& name) {
  struct Type {
    const char* ext;
    const char* type;
  };
  static const Type kTypes[] = {
      {".rtf", "application/rtf"},    {".txt", "text/plain; charset=utf-8"}, {".md", "text/plain; charset=utf-8"},
      {".epub", "application/epub+zip"}, {".pdf", "application/pdf"},        {".json", "application/json"},
      {".jpg", "image/jpeg"},         {".jpeg", "image/jpeg"},               {".png", "image/png"},
      {".bmp", "image/bmp"},          {".html", "text/plain; charset=utf-8"}, {".htm", "text/plain; charset=utf-8"},
  };  // (HTML from the card is never served as a page: it would run as this site's own.)
  for (const Type& t : kTypes) {
    if (endsWithNoCase(name, t.ext)) return t.type;
  }
  return "application/octet-stream";
}

std::string contentDisposition(const std::string& name) {
  std::string plain;
  std::string encoded;
  for (const char ch : name) {
    const unsigned char c = static_cast<unsigned char>(ch);
    const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
                            c == '.' || c == '_' || c == '~';
    plain += (c >= 0x20 && c < 0x7F && ch != '"' && ch != '\\') ? ch : '_';
    if (unreserved) {
      encoded += ch;
    } else {
      char esc[4];
      snprintf(esc, sizeof(esc), "%%%02X", static_cast<unsigned>(c));
      encoded += esc;
    }
  }
  return "attachment; filename=\"" + plain + "\"; filename*=UTF-8''" + encoded;
}

}  // namespace xcore::share
