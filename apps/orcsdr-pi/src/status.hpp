#pragma once

// The status document the web server answers with: one JSON object built from the
// app and the receiver. It is here, away from the sockets, so the host test can
// check it without opening a listener, and the page can grow without dragging
// the socket code along.

#include <string>

#include "app.hpp"
#include "driver.hpp"

namespace orcsdr::pi {
namespace status {

// Numbers are emitted as written. The only text is the device's own strings and
// the last error, which are escaped.
std::string json(const App& app);

std::string json_escape(const std::string& text);

}  // namespace status
}  // namespace orcsdr::pi