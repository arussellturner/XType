#!/usr/bin/env python3
"""Runs the file-sharing page's note editor in a real (headless) Google Chrome.

The page (lib/xcore/src/FileSharePage.cpp) is served from this script, which
also stands in for the device: it hands out notes as the device holds them
(text with the codes of RichText.h) and records what the editor saves. A driver
script added to the page opens notes, types, presses the formatting buttons and
saves, the way a person would, and reports what was saved.

Two things are checked:
  - every note given goes back exactly as it came when saved untouched;
  - each edit, made with Chrome's own editing, is saved as the note it looks like.

Usage: tests/host/share_page_chrome.py [--notes DIR] [--device URL] [--shot FILE]
  --notes DIR   also round-trip every file in DIR (each a note's text as the
                device sends it: GET /api/note). Their contents are not printed.
  --device URL  run the edits against a device that is sharing (http://192.168.x.x):
                Chrome's requests are passed on to it, so what is checked is what
                the device then holds. Only notes this script makes on the device
                (named "XType share selftest ...") are opened or written, and
                they are deleted afterwards.
  --shot FILE   save a picture of a note open in the editor, and stop.
"""
import http.server
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
CHROME = "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"
PORT = 8765


def K(n):
    return chr(n)


def S(bits):
    return chr(16 | bits)


def page_html():
    src = (ROOT / "lib/xcore/src/FileSharePage.cpp").read_text(encoding="utf-8")
    return src[src.index('R"PAGE(') + 7 : src.index(')PAGE"')]


# Notes that go through untouched, besides any given with --notes.
ROUND_TRIPS = {
    "empty": "",
    "one line": "one line",
    "trailing newline": "ends with a newline\n",
    "blank lines": "\n\nafter two blank lines\n\n",
    "spaces": "  two leading,  two inner, two trailing  ",
    "tab": "tab\there",
    "unicode": "caf\u00e9 \u2014 \u201cquotes\u201d \U0001F642 and a\u00a0no-break space",
    "markup characters": "a < b & c > d <b>not bold</b> &amp;",
    "headings": K(1) + "One\n" + K(2) + "Two\n" + K(3) + "Three\nbody",
    "lists": K(4) + "bullet\n" + K(4) + "bullet two\n" + K(5) + "first\n" + K(5) + "second\n" + K(4) + "bullet again",
    "empty items": K(4) + "\n" + K(5) + "\n" + K(6) + "\n" + K(1) + "\nplain",
    "rules": "before\n" + K(7) + "\n" + K(7) + "\nafter",
    "quote": K(6) + "quoted\n" + K(6) + S(2) + "italic quote\nplain",
    "styles": "".join("x" + S(b) + "styled" + S(0) + "y " for b in range(1, 16)),
    "style to line end": S(1) + "bold to the end\nplain " + S(6) + "italic underline",
    "everything": K(1) + "Title\nPlain " + S(1) + "bold" + S(3) + " both" + S(0) + " plain\n\n" + K(4) + "one\n" + K(4)
    + "two " + S(8) + "code" + S(0) + "\n" + K(5) + "first\n" + K(6) + "quoted\n" + K(7) + "\n" + S(4) + "underlined",
}

