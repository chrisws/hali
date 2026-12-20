// This file is part of Hali
//
// Copyright(C) 2026 Chris Warren-Smith.
//
// This program is distributed under the terms of the GPL v2.0
// Download the GNU Public License (GPL) from www.gnu.org
//

#include <algorithm>
#include <cmath>
#include <string>
#include <cctype>
#include <utility>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <ctime>
#include <sys/stat.h>
#include <unistd.h>

#include "curl.h"
#include "util/logging.h"

//
// Audit log — appends a line to the curl log file for each request.
//
static std::string g_curl_log_path;

void curl_set_log_path(const std::string &path) {
  g_curl_log_path = path;
}

static void curl_log(const std::string &url, long http_code, int64_t bytes, const std::string &status) {
  if (g_curl_log_path.empty()) return;
  // Ensure parent directory exists (.hali/)
  {
    std::string dir = g_curl_log_path.substr(0, g_curl_log_path.rfind('/'));
    mkdir(dir.c_str(), 0755);
  }
  // Timestamp: YYYYMMDD HH:MM:SS
  std::time_t t = std::time(nullptr);
  std::tm *lt = std::localtime(&t);
  char ts[32] = {};
  if (lt) {
    std::strftime(ts, sizeof(ts), "%Y%m%d %H:%M:%S", lt);
  }
  std::ofstream f(g_curl_log_path, std::ios::app);
  if (!f) return;
  f << ts << "  " << url << "  " << http_code << "  " << bytes << "  " << status << "\n";
}

//
// TOOL:CURL
//
static size_t curl_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
  size_t total = size * nmemb;
  std::string *body = static_cast<std::string*>(userdata);
  body->append(ptr, total);
  return total;
}

//
// html_to_text — strip HTML for cleaner TOOL:CURL context
//
// Lightweight HTML→plain-text conversion:
//   • Drops <head>, <script>, <style> blocks entirely.
//   • Inserts newlines at block-level tags (p, div, br, li, h1-h6 …).
//   • Strips all remaining tags.
//   • Decodes common named & numeric HTML entities.
//   • Collapses whitespace runs; caps consecutive blank lines at 2.
//
static std::string html_to_text(const std::string &html) {
  std::string s = html;

  // 1. Remove <head>…</head>
  {
    std::string lo = s;
    std::ranges::transform(lo, lo.begin(), ::tolower);
    auto p0 = lo.find("<head");
    auto p1 = lo.find("</head>");
    if (p0 != std::string::npos && p1 != std::string::npos)
      s.erase(p0, p1 + 7 - p0);
  }

  // 2. Remove <script>…</script> and <style>…</style>
  for (const char *tag : {"script", "style"}) {
    std::string open  = std::string("<") + tag;
    std::string close = std::string("</") + tag + ">";
    std::string lo = s;
    std::ranges::transform(lo, lo.begin(), ::tolower);
    for (;;) {
      auto p0 = lo.find(open);
      if (p0 == std::string::npos) break;
      auto p1 = lo.find(close, p0);
      if (p1 == std::string::npos) { s.erase(p0); lo.erase(p0); break; }
      s.erase(p0, p1 + close.size() - p0);
      lo.erase(p0, p1 + close.size() - p0);
    }
  }

  // 3. Replace block-level tags with '\n' before stripping all tags.
  static const char *const BLOCK[] = {
    "p","div","br","li","tr","h1","h2","h3","h4","h5","h6",
    "article","section","header","footer","nav","main", nullptr
  };
  {
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
      if (s[i] != '<') { out += s[i++]; continue; }
      auto ce = s.find('>', i);
      if (ce == std::string::npos) { out += s[i++]; continue; }
      std::string inner = s.substr(i + 1, ce - i - 1);
      size_t sp = inner.find_first_of(" \t/\r\n");
      std::string name = (sp != std::string::npos) ? inner.substr(0, sp) : inner;
      std::ranges::transform(name, name.begin(), ::tolower);
      for (int k = 0; BLOCK[k]; ++k) {
        if (name == BLOCK[k]) {
          out += '\n'; break;
        }
      }
      i = ce + 1;
    }
    s = out;
  }

  // 4. Strip all remaining tags.
  {
    std::string out; out.reserve(s.size());
    bool in_tag = false;
    for (char c : s) {
      if (c == '<')  { in_tag = true;  continue; }
      if (c == '>')  { in_tag = false; continue; }
      if (!in_tag)     out += c;
    }
    s = out;
  }

  // 5. Decode common HTML entities.
  static const std::pair<const char*, const char*> ENT[] = {
    {"&amp;","&"},{"&lt;","<"},{"&gt;",">"},{"&quot;","\""},
    {"&apos;","'"},{"&nbsp;"," "},{"&mdash;","—"},{"&ndash;","–"},
    {"&hellip;","…"},{"&#39;","'"},{"&#34;","\""},
    {nullptr,nullptr}
  };
  for (int k = 0; ENT[k].first; ++k) {
    std::string e = ENT[k].first, r = ENT[k].second;
    size_t pos = 0;
    while ((pos = s.find(e, pos)) != std::string::npos)
      { s.replace(pos, e.size(), r); pos += r.size(); }
  }
  // Numeric entities &#NNN; and &#xHHH;
  {
    std::string out; out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
      if (s[i]=='&' && i+2<s.size() && s[i+1]=='#') {
        size_t semi = s.find(';', i+2);
        if (semi != std::string::npos && semi-i < 10) {
          std::string num = s.substr(i+2, semi-i-2);
          try {
            uint32_t cp = (num[0]=='x'||num[0]=='X')
              ? (uint32_t)std::stoul(num.substr(1),nullptr,16)
              : (uint32_t)std::stoul(num);
            if      (cp < 0x80)  { out += (char)cp; }
            else if (cp < 0x800) { out += (char)(0xC0|(cp>>6)); out += (char)(0x80|(cp&0x3F)); }
            else                 { out += (char)(0xE0|(cp>>12)); out += (char)(0x80|((cp>>6)&0x3F)); out += (char)(0x80|(cp&0x3F)); }
            i = semi+1; continue;
          } catch (...) {}
        }
      }
      out += s[i++];
    }
    s = out;
  }

  // 6. Collapse whitespace; cap blank lines at 2.
  {
    std::string out; out.reserve(s.size());
    int nl_run = 0; bool last_sp = false;
    for (char c : s) {
      if (c == '\r') continue;
      if (c == '\t') c = ' ';
      if (c == '\n') { ++nl_run; last_sp=false; if (nl_run<=2) out+='\n'; continue; }
      nl_run = 0;
      if (c == ' ') { if (!last_sp) { out+=' '; last_sp=true; } continue; }
      last_sp = false; out += c;
    }
    size_t f = out.find_first_not_of(" \n");
    size_t l = out.find_last_not_of(" \n");
    s = (f == std::string::npos) ? "" : out.substr(f, l-f+1);
  }
  return s;
}

