#pragma once

// A header entry for Http (net.h) starting with this is not sent as a
// header: the rest, "user:password", logs in with HTTP Basic or Digest
// authentication, whichever the server asks for (Calibre's content
// server). Like the other headers it goes only to the host of the URL
// given, not to redirect targets.
static const char kLoginHeader[] = "PSPReader-Login: ";