# Edits: a note to start from, what to do in it, and the note it must then be.
# The steps are run by the driver below (see its `steps`).
EDITS = [
    ("type at the end", "hello world", [["caretEnd"], ["type", " more"]], "hello world more"),
    ("type at the start", "world", [["caretStart"], ["type", "hello "]], "hello world"),
    ("new paragraph", "hello", [["caretEnd"], ["enter"], ["type", "second"]], "hello\nsecond"),
    ("two new paragraphs", "hello", [["caretEnd"], ["enter"], ["enter"], ["type", "third"]], "hello\n\nthird"),
    ("split a paragraph", "helloworld", [["caret", 5], ["enter"]], "hello\nworld"),
    ("join two paragraphs", "hello\nworld", [["caretStartOf", 1], ["backspace"]], "helloworld"),
    ("type into an empty note", "", [["caretEnd"], ["type", "first words"]], "first words"),
    ("delete everything", "one\ntwo", [["selectAll"], ["backspace"]], ""),
    ("bold a word", "hello world", [["select", 6, 11], ["button", "Bold"]], "hello " + S(1) + "world"),
    ("bold then more plain", "hello world", [["select", 0, 5], ["button", "Bold"]], S(1) + "hello" + S(0) + " world"),
    ("italic a word", "hello world", [["select", 6, 11], ["button", "Italic"]], "hello " + S(2) + "world"),
    ("underline a word", "hello world", [["select", 6, 11], ["button", "Underline"]], "hello " + S(4) + "world"),
    ("bold and italic", "hello world", [["select", 6, 11], ["button", "Bold"], ["button", "Italic"]], "hello " + S(3) + "world"),
    ("un-bold", "hello " + S(1) + "world", [["selectAll"], ["button", "Bold"], ["button", "Bold"]], "hello world"),
    ("code a word", "run make now", [["select", 4, 8], ["button", "Code"]], "run " + S(8) + "make" + S(0) + " now"),
    ("un-code", "run " + S(8) + "make" + S(0) + " now", [["caretIn", "code", 2], ["button", "Code"]], "run make now"),
    ("heading 1", "Title\nbody", [["caret", 2], ["button", "Heading 1"]], K(1) + "Title\nbody"),
    ("heading 2", "Title\nbody", [["caret", 2], ["button", "Heading 2"]], K(2) + "Title\nbody"),
    ("heading 3", "Title\nbody", [["caret", 2], ["button", "Heading 3"]], K(3) + "Title\nbody"),
    ("heading back to plain", K(1) + "Title\nbody", [["caret", 2], ["button", "Plain paragraph"]], "Title\nbody"),
    ("paragraph after a heading is plain", K(1) + "Title", [["caretEnd"], ["enter"], ["type", "body"]], K(1) + "Title\nbody"),
    ("bullet", "item\nbody", [["caret", 2], ["button", "Bullet list"]], K(4) + "item\nbody"),
    ("second bullet", K(4) + "one", [["caretEnd"], ["enter"], ["type", "two"]], K(4) + "one\n" + K(4) + "two"),
    ("bullet back to plain", K(4) + "one\n" + K(4) + "two", [["caret", 1], ["button", "Plain paragraph"]], "one\n" + K(4) + "two"),
    ("bullet off with its own button", K(4) + "one", [["caret", 1], ["button", "Bullet list"]], "one"),
    ("numbered", "item\nbody", [["caret", 2], ["button", "Numbered list"]], K(5) + "item\nbody"),
    ("second numbered", K(5) + "one", [["caretEnd"], ["enter"], ["type", "two"]], K(5) + "one\n" + K(5) + "two"),
    ("bullets to numbers", K(4) + "one", [["caret", 1], ["button", "Numbered list"]], K(5) + "one"),
    ("quote", "said\nbody", [["caret", 2], ["button", "Quote"]], K(6) + "said\nbody"),
    ("quote back to plain", K(6) + "said\nbody", [["caret", 2], ["button", "Plain paragraph"]], "said\nbody"),
    ("rule", "above", [["caretEnd"], ["button", "Rule"], ["type", "below"]], "above\n" + K(7) + "\nbelow"),
    ("paste is text only", "a ", [["caretEnd"], ["paste", "pasted", "<b>pasted</b><script>x()</script>"]], "a pasted"),
    ("paste of several lines", "a", [["caretEnd"], ["paste", " b\nc\nd", ""]], "a b\nc\nd"),
    ("spaces survive typing", "a", [["caretEnd"], ["type", "  b  "]], "a  b  "),
    ("typing after bold stays as it looks", S(1) + "bold", [["caretEnd"], ["type", " more"]], S(1) + "bold more"),
    ("sans-serif is a way of showing, not part of the note", K(1) + "Title\n" + S(1) + "bold" + S(0) + " text",
     [["button", "Show in sans-serif"], ["caretEnd"], ["type", "!"], ["button", "Show in serif"]],
     K(1) + "Title\n" + S(1) + "bold" + S(0) + " text!"),
]

