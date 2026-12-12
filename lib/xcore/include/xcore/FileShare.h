// Sharing the card's files with a browser over Wi-Fi: the rules for what a
// request may touch, and the small pieces of the replies. The server itself is
// device code (src/Share.cpp); this part is portable and host-tested.
//
// What a browser is given:
//   - the notes, /XType/notes: files directly in it, by name;
//   - the rest of the card (books and whatever else CrossPoint or the user
//     keeps there), folder by folder.
// What it is never given: anything else under /XType (settings, the Google
// client secret in config.json, the sync records), CrossPoint's own folder
// /.crosspoint (which holds its saved Wi-Fi passwords), dot-files, and the
// litter computers leave on a card.
#pragma once
#include <cstdint>
#include <string>

namespace xcore::share {

inline constexpr const char* kNotesDir = "/XType/notes";
// The extension of a file still being received; it is renamed once complete.
inline constexpr const char* kPartExt = ".part";

// Turns a path from a request into the path to open: absolute, "/" between
// names, no "." or "..", no empty names. False for anything else, and for
// names the card's file system would open as some other file (a trailing dot
// or space, an 8.3 short alias) or cannot hold. "/" is the card's root.
bool cleanPath(const std::string& raw, std::string* out);

enum class Area : uint8_t {
  Denied,  // not for the browser
  Notes,   // the notes folder, or a file directly in it
  Card,    // the rest of the card
};
// Where a cleaned path points. Names are compared the way the card does: A is a.
Area areaOf(const std::string& path);

// A name the listing leaves out and requests may not use: dot-files, computer
// litter, files still being received, the save files of a note in progress.
bool hiddenName(const std::string& name);

// The file name of an upload, from what the browser sent (which may be a whole
// path): the last part of it, if that is a name a file may have here. "" if not.
std::string uploadName(const std::string& sent);

// The name a file uploaded to the notes is stored under: .rtf and .md as they
// are, .txt as .md (the app turns .md files into notes, see
// storage::convertMarkdownNotes). "" if the file cannot be a note.
std::string noteUploadName(const std::string& name);
// The note's name: the file name without its extension.
std::string noteBaseName(const std::string& fileName);
// The file name a note is renamed to: what was asked for (with or without the
// extension), held to the names a note may have, with the extension the note's
// file has now. "" if nothing usable is left, or the file is not a note's.
std::string noteRenameName(const std::string& currentFileName, const std::string& wanted);

// Whether `path` is `dir` itself or somewhere under it, as the card compares
// names: a folder cannot be moved into itself.
bool isOrUnder(const std::string& path, const std::string& dir);

// path + "/" + name, with one slash.
std::string join(const std::string& dir, const std::string& name);
// The folder a path is in ("/" for a name in the root), and its last name.
std::string parentOf(const std::string& path);
std::string nameOf(const std::string& path);

// A note's text arriving from a browser (the editor in the page), a piece at a
// time: keeps what a note may hold (see RichText.h) and drops the rest. A kind
// code stays only as the first byte of a paragraph, style codes and tabs
// anywhere; carriage returns, NULs and other control characters go.
class NoteTextFilter {
 public:
  // Filters n bytes from `in` to `out` (which may be `in` itself); returns how
  // many were kept.
  size_t feed(const char* in, size_t n, char* out);

 private:
  bool lineStart_ = true;
};

// A JSON string, quotes included.
std::string jsonString(const std::string& s);
// One entry of a listing: {"n":name,"d":0|1,"s":size}
std::string jsonEntry(const std::string& name, bool isDir, uint64_t size);

const char* contentType(const std::string& name);
// Content-Disposition for a download, with the name in both the plain and the
// UTF-8 form.
std::string contentDisposition(const std::string& name);

// The page the browser shows: one HTML document, scripts and styles included.
extern const char kPage[];

}  // namespace xcore::share
