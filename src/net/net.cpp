#include "net.h"
#include "debug_logger.h"

#include <curl/curl.h>
#include <mbedtls/md5.h>
#include <mbedtls/x509_crt.h>
#include <SDL2/SDL.h>
#include <pspkernel.h>
#include <pspnet.h>
#include <pspnet_apctl.h>
#include <pspnet_inet.h>
#include <pspnet_resolver.h>
#include <psprtc.h>
#include <psputility.h>
#include <psputility_modules.h>
#include <psputility_netmodules.h>

#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <errno.h>
#include <netinet/in.h>
#include <algorithm>
#include <map>

#include <cstdio>
#include <ctime>
#include <cstring>
#include <strings.h>

namespace {
bool g_modules = false; // net modules loaded and stacks initialised
// Which net modules this app loaded itself (and so must unload); a
// module someone else loaded, such as a CFW plugin, is left alone.
enum Loader { NOT_OURS, NEW_API, OLD_API };
Loader g_common = NOT_OURS, g_inet = NOT_OURS;

const int kModuleAlreadyLoaded = (int)0x80111102;    // sceUtilityLoadModule
const int kNetModuleAlreadyLoaded = (int)0x80110802; // sceUtilityLoadNetModule

// Loads one net module, preferring the loader of firmware 2.70 and later
// and falling back to the old one. Already loaded counts as success.
int LoadNetModule(int module, int oldId, Loader &how) {
  how = NOT_OURS;
  int rc = sceUtilityLoadModule(module);
  if (rc >= 0) {
    how = NEW_API;
    return 0;
  }
  if (rc == kModuleAlreadyLoaded)
    return 0;
  int rc2 = sceUtilityLoadNetModule(oldId);
  if (rc2 >= 0) {
    how = OLD_API;
    return 0;
  }
  if (rc2 == kNetModuleAlreadyLoaded)
    return 0;
  DebugLogger::Log("Net: module 0x%X: new loader 0x%08X, old 0x%08X", module,
                   rc, rc2);
  return rc;
}

void UnloadNetModule(int module, int oldId, Loader &how) {
  if (how == NEW_API)
    sceUtilityUnloadModule(module);
  else if (how == OLD_API)
    sceUtilityUnloadNetModule(oldId);
  how = NOT_OURS;
}

void UnloadNetModules() {
  UnloadNetModule(PSP_MODULE_NET_INET, PSP_NET_MODULE_INET, g_inet);
  UnloadNetModule(PSP_MODULE_NET_COMMON, PSP_NET_MODULE_COMMON, g_common);
}
bool g_curl = false;
// Connections and TLS sessions kept between requests. A full TLS
// handshake costs the PSP's CPU many seconds; reusing the connection (or
// resuming the session when it was closed) avoids most of that. Requests
// come from one thread at a time (the self-test runs before the Zotero
// worker starts), so the share needs no lock callbacks.
CURLSH *g_share = nullptr;
// Locks for the share's data (plugins run requests on their own threads),
// for the Wi-Fi state and for the DNS cache.
SDL_mutex *g_shareMu[CURL_LOCK_DATA_LAST] = {};
SDL_mutex *g_netMu = nullptr;
SDL_mutex *g_dnsMu = nullptr;
unsigned g_clients = 0; // the clients holding Wi-Fi

void ShareLock(CURL *, curl_lock_data data, curl_lock_access, void *) {
  if (data >= 0 && data < CURL_LOCK_DATA_LAST && g_shareMu[data])
    SDL_LockMutex(g_shareMu[data]);
}
void ShareUnlock(CURL *, curl_lock_data data, void *) {
  if (data >= 0 && data < CURL_LOCK_DATA_LAST && g_shareMu[data])
    SDL_UnlockMutex(g_shareMu[data]);
}

void NewShare() {
  if (g_share)
    curl_share_cleanup(g_share);
  g_share = curl_share_init();
  if (g_share) {
    for (int i = 0; i < CURL_LOCK_DATA_LAST; i++)
      if (!g_shareMu[i])
        g_shareMu[i] = SDL_CreateMutex();
    curl_share_setopt(g_share, CURLSHOPT_LOCKFUNC, ShareLock);
    curl_share_setopt(g_share, CURLSHOPT_UNLOCKFUNC, ShareUnlock);
    curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
    curl_share_setopt(g_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_CONNECT);
  }
}
bool g_connected = false;
bool g_trace = false;
// The certificate bundle: plugins/cacert.pem, or where 2.2 kept it.
const char *CaFile() {
  static const char *path = nullptr;
  if (!path) {
    FILE *f = fopen("plugins/cacert.pem", "rb");
    path = f ? "plugins/cacert.pem" : "cacert.pem";
    if (f)
      fclose(f);
  }
  return path;
}
const char *kUserAgent = "PSPReader/2.3 (PSP; libcurl)";
} // namespace

