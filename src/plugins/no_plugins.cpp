// The network entry points for the build without plugins (make
// PLUGINS=0, the "PSPReader" package). The EBOOT links no curl, Mbed TLS
// or network modules, and Plugins::BuiltIn() is empty, so the library
// shows no Triangle/Plugins and nothing touches Wi-Fi.

#include "net.h"

bool Net::Init(std::string &err) {
  err = "this build has no Wi-Fi support";
  return false;
}
void Net::Shutdown() {}