DRIVER = r"""
(async function () {
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  const $ = (id) => document.getElementById(id);
  const doc = $('doc');
  window.confirm = () => true;
  const until = async (fn, what) => {
    for (let i = 0; i < 200; i++) { if (fn()) return; await wait(10); }
    throw new Error('timed out waiting for ' + what);
  };
  const sel = () => window.getSelection();
  const setRange = (r) => { sel().removeAllRanges(); sel().addRange(r); };
  // The text node and offset at a character position within the whole note.
  const locate = (root, pos) => {
    const w = document.createTreeWalker(root, NodeFilter.SHOW_TEXT);
    let n, last = null;
    while ((n = w.nextNode())) { last = n; if (pos <= n.nodeValue.length) return [n, pos]; pos -= n.nodeValue.length; }
    return last ? [last, last.nodeValue.length] : [root, 0];
  };
  const caretAt = (root, pos) => { const [n, o] = locate(root, pos); const r = document.createRange(); r.setStart(n, o); r.collapse(true); setRange(r); };
  const steps = {
    caretEnd() { const r = document.createRange(); r.selectNodeContents(doc); r.collapse(false); setRange(r); },
    caretStart() { caretAt(doc, 0); },
    caret(pos) { caretAt(doc.firstElementChild || doc, pos); },
    caretStartOf(i) { caretAt(doc.children[i], 0); },
    caretIn(tag, pos) { caretAt(doc.querySelector(tag), pos); },
    select(a, b) { const [n1, o1] = locate(doc, a), [n2, o2] = locate(doc, b); const r = document.createRange(); r.setStart(n1, o1); r.setEnd(n2, o2); setRange(r); },
    selectAll() { const r = document.createRange(); r.selectNodeContents(doc); setRange(r); },
    type(text) { document.execCommand('insertText', false, text); },
    enter() { document.execCommand('insertParagraph'); },
    backspace() { document.execCommand('delete'); },
    button(name) { const b = [...$('et').children].find((x) => x.getAttribute('aria-label') === name); if (!b) throw new Error('no button ' + name); b.click(); },
    paste(text, html) {
      const dt = new DataTransfer(); dt.setData('text/plain', text); if (html) dt.setData('text/html', html);
      doc.dispatchEvent(new ClipboardEvent('paste', { clipboardData: dt, bubbles: true, cancelable: true }));
    },
  };
  const results = [];
  try {
    await until(() => $('list').children.length > 1, 'the list');
    const plan = await (await fetch('/__plan')).json();
    for (const job of plan) {
      const row = [...$('list').children].find((li) => li.firstChild.textContent === job.file);
      if (!row) throw new Error('no row for ' + job.file);
      row.firstChild.click();
      await until(() => !$('ev').hidden && $('en').textContent === job.file.replace(/\.rtf$/, ''), 'the note to open');
      doc.focus();
      let error = null;
      try { for (const [name, ...args] of job.steps) { steps[name](...args); await wait(0); } } catch (e) { error = String(e); }
      const html = doc.innerHTML;
      $('es').click();
      await until(() => /Saved|Not saved/.test($('msg').textContent), 'the save');
      results.push({ file: job.file, html, error, message: $('msg').textContent, focused: document.hasFocus() });
      $('ex').click();
      await until(() => $('ev').hidden && $('list').children.length > 1, 'the list again');
    }
  } catch (e) {
    results.push({ fatal: String(e && e.stack || e) });
  }
  await fetch('/__result', { method: 'POST', body: JSON.stringify(results) });
})();
"""


MARK = "XType share selftest"  # the only notes touched on a real device
NOTES_DIR = "/XType/notes/"


def device_request(base, method, path, data=None, headers=None):
    req = urllib.request.Request(base + path, data=data, method=method, headers=headers or {})
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            return resp.status, resp.read(), resp.headers.get("Content-Type", "text/plain")
    except urllib.error.HTTPError as e:
        return e.code, e.read(), e.headers.get("Content-Type", "text/plain")


def device_put(base, name, text):
    """Makes (or rewrites) a self-test note on the device with the given text."""
    assert MARK in name
    quoted = urllib.parse.quote(NOTES_DIR + name, safe="")
    boundary = "----xtypeharness"

    def multipart(filename, content):
        return (f'--{boundary}\r\nContent-Disposition: form-data; name="f"; filename="{filename}"\r\n\r\n'.encode()
                + content + f"\r\n--{boundary}--\r\n".encode())

    headers = {"Content-Type": "multipart/form-data; boundary=" + boundary}
    status, _, _ = device_request(base, "POST", "/api/upload?dir=" + urllib.parse.quote("/XType/notes", safe=""),
                                  multipart(name, b"{\\rtf1\\ansi stub\\par}"), headers)
    assert status == 200, f"could not make {name} on the device ({status})"
    status, body, _ = device_request(base, "POST", "/api/note?path=" + quoted, multipart("note.txt", text.encode("utf-8")), headers)
    assert status == 200, f"could not write {name} on the device ({status} {body!r})"


# Opens the first note and leaves it open.
HOLD_DRIVER = r"""
(async function () {
  const wait = (ms) => new Promise((r) => setTimeout(r, ms));
  for (let i = 0; i < 200 && !document.querySelector('#list button.o'); i++) await wait(10);
  document.querySelector('#list button.o').click();
})();
"""