bool Net::Init(std::string &err) {
  if (!g_netMu) {
    g_netMu = SDL_CreateMutex();
    g_dnsMu = SDL_CreateMutex();
  }
  if (g_modules)
    return true;
  int rc;
  // Free user memory, for the error message: loading the modules needs
  // a free block of its own outside the C heap.
  int freeKb = (int)(sceKernelTotalFreeMemSize() / 1024);
  int largestKb = (int)(sceKernelMaxFreeMemSize() / 1024);
  DebugLogger::Log("Net: free memory %d KB, largest block %d KB", freeKb,
                   largestKb);
  if ((rc = LoadNetModule(PSP_MODULE_NET_COMMON, PSP_NET_MODULE_COMMON,
                          g_common)) < 0 ||
      (rc = LoadNetModule(PSP_MODULE_NET_INET, PSP_NET_MODULE_INET,
                          g_inet)) < 0) {
    UnloadNetModules(); // so the next try starts clean
    char b[96];
    snprintf(b, sizeof b, "net modules 0x%08X, free %d/%d KB",
             rc, largestKb, freeKb);
    err = b;
    return false;
  }
  // Bring the stacks up in order; on a failure, take down the ones that
  // came up, so a later try does not trip over them.
  int up = 0;
  if ((rc = sceNetInit(128 * 1024, 42, 4 * 1024, 42, 4 * 1024)) >= 0 &&
      ++up && (rc = sceNetInetInit()) >= 0 && ++up &&
      (rc = sceNetResolverInit()) >= 0 && ++up &&
      (rc = sceNetApctlInit(0x8000, 48)) >= 0)
    up = 4;
  if (up < 4) {
    DebugLogger::Log("Net: stack %d failed (0x%08X)", up, rc);
    if (up > 2)
      sceNetResolverTerm();
    if (up > 1)
      sceNetInetTerm();
    if (up > 0)
      sceNetTerm();
    UnloadNetModules();
    char b[64];
    snprintf(b, sizeof b, "network init failed (0x%08X)", rc);
    err = b;
    return false;
  }
  g_modules = true;
  {
    // Check the bundled roots once: a bad cacert.pem fails every request.
    mbedtls_x509_crt ca;
    mbedtls_x509_crt_init(&ca);
    int prc = mbedtls_x509_crt_parse_file(&ca, CaFile());
    int n = 0;
    for (mbedtls_x509_crt *x = &ca; x && x->raw.len; x = x->next)
      n++;
    DebugLogger::Log("Net: %s: %d roots loaded (rc %d)", CaFile(), n, prc);
    mbedtls_x509_crt_free(&ca);
  }
  if (curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK) {
    g_curl = true;
    NewShare();
  }
  DebugLogger::Log("Net: modules loaded");
  return true;
}

namespace {
// Joins Wi-Fi; called with g_netMu held.
bool ConnectLocked(int profile, int timeoutMs, std::string &err);
} // namespace

bool Net::Connect(int profile, int timeoutMs, std::string &err,
                  unsigned client) {
  if (!Init(err))
    return false;
  SDL_LockMutex(g_netMu);
  bool ok = (g_connected && IsConnected()) ||
            ConnectLocked(profile, timeoutMs, err);
  if (ok)
    g_clients |= client;
  SDL_UnlockMutex(g_netMu);
  return ok;
}

