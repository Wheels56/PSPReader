#pragma once

// Wi-Fi and HTTP(S) for the PSP. Wi-Fi uses a network connection already
// saved in the PSP's Network Settings; HTTPS is libcurl over mbedTLS,
// checking certificates against plugins/cacert.pem (or cacert.pem next to
// EBOOT.PBP, where releases before plugins kept it).
//
// Several plugins may use the network at once, each from its own thread:
// Wi-Fi stays up while any of them holds it (Connect/Disconnect take the
// caller's client bit), and requests may run in parallel.

#include "net_login.h"
#include <string>
#include <vector>

namespace Net {

// Loads the network modules once. Safe to call again.
bool Init(std::string &err);
// Joins saved network connection `profile` (1-based, as listed in the
// PSP's Network Settings), waiting up to timeoutMs for an IP address, on
// behalf of `client` (one bit per user of the network, kClient*).
bool Connect(int profile, int timeoutMs, std::string &err, unsigned client);
bool IsConnected();
const unsigned kClientZotero = 1, kClientCalibre = 2;
// Diagnostics: a plain-HTTP HEAD over a raw socket, logging what the
// socket calls return. Appends a report to `out`.
void ProbeSocket(const std::string &host, std::string &out);
// `client` no longer needs Wi-Fi; it goes off when no client does.
void Disconnect(unsigned client);
// Disconnects and unloads everything (at exit).
void Shutdown();

} // namespace Net

namespace Http {

// Headers may include a login (net_login.h).

struct Response {
  long status = 0;
  std::string headers; // raw header lines of the final response
  std::string body;    // Get only
  std::string error;   // curl's message when the request itself failed
  bool tooLarge = false; // Get: the body passed maxBytes (and was cut off)
  std::string trace;   // curl's verbose log, when SetTrace(true)
};

// Records curl's verbose output in Response::trace (for diagnostics).
void SetTrace(bool on);

// Return false from a progress callback to cancel. total is -1 if unknown.
typedef bool (*Progress)(void *ctx, long long done, long long total);

// GET into memory, following redirects. Bodies over maxBytes fail.
bool Get(const std::string &url, const std::vector<std::string> &headers,
         Response &r, size_t maxBytes = 4 * 1024 * 1024);

// PUT/POST/PATCH `body` (JSON), not following redirects.
bool Send(const char *method, const std::string &url,
          const std::vector<std::string> &headers, const std::string &body,
          Response &r);

// GET streamed to `path` via "<path>.part", renamed only when complete
// and, when expectedMd5 is given (32 hex digits), when the MD5 matches.
// Nothing is left behind on failure or cancel.
bool Download(const std::string &url, const std::vector<std::string> &headers,
              const std::string &path, const std::string &expectedMd5,
              Progress progress, void *ctx, Response &r);

} // namespace Http