//
// is_blocked_url — reject private, link-local, and loopback addresses
//
static bool is_blocked_url(const std::string &url) {
  // Extract host from URL (scheme://host[:port]/path)
  auto scheme_end = url.find("://");
  if (scheme_end == std::string::npos) return false;
  auto host_start = scheme_end + 3;
  std::string host;
  if (host_start < url.size() && url[host_start] == '[') {
    // IPv6 bracket notation: [::1] or [fe80::1]
    auto close = url.find(']', host_start);
    if (close == std::string::npos) return false;
    host = url.substr(host_start, close - host_start + 1);
  } else {
    auto host_end = url.find_first_of("/:", host_start);
    if (host_end == std::string::npos) host_end = url.size();
    host = url.substr(host_start, host_end - host_start);
  }

  // Block localhost
  if (host == "localhost") return true;

  // Strip brackets for IPv6 comparison
  std::string bare_host = host;
  if (!bare_host.empty() && bare_host.front() == '[' && bare_host.back() == ']') {
    bare_host = bare_host.substr(1, bare_host.size() - 2);
  }

  // Block IPv6 loopback and link-local
  if (bare_host == "::1") return true;
  if (bare_host.rfind("fe80", 0) == 0 || bare_host.rfind("FE80", 0) == 0) return true;

  // IPv4 range checks
  if (host.find('.') != std::string::npos) {
    // 127.x.x.x (loopback)
    if (host.rfind("127.", 0) == 0) return true;
    // 10.x.x.x (private)
    if (host.rfind("10.", 0) == 0) return true;
    // 192.168.x.x (private)
    if (host.rfind("192.168.", 0) == 0) return true;
    // 169.254.x.x (link-local)
    if (host.rfind("169.254.", 0) == 0) return true;
    // 172.16.x.x - 172.31.x.x (private)
    if (host.rfind("172.", 0) == 0) {
      auto dot = host.find('.', 4);
      if (dot != std::string::npos) {
        int second = 0;
        try { second = std::stoi(host.substr(4, dot - 4)); } catch (...) {}
        if (second >= 16 && second <= 31) return true;
      }
    }
  }

  return false;
}

