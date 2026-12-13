// Notes on the card and in Drive are Rich Text (.rtf) files, which word
// processors open with the formatting in place. This turns a note's text (see
// RichText.h) into RTF and back, and converts the Markdown notes of earlier
// versions.
#pragma once
#include <cstddef>
#include <cstdint>

#include "xcore/TextBuffer.h"

namespace xcore::rtf {

// Receives output a piece at a time.
using Sink = void (*)(void* ctx, const char* data, size_t len);

// Writes the note as an RTF document.
void write(const TextBuffer& buf, Sink sink, void* ctx);

// Reads RTF a piece at a time and gives the note's text to the sink. What
// XType wrote comes back as it was; RTF from elsewhere keeps its text, bold,
// italic and underline.
class Reader {
 public:
  Reader(Sink sink, void* ctx) : sink_(sink), ctx_(ctx) {}
  void feed(const char* data, size_t len);
  void finish();
  // False if the input did not look like RTF at all.
  bool sawRtf() const { return sawRtf_; }

 private:
  struct Group {
    uint8_t style = 0;
    bool skip = false;  // a destination whose text is not the document's
    uint8_t uc = 1;     // fallback characters that follow each \u
  };
  enum class State : uint8_t { Text, Slash, Word, Param, Hex1, Hex2 };

  void put(char c);
  void finishWord();
  void control(const char* word, bool hasParam, int param);
  void symbol(char c);
  void text(uint32_t cp);
  void emit(uint32_t cp);
  void out(const char* data, size_t len) { sink_(ctx_, data, len); }
  void endParagraph();
  Group& top() { return stack_[depth_ < kMaxDepth ? depth_ : kMaxDepth - 1]; }

  static constexpr int kMaxDepth = 24;
  Sink sink_;
  void* ctx_;
  Group stack_[kMaxDepth];
  int depth_ = 0;
  bool groupStart_ = false;  // nothing has followed the last '{' yet
  State state_ = State::Text;
  char word_[24] = {};
  int wordLen_ = 0;
  int param_ = 0;
  bool paramNeg_ = false;
  bool hasParam_ = false;
  int hex_ = 0;
  int skipChars_ = 0;  // fallback characters still to drop after a \u
  uint32_t highSurrogate_ = 0;

  bool sawRtf_ = false;
  bool xtype_ = false;       // written by XType: paragraph styles carry the kinds
  bool inGenerator_ = false;
  int generatorDepth_ = 0;
  char generator_[8] = {};
  int generatorLen_ = 0;

  uint8_t kind_ = 0;         // kind of the paragraph being read (0 = plain)
  bool stripMarker_ = false; // dropping a list item's bullet or number, up to its tab
  bool paraOpen_ = false;    // the paragraph has paragraph properties or text
  bool paraStarted_ = false; // its kind code has been written
  uint8_t outStyle_ = 0;     // style in force in what has been written of it
};

}  // namespace xcore::rtf

namespace xcore {

// Converts a note written in Markdown, in place: headings (#, ##, ###), bullet
// and numbered items, **bold**, *italic* and <u>underline</u> become
// formatting; everything else stays as the text it is.
void importMarkdown(TextBuffer& buf);

// Writes a note (internal rich-text format, or already-plain Markdown) as
// standard Markdown text.
void writeMarkdown(const TextBuffer& buf, rtf::Sink sink, void* ctx);

// Converts an internal rich-text note to raw Markdown text in place. Returns
// false (leaving buf unchanged) if the Markdown text does not fit in buf.
bool exportMarkdown(TextBuffer& buf);

}  // namespace xcore