namespace {
bool ConnectLocked(int profile, int timeoutMs, std::string &err) {
  if (sceUtilityCheckNetParam(profile) != 0) {
    char b[96];
    snprintf(b, sizeof b,
             "no saved network connection #%d (add one in Settings > "
             "Network Settings)",
             profile);
    err = b;
    return false;
  }
  int rc = sceNetApctlConnect(profile);
  if (rc < 0) {
    char b[64];
    snprintf(b, sizeof b, "connect failed (0x%08X)", rc);
    err = b;
    return false;
  }
  int last = -1, waited = 0;
  bool started = false;
  while (waited < timeoutMs) {
    int state = 0;
    if (sceNetApctlGetState(&state) < 0)
      break;
    if (state != last) {
      DebugLogger::Log("Net: apctl state %d", state);
      last = state;
    }
    if (state == PSP_NET_APCTL_STATE_GOT_IP) {
      g_connected = true;
      return true;
    }
    if (state > PSP_NET_APCTL_STATE_DISCONNECTED)
      started = true;
    else if (started)
      break; // fell back to disconnected: wrong password, out of range...
    sceKernelDelayThread(50 * 1000);
    waited += 50;
  }
  sceNetApctlDisconnect();
  err = started ? "could not join the network" : "timed out joining network";
  return false;
}
} // namespace

bool Net::IsConnected() {
  if (!g_connected)
    return false;
  int state = 0;
  if (sceNetApctlGetState(&state) < 0 ||
      state != PSP_NET_APCTL_STATE_GOT_IP)
    g_connected = false;
  return g_connected;
}

void Net::Disconnect(unsigned client) {
  if (!g_netMu)
    return;
  SDL_LockMutex(g_netMu);
  g_clients &= ~client;
  if (g_clients == 0) {
    if (g_connected) {
      sceNetApctlDisconnect();
      if (g_curl)
        NewShare(); // its sockets died with the link
    }
    g_connected = false;
  }
  SDL_UnlockMutex(g_netMu);
}

void Net::Shutdown() {
  Disconnect(~0u);
  if (g_curl) {
    if (g_share)
      curl_share_cleanup(g_share);
    g_share = nullptr;
    curl_global_cleanup();
    g_curl = false;
  }
  if (g_modules) {
    DebugLogger::Log("Net: closing network stacks");
    DebugLogger::Flush();
    sceNetApctlTerm();
    sceNetResolverTerm();
    sceNetInetTerm();
    sceNetTerm();
    DebugLogger::Log("Net: unloading modules");
    DebugLogger::Flush();
    UnloadNetModules();
    g_modules = false;
  }
}

// time() from the C library returns 0 (1970-01-01) on a real PSP, so
// mbedTLS, which checks certificate dates against it, rejected every
// server as "not valid yet". This one reads the PSP's real-time clock,
// which keeps UTC in microseconds since 0001-01-01. (The emulator's
// time() was right, so only hardware showed the problem.)
extern "C" time_t time(time_t *out) {
  u64 tick = 0;
  time_t now = 0;
  const u64 kEpoch = 62135596800ULL * 1000000ULL; // 1970-01-01 in ticks
  if (sceRtcGetCurrentTick(&tick) >= 0 && tick > kEpoch)
    now = (time_t)((tick - kEpoch) / 1000000ULL);
  if (out)
    *out = now;
  return now;
}

