#!/usr/bin/env python3
"""Compile the production /move and /download handlers with host doubles.

/move must refuse a destination file path that is protected even when the
destination folder itself is not (e.g. /koreader.json -> /.crosspoint).
/download must not put its 4 KB chunk on the loop-task stack, and must answer
503 (before any 200 header) when the heap buffer cannot be allocated.
"""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
WEB = ROOT / "src/network/CrossPointWebServer.cpp"


def function(text, signature):
    start = text.index(signature)
    return text[start:text.index("\n}", start) + 2] + "\n"


source = WEB.read_text()
methods = function(source, "void CrossPointWebServer::handleMove() const {")
methods += function(source, "void CrossPointWebServer::handleDownload() const {")

code = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <string>
#define LOG_ERR(...) ((void)0)
#define LOG_DBG(...) ((void)0)
struct String : std::string {
  using std::string::string;
  String(const std::string& s) : std::string(s) {}
  bool isEmpty() const { return empty(); }
  bool endsWith(const char* s) const { return size() >= strlen(s) && compare(size() - strlen(s), npos, s) == 0; }
  int lastIndexOf(char c) const { return static_cast<int>(rfind(c)); }
  String substring(int from) const { return String(substr(from)); }
};
String normalizeWebPath(const String& p) { return p; }
// Mirrors protectedpaths::isSensitivePath: the store folder itself is not sensitive, its files are.
bool isProtectedPath(const String& p) { return p.rfind("/.crosspoint/", 0) == 0; }
bool isEpubFile(const String& p) { return p.endsWith(".epub"); }

std::map<std::string, std::string> files;  // path -> content; "" key suffix "/" = folder
int openFiles = 0;
struct HalFile {
  std::string path;
  size_t pos = 0;
  bool open = false;
  explicit operator bool() const { return open; }
  bool isDirectory() const { return files[path] == "<dir>"; }
  void close() { if (open) { open = false; --openFiles; } }
  bool getName(char* out, size_t n) const { snprintf(out, n, "%s", path.substr(path.rfind('/') + 1).c_str()); return true; }
  size_t size() const { return files[path].size(); }
  bool available() const { return pos < files[path].size(); }
  int read(uint8_t* out, size_t n) {
    const std::string& d = files[path];
    n = std::min(n, d.size() - pos);
    memcpy(out, d.data() + pos, n);
    pos += n;
    return static_cast<int>(n);
  }
};
struct {
  bool exists(const char* p) { return files.count(p) != 0; }
  HalFile open(const char* p) { ++openFiles; return HalFile{p, 0, true}; }
} Storage;
namespace BookMoveUtils {
enum class RenameMigrationResult { Renamed, InvalidBookType, DestinationStateExists, RolledBack, KeepRenamed };
RenameMigrationResult renameFilePreservingBookState(const char* from, const char* to) {
  files[to] = files[from];
  files.erase(from);
  return RenameMigrationResult::Renamed;
}
}  // namespace BookMoveUtils
namespace ImageFolderIndex { void invalidateForPath(const char*) {} }
struct { void markRegistryDirtyForPath(const char*) {} } sdFontSystem;
bool failAlloc = false;
template <class T>
std::unique_ptr<T> makeUniqueNoThrow(size_t n) {
  if (failAlloc) return nullptr;
  return std::unique_ptr<T>(new (std::nothrow) std::remove_extent_t<T>[n]);
}
struct NetworkClient {
  std::string* sink;
  size_t write(const uint8_t* p, size_t n) { sink->append(reinterpret_cast<const char*>(p), n); return n; }
  void clear() {}
};
struct Server {
  std::map<std::string, String> args;
  int status = 0;
  std::string body;
  bool hasArg(const char* k) { return args.count(k) != 0; }
  String arg(const char* k) { return args[k]; }
  void send(int s, const char*, const char*) { assert(status == 0); status = s; }
  void setContentLength(size_t) {}
  void sendHeader(const char*, const std::string&) {}
  NetworkClient client() { return NetworkClient{&body}; }
};
class CrossPointWebServer {
 public:
  std::unique_ptr<Server> server = std::make_unique<Server>();
  void handleMove() const;
  void handleDownload() const;
};
''' + methods + r'''
int main() {
  CrossPointWebServer web;
  auto reset = [&] { web.server = std::make_unique<Server>(); };

  // /move into the credential-store folder: the folder passes, the file path must not.
  files = {{"/koreader.json", "{}"}, {"/.crosspoint", "<dir>"}, {"/Books", "<dir>"}};
  web.server->args = {{"path", "/koreader.json"}, {"dest", "/.crosspoint"}};
  web.handleMove();
  assert(web.server->status == 403);
  assert(files.count("/koreader.json") && !files.count("/.crosspoint/koreader.json"));
  assert(openFiles == 0);
  // An ordinary move still works.
  reset();
  web.server->args = {{"path", "/koreader.json"}, {"dest", "/Books"}};
  web.handleMove();
  assert(web.server->status == 200 && files.count("/Books/koreader.json"));

  // /download streams the whole file across several 4 KB chunks.
  reset();
  std::string book(10000, 'b');
  files = {{"/Books/a.epub", book}};
  web.server->args = {{"path", "/Books/a.epub"}};
  web.handleDownload();
  assert(web.server->status == 200 && web.server->body == book && openFiles == 0);
  // Out of memory: 503 before any 200 header, file closed.
  reset();
  failAlloc = true;
  web.server->args = {{"path", "/Books/a.epub"}};
  web.handleDownload();
  assert(web.server->status == 503 && web.server->body.empty() && openFiles == 0);
  return 0;
}
'''

with tempfile.TemporaryDirectory() as directory:
    path = Path(directory)
    (path / "test.cpp").write_text(code)
    subprocess.run([os.environ.get("CXX", "c++"), "-std=c++20", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
                    str(path / "test.cpp"), "-o", str(path / "test")], check=True)
    subprocess.run([str(path / "test")], check=True, timeout=10)
print("web move/download regression passed")
