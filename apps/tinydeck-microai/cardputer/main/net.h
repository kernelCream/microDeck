// MicroAI's network: Wi-Fi (the networks TinyDeck Home saved, and one from config.txt), and a request to
// the model that streams its answer to a Sink on its own task.
#pragma once
#include <stdint.h>
#include <string>
#include "stream.h"

namespace net {
void start();
bool online();
uint8_t phase();            // AP_OFFLINE / AP_JOINING / AP_READY
const char *status();       // what is going on, in words ("Joining Home-5G", "No Wi-Fi saved ...")
const char *ssid();
void retry();               // look for a network again now
}

namespace ai {
// starts a request (false: one is still going). The sink is called from the request's task.
bool start(aistream::Provider p, const std::string &url, std::string body, const char *api_key, aistream::Sink *sink);
bool busy();
void cancel();              // stops reading within a second or two; the sink hears no more
}