namespace {

// The date this build was made (from __DATE__, "Mmm dd yyyy"), as
// yyyymmdd: a PSP clock before it is certainly wrong.
int BuildDate() {
  static const char *kMonths = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char *d = __DATE__;
  const char *m = strstr(kMonths, std::string(d, 3).c_str());
  int month = m ? (int)(m - kMonths) / 3 + 1 : 1;
  return atoi(d + 7) * 10000 + month * 100 + atoi(d + 4);
}

// The PSP clock as yyyymmdd (UTC), the time certificates are checked at.
int ClockDate() {
  time_t now = time(nullptr);
  struct tm t;
  if (!gmtime_r(&now, &t))
    return 0;
  return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

struct Sink {
  std::string *body = nullptr;
  size_t maxBytes = 0;
  FILE *file = nullptr;
  std::string filePath;
  mbedtls_md5_context md5;
  bool hashing = false;
  bool overflow = false;
  bool writeFailed = false;
  Http::Progress progress = nullptr;
  void *ctx = nullptr;
  bool cancelled = false;
  const char *method = nullptr;        // PUT etc.; GET when null
  const std::string *upload = nullptr; // request body

  // Drops what a redirect response wrote: its body is not the content.
  bool Restart() {
    if (body)
      body->clear();
    if (file) {
      fclose(file);
      file = fopen(filePath.c_str(), "wb");
      if (!file)
        return false;
    }
    if (hashing) {
      mbedtls_md5_free(&md5);
      mbedtls_md5_init(&md5);
      mbedtls_md5_starts_ret(&md5);
    }
    return true;
  }
};

size_t OnBody(char *data, size_t size, size_t n, void *user) {
  Sink *s = (Sink *)user;
  size_t len = size * n;
  if (s->body) {
    if (s->body->size() + len > s->maxBytes) {
      s->overflow = true;
      return 0;
    }
    s->body->append(data, len);
  }
  if (s->file) {
    if (fwrite(data, 1, len, s->file) != len) {
      s->writeFailed = true; // Memory Stick full
      return 0;
    }
    if (s->hashing)
      mbedtls_md5_update_ret(&s->md5, (const unsigned char *)data, len);
  }
  return len;
}

size_t OnHeader(char *data, size_t size, size_t n, void *user) {
  std::string *h = (std::string *)user;
  size_t len = size * n;
  h->append(data, len);
  return len;
}

int OnProgress(void *user, curl_off_t total, curl_off_t done, curl_off_t,
               curl_off_t) {
  Sink *s = (Sink *)user;
  if (s->progress &&
      !s->progress(s->ctx, (long long)done, total > 0 ? (long long)total : -1)) {
    s->cancelled = true;
    return 1; // abort the transfer
  }
  return 0;
}

int OnDebug(CURL *, curl_infotype type, char *data, size_t size, void *user) {
  std::string *t = (std::string *)user;
  if (t->size() > 16384)
    return 0;
  if (type == CURLINFO_TEXT || type == CURLINFO_HEADER_IN ||
      type == CURLINFO_HEADER_OUT) {
    const char *tag = type == CURLINFO_TEXT ? "* " : type == CURLINFO_HEADER_IN ? "< " : "> ";
    t->append(tag);
    std::string line(data, size);
    // Never record the API key.
    size_t k = line.find("Zotero-API-Key:");
    if (k != std::string::npos)
      line = line.substr(0, k) + "Zotero-API-Key: (hidden)\r\n";
    t->append(line);
  }
  return 0;
}

// Host name -> dotted IPv4 through the PSP's own resolver. The C
// library's getaddrinfo() is bypassed: under PPSSPP it returns 0.0.0.0.
// Results are cached for the session.
std::map<std::string, std::string> g_dns;

} // namespace

bool ResolveHost(const std::string &host, std::string &ip) {
  struct in_addr literal;
  if (inet_aton(host.c_str(), &literal)) { // already an address
    ip = host;
    return true;
  }
  if (g_dnsMu)
    SDL_LockMutex(g_dnsMu);
  auto it = g_dns.find(host);
  bool cached = it != g_dns.end();
  if (cached)
    ip = it->second;
  if (g_dnsMu)
    SDL_UnlockMutex(g_dnsMu);
  if (cached)
    return true;
  static char buf[1024];
  int rid = -1;
  if (sceNetResolverCreate(&rid, buf, sizeof buf) < 0)
    return false;
  struct in_addr addr;
  memset(&addr, 0, sizeof addr);
  int rc = sceNetResolverStartNtoA(rid, host.c_str(), &addr, 5, 3);
  sceNetResolverDelete(rid);
  if (rc < 0 || addr.s_addr == 0) {
    DebugLogger::Log("Net: resolve %s failed (0x%08X)", host.c_str(), rc);
    return false;
  }
  const unsigned char *b = (const unsigned char *)&addr.s_addr;
  char dotted[16];
  snprintf(dotted, sizeof dotted, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  ip = dotted;
  if (g_dnsMu)
    SDL_LockMutex(g_dnsMu);
  g_dns[host] = ip;
  if (g_dnsMu)
    SDL_UnlockMutex(g_dnsMu);
  DebugLogger::Log("Net: %s -> %s", host.c_str(), dotted);
  return true;
}

namespace {

// "https://api.zotero.org/users/1" -> "api.zotero.org"
std::string HostOf(const std::string &url) {
  size_t a = url.find("://");
  a = a == std::string::npos ? 0 : a + 3;
  size_t b = url.find_first_of("/?#:", a);
  return url.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

// The port a URL connects to: given, or 443 / 80 for https / http.
std::string PortOf(const std::string &url) {
  size_t a = url.find("://");
  bool https = url.compare(0, 8, "https://") == 0;
  a = a == std::string::npos ? 0 : a + 3;
  size_t colon = url.find(':', a), end = url.find_first_of("/?#", a);
  if (colon != std::string::npos && (end == std::string::npos || colon < end))
    return url.substr(colon + 1, end == std::string::npos ? std::string::npos
                                                          : end - colon - 1);
  return https ? "443" : "80";
}

// "/users/1/items" of "https://host:8080/users/1/items?x": for the log.
std::string PathOf(const std::string &url) {
  size_t a = url.find("://");
  a = a == std::string::npos ? 0 : a + 3;
  size_t p = url.find('/', a);
  if (p == std::string::npos)
    return "/";
  return url.substr(p, url.find('?', p) - p);
}

// One GET with redirects followed by hand, so the request headers (the
// API key) only go to the host they were meant for: Zotero's /file
// redirects to its storage host, which must not receive the key.
bool Request(const std::string &url, const std::vector<std::string> &headers,
             Sink &sink, Http::Response &r) {
  r = Http::Response();
  if (!g_curl) {
    r.error = "network not initialised";
    return false;
  }
  const std::string keyHost = HostOf(url);
  std::string target = url;
  for (int hop = 0; hop <= 5; hop++) {
    CURL *c = curl_easy_init();
    if (!c) {
      r.error = "curl init failed";
      return false;
    }
    struct curl_slist *list = nullptr;
    std::string login;
    if (HostOf(target) == keyHost)
      for (const std::string &h : headers) {
        if (h.compare(0, strlen(kLoginHeader), kLoginHeader) == 0)
          login = h.substr(strlen(kLoginHeader));
        else
          list = curl_slist_append(list, h.c_str());
      }
    // Pre-resolved address for this host (see ResolveHost).
    struct curl_slist *resolve = nullptr;
    std::string host = HostOf(target), ip;
    if (!ResolveHost(host, ip)) {
      curl_slist_free_all(list);
      curl_easy_cleanup(c);
      r.error = "cannot find " + host + " (DNS)";
      return false;
    }
    resolve = curl_slist_append(
        resolve, (host + ":" + PortOf(target) + ":" + ip).c_str());
    curl_easy_setopt(c, CURLOPT_RESOLVE, resolve);
    char errbuf[CURL_ERROR_SIZE] = {0};
    r.headers.clear();
    curl_easy_setopt(c, CURLOPT_URL, target.c_str());
    if (g_share)
      curl_easy_setopt(c, CURLOPT_SHARE, g_share);
    if (sink.method) {
      curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, sink.method);
      curl_easy_setopt(c, CURLOPT_POSTFIELDS,
                       sink.upload ? sink.upload->data() : "");
      curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE,
                       (long)(sink.upload ? sink.upload->size() : 0));
    }
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(c, CURLOPT_USERAGENT, kUserAgent);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
    // Plain HTTP too: a Calibre server on the home network.
    curl_easy_setopt(c, CURLOPT_PROTOCOLS,
                     (long)(CURLPROTO_HTTPS | CURLPROTO_HTTP));
    if (!login.empty()) {
      curl_easy_setopt(c, CURLOPT_USERPWD, login.c_str());
      curl_easy_setopt(c, CURLOPT_HTTPAUTH, (long)CURLAUTH_ANY);
    }
    curl_easy_setopt(c, CURLOPT_CAINFO, CaFile());
    curl_easy_setopt(c, CURLOPT_CAPATH, (char *)nullptr); // no CA folder
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_LIMIT, 256L); // bytes/s ...
    curl_easy_setopt(c, CURLOPT_LOW_SPEED_TIME, 30L);   // ... for 30 s
    if (sink.body)
      curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, ""); // gzip JSON
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_ERRORBUFFER, errbuf);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, OnBody);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &sink);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, OnHeader);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &r.headers);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, OnProgress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, &sink);
    if (g_trace) {
      curl_easy_setopt(c, CURLOPT_VERBOSE, 1L);
      curl_easy_setopt(c, CURLOPT_DEBUGFUNCTION, OnDebug);
      curl_easy_setopt(c, CURLOPT_DEBUGDATA, &r.trace);
    }
    unsigned int t0 = sceKernelGetSystemTimeLow();
    CURLcode rc = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    {
      long newConns = 0;
      curl_off_t bytes = 0;
      curl_easy_getinfo(c, CURLINFO_NUM_CONNECTS, &newConns);
      curl_easy_getinfo(c, CURLINFO_SIZE_DOWNLOAD_T, &bytes);
      DebugLogger::Log("Http: %s %s -> %ld, %lld bytes, %u ms, %s",
                       sink.method ? sink.method : "GET",
                       PathOf(target).c_str(), r.status, (long long)bytes,
                       (sceKernelGetSystemTimeLow() - t0) / 1000,
                       newConns ? "new connection" : "reused connection");
    }
    char *loc = nullptr;
    curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &loc);
    std::string next = loc ? loc : "";
    curl_easy_cleanup(c);
    curl_slist_free_all(list);
    curl_slist_free_all(resolve);
    if (sink.cancelled) {
      r.error = "cancelled";
      return false;
    }
    if (sink.overflow) {
      r.tooLarge = true;
      r.error = "response too large";
      return false;
    }
    if (sink.writeFailed) {
      r.error = "Memory Stick full or not writable";
      return false;
    }
    if (rc != CURLE_OK) {
      // curl keeps the first message in errbuf, which can be a warning
      // from earlier in the transfer: report the result code as well.
      r.error = curl_easy_strerror(rc);
      if (errbuf[0] && r.error.find(errbuf) == std::string::npos)
        r.error += std::string(" (") + errbuf + ")";
      DebugLogger::Log("Http: %s -> curl %d: %s [%s]", HostOf(target).c_str(),
                       (int)rc, r.error.c_str(), errbuf);
      if (rc == CURLE_PEER_FAILED_VERIFICATION || rc == CURLE_SSL_CACERT) {
        // Certificates are only valid between two dates, so a PSP whose
        // clock was reset (a flat battery) rejects every server.
        int clock = ClockDate(), built = BuildDate();
        DebugLogger::Log("Net: PSP clock %08d, build %08d", clock, built);
        if (clock < built) {
          char b[128];
          snprintf(b, sizeof b,
                   "your PSP's date is %04d-%02d-%02d: set it in Settings > "
                   "System Settings > Date & Time",
                   clock / 10000, clock / 100 % 100, clock % 100);
          r.error = b;
        }
      }
      return false;
    }
    if (r.status >= 300 && r.status < 400 && !next.empty()) {
      if (!sink.Restart()) {
        r.error = "cannot write download";
        return false;
      }
      target = next;
      continue;
    }
    return r.status >= 200 && r.status < 300;
  }
  r.error = "too many redirects";
  return false;
}

} // namespace

