#include "xcore/Rtf.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>

#include "xcore/Font.h"
#include "xcore/RichText.h"

namespace xcore::rtf {

namespace {

// --- Writing ------------------------------------------------------------------

struct Out {
  Sink sink;
  void* ctx;
  char buf[256];
  size_t n = 0;

  void flush() {
    if (n) sink(ctx, buf, n);
    n = 0;
  }
  void put(const char* s, size_t len) {
    for (size_t i = 0; i < len; ++i) {
      if (n == sizeof(buf)) flush();
      buf[n++] = s[i];
    }
  }
  void str(const char* s) { put(s, strlen(s)); }
};

void putUnicode(Out& o, uint32_t unit) {
  // \uN takes a signed 16-bit number; the '?' is what a reader without Unicode shows.
  char tmp[16];
  const int v = unit > 32767 ? static_cast<int>(unit) - 65536 : static_cast<int>(unit);
  snprintf(tmp, sizeof(tmp), "\\u%d?", v);
  o.str(tmp);
}

void putChar(Out& o, uint32_t cp) {
  if (cp == '\\') {
    o.str("\\\\");
  } else if (cp == '{') {
    o.str("\\{");
  } else if (cp == '}') {
    o.str("\\}");
  } else if (cp == '\t') {
    o.str("\\tab ");
  } else if (cp < 0x20) {
    // not text
  } else if (cp < 0x80) {
    const char c = static_cast<char>(cp);
    o.put(&c, 1);
  } else if (cp > 0xFFFF) {
    const uint32_t v = cp - 0x10000;
    putUnicode(o, 0xD800 + (v >> 10));
    putUnicode(o, 0xDC00 + (v & 0x3FF));
  } else {
    putUnicode(o, cp);
  }
}

// The marker that tells Reader a file is XType's own (see Reader::control).
constexpr char kHeader[] =
    "{\\rtf1\\ansi\\ansicpg1252\\deff0\\uc1{\\fonttbl{\\f0\\fswiss\\fcharset0 Helvetica;}"
    "{\\f1\\fmodern\\fcharset0 Courier New;}}"
    "{\\stylesheet{\\s0 Normal;}{\\s1\\outlinelevel0 heading 1;}{\\s2\\outlinelevel1 heading 2;}"
    "{\\s3\\outlinelevel2 heading 3;}{\\s4 List Bullet;}{\\s5 List Number;}{\\s6 Quote;}{\\s7 Horizontal Rule;}}"
    "{\\*\\generator XType;}\\f0\\fs24\n";

// --- Reading ------------------------------------------------------------------

// Windows-1252 for 0x80..0x9F; the rest of the page is Latin-1.
constexpr uint16_t kCp1252[32] = {0x20AC, 0x81,   0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
                                  0x2039, 0x0152, 0x8D,   0x017D, 0x8F,   0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
                                  0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x9D,   0x017E, 0x0178};

uint32_t fromCp1252(int byte) {
  const auto u = static_cast<unsigned>(byte) & 0xFF;
  return (u >= 0x80 && u <= 0x9F) ? kCp1252[u - 0x80] : u;
}

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return 0;
}

bool isDestination(const char* w) {
  static const char* const kSkip[] = {"fonttbl", "stylesheet", "colortbl",  "info",        "pict",      "header",
                                      "footer",  "footnote",   "object",    "fldinst",     "themedata", "datastore",
                                      "listtable", "listoverridetable", "revtbl", "latentstyles", "xmlnstbl"};
  for (const char* s : kSkip) {
    if (strcmp(w, s) == 0) return true;
  }
  return false;
}

size_t utf8Encode(uint32_t cp, char* out) {
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  if (cp < 0x800) {
    out[0] = static_cast<char>(0xC0 | (cp >> 6));
    out[1] = static_cast<char>(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = static_cast<char>(0xE0 | (cp >> 12));
    out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[2] = static_cast<char>(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = static_cast<char>(0xF0 | (cp >> 18));
  out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
  out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
  out[3] = static_cast<char>(0x80 | (cp & 0x3F));
  return 4;
}

}  // namespace

void write(const TextBuffer& buf, Sink sink, void* ctx) {
  Out o{sink, ctx, {}, 0};
  o.str(kHeader);
  const size_t size = buf.size();
  size_t i = 0;
  int number = 0;  // of the numbered item being written
  for (bool first = true;; first = false) {
    if (!first) o.str("\\par\n");
    const uint8_t kind = (i < size && rt::isKindCode(buf.at(i))) ? static_cast<uint8_t>(buf.at(i)) : 0;
    if (kind) ++i;
    number = kind == 5 ? number + 1 : 0;
    // Each paragraph's text sits in a group, so its styles end with it. The
    // paragraph style (\sN) is what Reader takes the kind from; the rest is for
    // other programs to show it right.
    switch (kind) {
      case 1:
        o.str("\\pard\\s1\\outlinelevel0\\sb240\\sa120 {\\b\\fs48 ");
        break;
      case 2:
        o.str("\\pard\\s2\\outlinelevel1\\sb200\\sa100 {\\b\\fs36 ");
        break;
      case 3:
        o.str("\\pard\\s3\\outlinelevel2\\sb160\\sa80 {\\b\\fs28 ");
        break;
      case 4:
        o.str("\\pard\\s4\\fi-360\\li720 {\\bullet\\tab ");
        break;
      case 5: {
        char tmp[48];
        snprintf(tmp, sizeof(tmp), "\\pard\\s5\\fi-360\\li720 {%d.\\tab ", number);
        o.str(tmp);
        break;
      }
      case 6:
        o.str("\\pard\\s6\\li720\\brdrl\\brdrs\\brdrw30\\brsp120 {");
        break;
      case 7:
        o.str("\\pard\\s7\\brdrb\\brdrs\\brdrw15\\brsp20 {");
        break;
      default:
        o.str("\\pard\\s0 {");
        break;
    }
    const bool heading = kind >= 1 && kind <= 3;  // bold as a whole already
    uint8_t style = 0;
    while (i < size && buf.at(i) != '\n') {
      const char c = buf.at(i);
      if (rt::isStyleCode(c)) {
        const uint8_t next = rt::styleBits(c);
        const uint8_t diff = style ^ next;
        if ((diff & rt::kBold) && !heading) o.str((next & rt::kBold) ? "\\b " : "\\b0 ");
        if (diff & rt::kItalic) o.str((next & rt::kItalic) ? "\\i " : "\\i0 ");
        if (diff & rt::kUnderline) o.str((next & rt::kUnderline) ? "\\ul " : "\\ulnone ");
        if (diff & rt::kCode) o.str((next & rt::kCode) ? "\\f1 " : "\\f0 ");
        style = next;
        ++i;
        continue;
      }
      char tmp[4];
      const size_t avail = size - i < sizeof(tmp) ? size - i : sizeof(tmp);
      const size_t got = buf.copy(i, avail, tmp);
      size_t used = 0;
      const uint32_t cp = utf8Next(tmp, got, used);
      putChar(o, cp);
      i += used ? used : 1;
    }
    o.str("}");
    if (i >= size) break;
    ++i;  // the line break
  }
  o.str("}\n");
  o.flush();
}

void Reader::feed(const char* data, size_t len) {
  for (size_t i = 0; i < len; ++i) put(data[i]);
}

void Reader::finish() {
  if (state_ == State::Word || state_ == State::Param) finishWord();
  state_ = State::Text;
  // A last paragraph with a kind and no text (an empty list item).
  if (paraOpen_ && !paraStarted_ && kind_) {
    const char k = static_cast<char>(kind_);
    out(&k, 1);
    paraStarted_ = true;
  }
}

void Reader::finishWord() {
  word_[wordLen_] = '\0';
  state_ = State::Text;
  control(word_, hasParam_, paramNeg_ ? -param_ : param_);
}

void Reader::put(char c) {
  switch (state_) {
    case State::Text:
      if (c == '\\') {
        state_ = State::Slash;
      } else if (c == '{') {
        if (depth_ + 1 < kMaxDepth) stack_[depth_ + 1] = stack_[depth_];
        ++depth_;
        groupStart_ = true;
      } else if (c == '}') {
        if (depth_ > 0) --depth_;
        groupStart_ = false;
        if (inGenerator_ && depth_ < generatorDepth_) {
          inGenerator_ = false;
          xtype_ = strncmp(generator_, "XType", 5) == 0;
        }
      } else if (c != '\r' && c != '\n') {
        groupStart_ = false;
        text(static_cast<unsigned char>(c) >= 0x80 ? fromCp1252(c) : static_cast<uint32_t>(c));
      }
      return;
    case State::Slash:
      if (isalpha(static_cast<unsigned char>(c))) {
        word_[0] = c;
        wordLen_ = 1;
        hasParam_ = false;
        paramNeg_ = false;
        param_ = 0;
        state_ = State::Word;
      } else if (c == '\'') {
        hex_ = 0;
        state_ = State::Hex1;
      } else {
        state_ = State::Text;
        symbol(c);
      }
      return;
    case State::Word:
      if (isalpha(static_cast<unsigned char>(c))) {
        if (wordLen_ < static_cast<int>(sizeof(word_)) - 1) word_[wordLen_++] = c;
      } else if (c == '-') {
        paramNeg_ = true;
        hasParam_ = true;
        state_ = State::Param;
      } else if (c >= '0' && c <= '9') {
        hasParam_ = true;
        param_ = c - '0';
        state_ = State::Param;
      } else {
        finishWord();
        if (c != ' ') put(c);  // a space only ends the word; anything else is itself
      }
      return;
    case State::Param:
      if (c >= '0' && c <= '9') {
        if (param_ < 100000000) param_ = param_ * 10 + (c - '0');
      } else {
        finishWord();
        if (c != ' ') put(c);
      }
      return;
    case State::Hex1:
      hex_ = hexValue(c) << 4;
      state_ = State::Hex2;
      return;
    case State::Hex2:
      hex_ |= hexValue(c);
      state_ = State::Text;
      groupStart_ = false;
      text(fromCp1252(hex_));
      return;
  }
}

void Reader::symbol(char c) {
  const bool first = groupStart_;
  groupStart_ = false;
  switch (c) {
    case '*':  // "{\*\word ...}": a destination to skip if it is not understood
      if (first) top().skip = true;
      break;
    case '\\':
    case '{':
    case '}':
      text(static_cast<uint32_t>(c));
      break;
    case '~':
      text(' ');
      break;
    case '_':
      text('-');
      break;
    case '\n':
    case '\r':
      endParagraph();
      break;
    default:
      break;
  }
}

void Reader::control(const char* w, bool hasParam, int param) {
  const bool first = groupStart_;
  groupStart_ = false;
  if (strcmp(w, "rtf") == 0) sawRtf_ = true;
  Group& g = top();
  if (g.skip && strcmp(w, "generator") == 0) {
    inGenerator_ = true;
    generatorLen_ = 0;
    generatorDepth_ = depth_;
    return;
  }
  if (first && isDestination(w)) {
    g.skip = true;
    return;
  }
  if (g.skip) return;
  const bool on = !hasParam || param != 0;
  if (strcmp(w, "u") == 0) {
    uint32_t cp = static_cast<uint32_t>(param < 0 ? param + 65536 : param);
    if (cp >= 0xD800 && cp < 0xDC00) {
      highSurrogate_ = cp;  // the other half follows
    } else {
      if (cp >= 0xDC00 && cp < 0xE000 && highSurrogate_) {
        cp = 0x10000 + ((highSurrogate_ - 0xD800) << 10) + (cp - 0xDC00);
      }
      highSurrogate_ = 0;
      if (!stripMarker_) emit(cp);
    }
    skipChars_ = g.uc;
  } else if (strcmp(w, "uc") == 0) {
    g.uc = static_cast<uint8_t>(param < 0 ? 0 : (param > 8 ? 8 : param));
  } else if (strcmp(w, "par") == 0 || strcmp(w, "line") == 0) {
    endParagraph();
  } else if (strcmp(w, "pard") == 0) {
    kind_ = 0;
    stripMarker_ = false;
    paraOpen_ = true;
  } else if (strcmp(w, "s") == 0) {
    // XType's own files say what a paragraph is with its paragraph style.
    if (xtype_) {
      kind_ = (param >= 1 && param <= 7) ? static_cast<uint8_t>(param) : 0;
      stripMarker_ = kind_ == 4 || kind_ == 5;
    }
    paraOpen_ = true;
  } else if (strcmp(w, "f") == 0) {
    if (xtype_) g.style = static_cast<uint8_t>((hasParam && param == 1) ? (g.style | rt::kCode) : (g.style & ~rt::kCode));
  } else if (strcmp(w, "plain") == 0) {
    g.style = 0;
  } else if (strcmp(w, "b") == 0) {
    g.style = static_cast<uint8_t>(on ? (g.style | rt::kBold) : (g.style & ~rt::kBold));
  } else if (strcmp(w, "i") == 0) {
    g.style = static_cast<uint8_t>(on ? (g.style | rt::kItalic) : (g.style & ~rt::kItalic));
  } else if (strcmp(w, "ul") == 0) {
    g.style = static_cast<uint8_t>(on ? (g.style | rt::kUnderline) : (g.style & ~rt::kUnderline));
  } else if (strcmp(w, "ulnone") == 0) {
    g.style = static_cast<uint8_t>(g.style & ~rt::kUnderline);
  } else if (strcmp(w, "tab") == 0) {
    if (stripMarker_) {
      stripMarker_ = false;  // the tab that ends a list item's bullet or number
    } else {
      text('\t');
    }
  } else if (strcmp(w, "bullet") == 0) {
    text(0x2022);
  } else if (strcmp(w, "emdash") == 0) {
    text(0x2014);
  } else if (strcmp(w, "endash") == 0) {
    text(0x2013);
  } else if (strcmp(w, "lquote") == 0) {
    text(0x2018);
  } else if (strcmp(w, "rquote") == 0) {
    text(0x2019);
  } else if (strcmp(w, "ldblquote") == 0) {
    text(0x201C);
  } else if (strcmp(w, "rdblquote") == 0) {
    text(0x201D);
  }
}

void Reader::text(uint32_t cp) {
  if (inGenerator_) {
    if (generatorLen_ < static_cast<int>(sizeof(generator_)) - 1 && cp < 0x80) {
      generator_[generatorLen_++] = static_cast<char>(cp);
    }
    return;
  }
  if (top().skip) return;
  if (skipChars_ > 0) {
    --skipChars_;
    return;
  }
  if (stripMarker_) return;
  emit(cp);
}

void Reader::emit(uint32_t cp) {
  if (top().skip) return;
  if (cp < 0x20 && cp != '\t') return;  // nothing a note holds as text
  if (!paraStarted_) {
    paraStarted_ = true;
    paraOpen_ = true;
    outStyle_ = 0;
    if (kind_) {
      const char k = static_cast<char>(kind_);
      out(&k, 1);
    }
  }
  uint8_t want = top().style;
  if (kind_ >= 1 && kind_ <= 3) want = static_cast<uint8_t>(want & ~rt::kBold);  // a heading is bold as a whole
  if (want != outStyle_) {
    const char s = rt::styleCode(want);
    out(&s, 1);
    outStyle_ = want;
  }
  char tmp[4];
  out(tmp, utf8Encode(cp, tmp));
}

void Reader::endParagraph() {
  if (top().skip) return;
  if (!paraStarted_ && kind_) {
    const char k = static_cast<char>(kind_);
    out(&k, 1);
  }
  out("\n", 1);
  paraStarted_ = false;
  paraOpen_ = false;
  outStyle_ = 0;
  stripMarker_ = kind_ == 4 || kind_ == 5;  // the same paragraph properties carry on until \pard
}

}  // namespace xcore::rtf

// --- Markdown notes from earlier versions ------------------------------------------

namespace xcore {

namespace {

bool blankAt(const std::string& s, size_t k) { return k >= s.size() || s[k] == ' ' || s[k] == '\t'; }

bool matchNoCase(const std::string& s, size_t at, const char* lower) {
  for (size_t k = 0; lower[k]; ++k) {
    if (at + k >= s.size() || tolower(static_cast<unsigned char>(s[at + k])) != lower[k]) return false;
  }
  return true;
}

// A run of at least `run` stars later in the line that could close one opened
// before `from`: closing marks follow text.
bool closerAhead(const std::string& s, size_t from, size_t run) {
  for (size_t j = from; j < s.size();) {
    if (s[j] != '*') {
      ++j;
      continue;
    }
    size_t e = j;
    while (e < s.size() && s[e] == '*') ++e;
    if (e - j >= run && j > from && !blankAt(s, j - 1)) return true;
    j = e;
  }
  return false;
}

// **bold**, *italic* and <u>underline</u> to style codes; the rest as it is.
// `keep` masks the styles that count (a heading is bold as a whole, so bold in
// one is dropped).
void convertInline(const std::string& s, std::string& out, uint8_t keep) {
  uint8_t bits = 0;
  uint8_t cur = 0;
  auto put = [&](char c) {
    if (static_cast<unsigned char>(c) < 0x20 && c != '\t') return;  // would read as a code now
    const uint8_t want = static_cast<uint8_t>(bits & keep);
    if (want != cur) {
      out.push_back(rt::styleCode(want));
      cur = want;
    }
    out.push_back(c);
  };
  for (size_t i = 0; i < s.size();) {
    const char c = s[i];
    if (c == '\\' && i + 1 < s.size() && ispunct(static_cast<unsigned char>(s[i + 1]))) {
      put(s[i + 1]);
      i += 2;
      continue;
    }
    if (c == '`') {
      const size_t close = s.find('`', i + 1);
      if (close != std::string::npos && close > i + 1) {
        const uint8_t savedBits = bits;
        bits = static_cast<uint8_t>(bits | rt::kCode);
        for (size_t k = i + 1; k < close; ++k) put(s[k]);
        bits = savedBits;
        i = close + 1;
        continue;
      }
    }
    if (c == '<') {
      if (!(bits & rt::kUnderline) && matchNoCase(s, i, "<u>")) {
        bool closes = false;
        for (size_t j = i + 3; j < s.size() && !closes; ++j) closes = matchNoCase(s, j, "</u>");
        if (closes) {
          bits |= rt::kUnderline;
          i += 3;
          continue;
        }
      } else if ((bits & rt::kUnderline) && matchNoCase(s, i, "</u>")) {
        bits = static_cast<uint8_t>(bits & ~rt::kUnderline);
        i += 4;
        continue;
      }
    }
    if (c == '*') {
      size_t e = i;
      while (e < s.size() && s[e] == '*') ++e;
      const size_t run = e - i;
      size_t used = 0;
      if (i > 0 && !blankAt(s, i - 1)) {  // after text: closes what is open
        if (run - used >= 2 && (bits & rt::kBold)) {
          bits = static_cast<uint8_t>(bits & ~rt::kBold);
          used += 2;
        }
        if (run - used >= 1 && (bits & rt::kItalic)) {
          bits = static_cast<uint8_t>(bits & ~rt::kItalic);
          used += 1;
        }
      }
      if (!blankAt(s, e)) {  // before text: opens, if something closes it later
        if (run - used >= 2 && !(bits & rt::kBold) && closerAhead(s, e, 2)) {
          bits |= rt::kBold;
          used += 2;
        }
        if (run - used >= 1 && !(bits & rt::kItalic) && closerAhead(s, e, 1)) {
          bits |= rt::kItalic;
          used += 1;
        }
      }
      for (size_t k = used; k < run; ++k) put('*');
      i = e;
      continue;
    }
    put(c);
    ++i;
  }
}

std::string convertLine(std::string line) {
  while (!line.empty() && line.back() == '\r') line.pop_back();
  const size_t n = line.size();
  size_t i = 0;
  while (i < n && (line[i] == ' ' || line[i] == '\t')) ++i;
  std::string out;
  uint8_t keep = rt::kBold | rt::kItalic | rt::kUnderline | rt::kCode;
  size_t content = 0;  // a plain paragraph keeps its indentation
  size_t hashes = 0;
  while (i + hashes < n && line[i + hashes] == '#') ++hashes;
  size_t dashes = 0;
  while (i + dashes < n && line[i + dashes] == '-') ++dashes;
  size_t afterDash = i + dashes;
  while (afterDash < n && (line[afterDash] == ' ' || line[afterDash] == '\t')) ++afterDash;
  size_t digits = 0;
  while (i + digits < n && digits < 9 && line[i + digits] >= '0' && line[i + digits] <= '9') ++digits;
  if (hashes >= 1 && hashes <= 3 && (i + hashes == n || line[i + hashes] == ' ')) {
    out.push_back(static_cast<char>(hashes));
    keep = static_cast<uint8_t>(keep & ~rt::kBold);
    content = i + hashes;
    while (content < n && line[content] == ' ') ++content;
  } else if (i < n && line[i] == '>' && (i + 1 == n || line[i + 1] == ' ')) {
    out.push_back(rt::kindCode(rt::Kind::Quote));
    content = i + 1;
    while (content < n && line[content] == ' ') ++content;
  } else if (dashes >= 3 && afterDash == n) {
    out.push_back(rt::kindCode(rt::Kind::Rule));
    return out;
  } else if (i + 1 < n && (line[i] == '-' || line[i] == '*' || line[i] == '+') && line[i + 1] == ' ') {
    out.push_back(rt::kindCode(rt::Kind::Bullet));
    content = i + 2;
  } else if (digits >= 1 && i + digits + 1 < n && (line[i + digits] == '.' || line[i + digits] == ')') &&
             line[i + digits + 1] == ' ') {
    out.push_back(rt::kindCode(rt::Kind::Numbered));
    content = i + digits + 2;
  }
  convertInline(line.substr(content), out, keep);
  return out;
}

}  // namespace

void importMarkdown(TextBuffer& buf) {
  // A line at a time, last first, so the offsets of the lines still to do hold.
  // A converted line is never longer than it was, so it always fits.
  size_t end = buf.size();
  for (;;) {
    size_t start = end;
    while (start > 0 && buf.at(start - 1) != '\n') --start;
    std::string line(end - start, '\0');
    if (end > start) buf.copy(start, end - start, &line[0]);
    const std::string conv = convertLine(line);
    if (conv != line) {
      buf.erase(start, end - start);
      buf.insert(start, conv.data(), conv.size());
    }
    if (start == 0) break;
    end = start - 1;
  }
}

void writeMarkdown(const TextBuffer& buf, rtf::Sink sink, void* ctx) {
  auto emitStr = [&](const char* s, size_t n) {
    if (n > 0) sink(ctx, s, n);
  };
  auto emitLit = [&](const char* s) { emitStr(s, std::strlen(s)); };
  auto closeStyles = [&](uint8_t mask) {
    if (mask & rt::kCode) emitLit("`");
    if (mask & rt::kUnderline) emitLit("</u>");
    if (mask & rt::kItalic) emitLit("*");
    if (mask & rt::kBold) emitLit("**");
  };
  auto openStyles = [&](uint8_t mask) {
    if (mask & rt::kBold) emitLit("**");
    if (mask & rt::kItalic) emitLit("*");
    if (mask & rt::kUnderline) emitLit("<u>");
    if (mask & rt::kCode) emitLit("`");
  };

  const size_t n = buf.size();
  size_t pos = 0;
  int numbered = 0;
  while (pos < n) {
    size_t end = pos;
    while (end < n && buf.at(end) != '\n') ++end;

    size_t i = pos;
    bool skipBody = false;
    if (i < end && rt::isKindCode(buf.at(i))) {
      const auto kind = static_cast<rt::Kind>(buf.at(i));
      ++i;
      if (kind != rt::Kind::Numbered) numbered = 0;
      switch (kind) {
        case rt::Kind::Heading1:
          emitLit("# ");
          break;
        case rt::Kind::Heading2:
          emitLit("## ");
          break;
        case rt::Kind::Heading3:
          emitLit("### ");
          break;
        case rt::Kind::Bullet:
          emitLit("- ");
          break;
        case rt::Kind::Numbered: {
          char num[16];
          const int len = snprintf(num, sizeof(num), "%d. ", ++numbered);
          if (len > 0) emitStr(num, static_cast<size_t>(len));
          break;
        }
        case rt::Kind::Quote:
          emitLit("> ");
          break;
        case rt::Kind::Rule:
          emitLit("---");
          skipBody = true;
          break;
        default:
          break;
      }
    } else {
      numbered = 0;
    }

    if (!skipBody) {
      uint8_t curStyle = 0;
      char chunk[128];
      size_t chunkLen = 0;
      auto flush = [&]() {
        if (chunkLen > 0) {
          emitStr(chunk, chunkLen);
          chunkLen = 0;
        }
      };
      for (; i < end; ++i) {
        const char c = buf.at(i);
        if (rt::isStyleCode(c)) {
          flush();
          const uint8_t next = rt::styleBits(c);
          closeStyles(static_cast<uint8_t>(curStyle & ~next));
          openStyles(static_cast<uint8_t>(next & ~curStyle));
          curStyle = next;
          continue;
        }
        if (rt::isKindCode(c)) continue;
        chunk[chunkLen++] = c;
        if (chunkLen == sizeof(chunk)) flush();
      }
      flush();
      closeStyles(curStyle);
    }

    if (end < n) {
      emitLit("\n");
      pos = end + 1;
    } else {
      pos = end;
    }
  }
}

bool exportMarkdown(TextBuffer& buf) {
  std::string out;
  out.reserve(buf.size() + 64);
  writeMarkdown(
      buf,
      [](void* p, const char* data, size_t len) { static_cast<std::string*>(p)->append(data, len); },
      &out);
  if (out.size() > buf.capacity()) return false;
  buf.clear();
  if (!out.empty() && !buf.insert(0, out.data(), out.size())) return false;
  return true;
}

}  // namespace xcore