std::string tool_curl(const std::string &url) {
  if (url.empty()) return "ERROR: TOOL:CURL requires a URL argument";
  if (is_blocked_url(url)) return "ERROR: URL blocked (private/link-local/loopback)";
  CURL *curl = curl_easy_init();
  if (!curl) return "ERROR: curl_easy_init failed";
  std::string body;
  body.reserve(4096);
  curl_set_opts(curl, 30L);
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);

  CURLcode res = curl_easy_perform(curl);
  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

  // Query content-type before cleanup (pointer is only valid while handle lives).
  char *ct_raw = nullptr;
  curl_easy_getinfo(curl, CURLINFO_CONTENT_TYPE, &ct_raw);
  std::string content_type = ct_raw ? ct_raw : "";
  std::ranges::transform(content_type, content_type.begin(), ::tolower);
  curl_easy_cleanup(curl);
  if (res != CURLE_OK) {
    curl_log(url, http_code, 0, "FAIL:" + std::string(curl_easy_strerror(res)));
    return std::string("ERROR: curl: ") + curl_easy_strerror(res);
  }
  if (http_code >= 400) {
    curl_log(url, http_code, 0, "HTTP_ERROR");
    return "ERROR: HTTP " + std::to_string(http_code) + " from " + url;
  }
  curl_log(url, http_code, (int64_t)body.size(), "OK");
  if (body.empty()) {
    return "(empty response)";
  }

  // Strip HTML tags so the model receives clean plain text.
  const bool is_html = (content_type.find("text/html") != std::string::npos)
    || (body.size() > 5 && body.substr(0,5) == "<!DOC")
    || (body.size() > 6 && body.substr(0,6) == "<html>");
  if (is_html) {
    body = html_to_text(body);
  }

  return body;
}

//
// TOOL:CURL download — write response to a file on disk
//
static size_t curl_file_write_cb(char *ptr, size_t size, size_t nmemb, void *userdata) {
  FILE *f = static_cast<FILE*>(userdata);
  return fwrite(ptr, size, nmemb, f);
}

struct DownloadProgress {
  ProgressCb cb;
  int percent_last = -1;
};

static int curl_progress_cb(void *userdata, curl_off_t dltotal, curl_off_t dlnow,
                            curl_off_t, curl_off_t) {
  auto *p = static_cast<DownloadProgress*>(userdata);
  if (dltotal <= 0) return 0;
  int pct = (int)(dlnow * 100 / dltotal);
  if (pct != p->percent_last && (pct % 5 == 0 || pct == 100)) {
    p->percent_last = pct;
    if (p->cb) p->cb((int64_t)dlnow, (int64_t)dltotal);
  }
  return 0;
}

std::string tool_curl_download(const std::string &url, const std::string &output_path,
                               ProgressCb progress) {
  if (url.empty()) return "ERROR: TOOL:CURL requires a URL argument";
  if (output_path.empty()) return "ERROR: download requires an output path";
  if (is_blocked_url(url)) return "ERROR: URL blocked (private/link-local/loopback)";

  CURL *curl = curl_easy_init();
  if (!curl) return "ERROR: curl_easy_init failed";

  FILE *f = fopen(output_path.c_str(), "wb");
  if (!f) {
    curl_easy_cleanup(curl);
    return "ERROR: cannot open output file: " + output_path;
  }

  DownloadProgress dp;
  dp.cb = std::move(progress);
  curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_file_write_cb);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, f);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 5L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 0L);  // no timeout for large downloads
  curl_easy_setopt(curl, CURLOPT_USERAGENT, "hali/1.0");
  curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
  curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
  curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_progress_cb);
  curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &dp);

  CURLcode res = curl_easy_perform(curl);
  long http_code = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
  curl_easy_cleanup(curl);
  fclose(f);

  if (res != CURLE_OK) {
    curl_log(url, http_code, 0, "FAIL:" + std::string(curl_easy_strerror(res)));
    remove(output_path.c_str());
    return std::string("ERROR: curl: ") + curl_easy_strerror(res);
  }
  if (http_code >= 400) {
    curl_log(url, http_code, 0, "HTTP_ERROR");
    remove(output_path.c_str());
    return "ERROR: HTTP " + std::to_string(http_code) + " from " + url;
  }
  {
    struct stat st;
    int64_t dl_bytes = 0;
    if (stat(output_path.c_str(), &st) == 0) dl_bytes = st.st_size;
    curl_log(url, http_code, dl_bytes, "OK");
  }

  // Get file size for the summary.
  struct stat st;
  int64_t bytes = 0;
  if (stat(output_path.c_str(), &st) == 0) bytes = st.st_size;
  double mb = bytes / (1024.0 * 1024.0);
  double gb = bytes / (1024.0 * 1024.0 * 1024.0);

  std::string summary;
  if (gb >= 1.0)
    summary = "Downloaded " + std::to_string((int)(gb * 10) / 10.0) + " GB to " + output_path;
  else
    summary = "Downloaded " + std::to_string((int)(mb * 10) / 10.0) + " MB to " + output_path;
  return summary;
}

void curl_init() {
  curl_global_init(CURL_GLOBAL_DEFAULT);
}

void curl_close() {
  curl_global_cleanup();
}

void curl_set_opts(CURL *curl, long timeoutSecs) {
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,  curl_write_cb);
  curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
  curl_easy_setopt(curl, CURLOPT_MAXREDIRS,      5L);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT,        timeoutSecs);
  curl_easy_setopt(curl, CURLOPT_USERAGENT,      "hali/1.0");
  // Accept compressed responses; curl will decompress automatically.
  curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
}