void Http::SetTrace(bool on) { g_trace = on; }

bool Http::Send(const char *method, const std::string &url,
                const std::vector<std::string> &headers,
                const std::string &body, Response &r) {
  std::string reply;
  Sink sink;
  sink.body = &reply;
  sink.maxBytes = 64 * 1024;
  sink.method = method;
  sink.upload = &body;
  std::vector<std::string> h = headers;
  h.push_back("Content-Type: application/json");
  bool ok = Request(url, h, sink, r);
  r.body.swap(reply);
  return ok;
}

bool ResolveHost(const std::string &host, std::string &ip);

void Net::ProbeSocket(const std::string &host, std::string &out) {
  char b[160];
  std::string ip;
  if (!ResolveHost(host, ip)) {
    out += "probe: resolve failed\n";
    return;
  }
  int fd = socket(AF_INET, SOCK_STREAM, 0);
  snprintf(b, sizeof b, "probe: socket() = %d (errno %d)\n", fd, errno);
  out += b;
  if (fd < 0)
    return;
  struct sockaddr_in sa;
  memset(&sa, 0, sizeof sa);
  sa.sin_family = AF_INET;
  sa.sin_port = htons(80);
  inet_aton(ip.c_str(), &sa.sin_addr);
  int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
  snprintf(b, sizeof b, "probe: connect(%s:80) = %d (errno %d)\n", ip.c_str(), rc, errno);
  out += b;
  std::string req = "HEAD / HTTP/1.0\r\nHost: " + host + "\r\n\r\n";
  int w = (int)write(fd, req.data(), req.size());
  snprintf(b, sizeof b, "probe: write(%u bytes) = %d (errno %d)\n", (unsigned)req.size(), w, errno);
  out += b;
  char rbuf[64];
  int rd = (int)read(fd, rbuf, sizeof rbuf);
  snprintf(b, sizeof b, "probe: read(%u) = %d (errno %d)", (unsigned)sizeof rbuf, rd, errno);
  out += b;
  if (rd > 0 && rd <= (int)sizeof rbuf)
    out += ": " + std::string(rbuf, rd < 40 ? rd : 40);
  out += "\n";
  int sent = (int)send(fd, req.data(), 4, 0);
  snprintf(b, sizeof b, "probe: send(4) after = %d\n", sent);
  out += b;
  close(fd);
}

