#pragma once

// The one document the web server serves: the receiver page. The status JSON it
// fills lives in status.hpp, so it can be checked without opening a listener.

#include <string>

namespace orcsdr::pi {
namespace http {

std::string index_page();

}  // namespace http
}  // namespace orcsdr::pi