class Device:
    """What the driver's page talks to: notes by file name, and what was saved."""

    def __init__(self):
        self.notes = {}
        self.saved = {}
        self.plan = []
        self.results = None
        self.done = threading.Event()
        self.proxy = None  # a real device's address: requests are passed on to it
        self.hold = False  # open the first note and stay there (for a picture)


def make_handler(dev):
    class Handler(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def send(self, code, body=b"", ctype="text/plain; charset=utf-8"):
            if isinstance(body, str):
                body = body.encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def note_name(self, query):
            path = urllib.parse.parse_qs(query).get("path", [""])[0]
            return path.rsplit("/", 1)[-1]

        def pass_on(self, method, body=None):
            """Hands a request for one of this script's own notes to the device."""
            url = urllib.parse.urlparse(self.path)
            if url.path != "/api/ping" and MARK not in self.note_name(url.query):
                return self.send(403, "Not one of the test's own notes.")
            headers = {"Content-Type": self.headers["Content-Type"]} if self.headers.get("Content-Type") else {}
            status, data, ctype = device_request(dev.proxy, method, self.path, body, headers)
            return self.send(status, data, ctype)

        def do_GET(self):
            url = urllib.parse.urlparse(self.path)
            if url.path == "/":
                driver = HOLD_DRIVER if dev.hold else DRIVER
                html = page_html().replace("</body>", "<script>" + driver + "</script></body>")
                return self.send(200, html, "text/html; charset=utf-8")
            if dev.proxy and url.path == "/api/list":
                status, data, _ = device_request(dev.proxy, "GET", self.path)
                listing = json.loads(data)
                listing["entries"] = [e for e in listing["entries"] if MARK in e["n"]]
                return self.send(status, json.dumps(listing), "application/json")
            if dev.proxy and url.path in ("/api/note", "/api/ping"):
                return self.pass_on("GET")
            if url.path == "/api/list":
                entries = [{"n": name, "d": 0, "s": len(text.encode("utf-8"))} for name, text in dev.notes.items()]
                return self.send(200, json.dumps({"dir": "/XType/notes", "entries": entries}), "application/json")
            if url.path == "/api/note":
                name = self.note_name(url.query)
                if name not in dev.notes:
                    return self.send(404, "That note is no longer on the card.")
                return self.send(200, dev.notes[name])
            if url.path == "/api/ping":
                return self.send(204)
            if url.path == "/__plan":
                return self.send(200, json.dumps(dev.plan), "application/json")
            return self.send(404, "Nothing here.")

        def do_POST(self):
            url = urllib.parse.urlparse(self.path)
            body = self.rfile.read(int(self.headers.get("Content-Length", "0")))
            if dev.proxy and url.path == "/api/note":
                return self.pass_on("POST", body)
            if url.path == "/api/note":
                boundary = re.search(r"boundary=(.+)", self.headers.get("Content-Type", "")).group(1).encode()
                part = body.split(b"--" + boundary)[1]
                content = part[part.index(b"\r\n\r\n") + 4 :]
                assert content.endswith(b"\r\n")
                dev.saved[self.note_name(url.query)] = content[:-2].decode("utf-8")
                return self.send(200, "ok")
            if url.path == "/__result":
                dev.results = json.loads(body.decode("utf-8"))
                self.send(200, "ok")
                dev.done.set()
                return
            return self.send(404, "Nothing here.")

    return Handler


def canonical(text):
    """A note's text with the codes that change nothing left out: per paragraph
    its kind and each character with the style it is in."""
    out = []
    for line in text.split("\n"):
        kind = 0
        if line and 1 <= ord(line[0]) <= 7:
            kind = ord(line[0])
            line = line[1:]
        style = 0
        chars = []
        for ch in line:
            c = ord(ch)
            if 16 <= c <= 31:
                style = c & 15
            elif c >= 32 or c == 9:
                chars.append((ch, style))
        out.append((kind, tuple(chars) if kind != 7 else ()))
    return out


def show(text):
    return json.dumps(text)


def run_chrome(dev, extra_args, wait_for_result=True):
    server = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), make_handler(dev))
    threading.Thread(target=server.serve_forever, daemon=True).start()
    profile = tempfile.mkdtemp(prefix="xtype-chrome-")
    chrome = subprocess.Popen(
        [CHROME, "--headless=new", "--disable-gpu", "--no-sandbox", "--no-first-run", f"--user-data-dir={profile}",
         *extra_args, f"http://127.0.0.1:{PORT}/"],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )
    if wait_for_result:
        finished = dev.done.wait(timeout=240)
        time.sleep(0.2)
        chrome.terminate()
    else:
        finished = chrome.wait(timeout=60) == 0
    server.shutdown()
    return finished