bool Http::Get(const std::string &url, const std::vector<std::string> &headers,
               Response &r, size_t maxBytes) {
  std::string body;
  Sink sink;
  sink.body = &body;
  sink.maxBytes = maxBytes;
  bool ok = Request(url, headers, sink, r);
  r.body.swap(body);
  return ok;
}

bool Http::Download(const std::string &url,
                    const std::vector<std::string> &headers,
                    const std::string &path, const std::string &expectedMd5,
                    Progress progress, void *ctx, Response &r) {
  Sink sink;
  sink.filePath = path + ".part";
  sink.file = fopen(sink.filePath.c_str(), "wb");
  if (!sink.file) {
    r = Response();
    r.error = "cannot write " + sink.filePath;
    return false;
  }
  sink.progress = progress;
  sink.ctx = ctx;
  sink.hashing = expectedMd5.size() == 32;
  if (sink.hashing) {
    mbedtls_md5_init(&sink.md5);
    mbedtls_md5_starts_ret(&sink.md5);
  }
  bool ok = Request(url, headers, sink, r);
  if (sink.file)
    fclose(sink.file);
  if (sink.hashing) {
    if (ok) {
      unsigned char sum[16];
      mbedtls_md5_finish_ret(&sink.md5, sum);
      char hex[33];
      for (int i = 0; i < 16; i++)
        snprintf(hex + i * 2, 3, "%02x", sum[i]);
      if (strcasecmp(hex, expectedMd5.c_str()) != 0) {
        r.error = "checksum mismatch";
        ok = false;
      }
    }
    mbedtls_md5_free(&sink.md5);
  }
  if (ok) {
    remove(path.c_str());
    if (rename(sink.filePath.c_str(), path.c_str()) != 0) {
      r.error = "cannot rename download";
      ok = false;
    }
  }
  if (!ok)
    remove(sink.filePath.c_str());
  return ok;
}