def main():
    def option(name):
        return sys.argv[sys.argv.index(name) + 1] if name in sys.argv else None

    dev = Device()
    if option("--shot"):
        dev.hold = True
        dev.notes = {"Morning pages.rtf": ROUND_TRIPS["everything"]}
        run_chrome(dev, ["--hide-scrollbars", "--window-size=900,760", "--virtual-time-budget=4000",
                         "--screenshot=" + option("--shot")], wait_for_result=False)
        print("saved", option("--shot"))
        return 0

    extra = {}
    if option("--notes"):
        for f in sorted(Path(option("--notes")).iterdir()):
            if f.is_file():
                extra[f.name] = f.read_text(encoding="utf-8")
    dev.proxy = option("--device")

    jobs = []  # (label, file, start text, expected text or None for "as it came", steps, private)
    if dev.proxy:
        for i, (label, text, steps, want) in enumerate(EDITS):
            jobs.append((f"on the device: {label}", f"{MARK} e{i:02d}.rtf", text, want, steps, False))
        jobs.append(("on the device: untouched", f"{MARK} rt.rtf", ROUND_TRIPS["everything"], None, [], False))
    else:
        for i, (label, text) in enumerate(ROUND_TRIPS.items()):
            jobs.append((f"untouched: {label}", f"rt{i:02d}.rtf", text, None, [], False))
        for i, (label, text) in enumerate(extra.items()):
            jobs.append((f"untouched: real note {i + 1}", f"real{i:02d}.rtf", text, None, [], True))
        for i, (label, text, steps, want) in enumerate(EDITS):
            jobs.append((f"edit: {label}", f"ed{i:02d}.rtf", text, want, steps, False))
    for _, file, text, _, steps, _ in jobs:
        if dev.proxy:
            device_put(dev.proxy, file, text)
        else:
            dev.notes[file] = text
        dev.plan.append({"file": file, "steps": steps})

    try:
        finished = run_chrome(dev, ["--remote-debugging-port=0"])
        if dev.proxy:
            # What the device holds now is what was saved.
            for _, file, _, _, _, _ in jobs:
                status, data, _ = device_request(dev.proxy, "GET", "/api/note?path=" + urllib.parse.quote(NOTES_DIR + file, safe=""))
                if status == 200:
                    dev.saved[file] = data.decode("utf-8")
    finally:
        if dev.proxy:
            left = 0
            for _, file, _, _, _, _ in jobs:
                status, _, _ = device_request(dev.proxy, "POST", "/api/delete?path=" + urllib.parse.quote(NOTES_DIR + file, safe=""))
                left += status != 200
            print("the test's notes are removed from the device" if not left else f"WARNING: {left} test notes could not be removed")
    if not finished:
        print("FAIL: Chrome did not report back")
        return 1

    by_file = {r.get("file"): r for r in dev.results if "file" in r}
    failures = 0
    for r in dev.results:
        if "fatal" in r:
            print("FAIL: the driver stopped:", r["fatal"])
            failures += 1
    for label, file, text, want, steps, private in jobs:
        r = by_file.get(file)
        got = dev.saved.get(file)
        if r is None or got is None:
            print(f"FAIL {label}: not run" if r is None else f"FAIL {label}: nothing saved ({r.get('message')})")
            failures += 1
            continue
        if r.get("error") or "Saved" not in r.get("message", ""):
            print(f"FAIL {label}: {r.get('error') or r.get('message')}")
            failures += 1
            continue
        if want is None:
            ok = got == text or canonical(got) == canonical(text)
            exact = got == text
        else:
            ok = canonical(got) == canonical(want)
            exact = got == want
        if ok:
            print(f"PASS {label}" + ("" if exact else "  (same note, codes placed differently)"))
        else:
            failures += 1
            if private:
                print(f"FAIL {label}: saved text differs from the note ({len(text)} -> {len(got)} characters)")
            else:
                print(f"FAIL {label}\n     start {show(text)}\n     want  {show(want if want is not None else text)}\n     got   {show(got)}\n     html  {r['html']}")
    print(f"{len(jobs) - failures} of {len(jobs)} passed" + ("" if failures else ": ALL PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
