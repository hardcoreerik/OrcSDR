#include "status.hpp"

#include <cstdio>

namespace orcsdr::pi {
namespace status {

std::string json(const App& app) {
  const DeviceInfo info = app.device_info();
  char buffer[2048];
  std::snprintf(buffer, sizeof(buffer),
                "{\"present\":%s,"
                "\"product\":\"%s\","
                "\"manufacturer\":\"%s\","
                "\"serial\":\"%s\","
                "\"tuner\":\"%s\","
                "\"tuner_type\":%u,"
                "\"gain_count\":%d,"
                "\"frequency_hz\":%u,"
                "\"sample_rate_sps\":%u,"
                "\"ppm\":%d,"
                "\"gain_tenths_db\":%d,"
                "\"gain_manual\":%s,"
                "\"agc\":%s,"
                "\"bias_tee\":%s,"
                "\"rtl_tcp\":{"
                "\"enabled\":%s,\"bind\":\"%s\",\"port\":%u,\"state\":\"%s\","
                "\"client_active\":%s,\"clients_accepted\":%u,\"clients_refused\":%u,"
                "\"commands_unsupported\":%u,\"bytes_sent\":%llu,\"iq_overrun_bytes\":%llu},"
                "\"samples_delivered\":%llu,"
                "\"last_error\":\"%s\"}",
                info.present ? "true" : "false", json_escape(info.product).c_str(),
                json_escape(info.manufacturer).c_str(), json_escape(info.serial).c_str(),
                rtl_tcp::tuner_type_name(info.tuner_type), info.tuner_type, info.gain_count,
                app.receiver().frequency_hz(), app.receiver().sample_rate_sps(), app.receiver().ppm(),
                app.receiver().gain(), app.receiver().gain_is_manual() ? "true" : "false",
                app.receiver().agc() ? "true" : "false", app.receiver().bias_tee() ? "true" : "false",
                app.rtl_tcp_enabled() ? "true" : "false", json_escape(app.bind()).c_str(),
                app.rtl_tcp_port(), rtl_tcp::server_state_name(app.server_state()),
                app.client_active() ? "true" : "false", app.clients_accepted(), app.clients_refused(),
                app.commands_unsupported(),
                static_cast<unsigned long long>(app.bytes_sent()),
                static_cast<unsigned long long>(app.iq_overrun_bytes()),
                static_cast<unsigned long long>(app.samples_delivered()),
                json_escape(app.last_error()).c_str());
  return buffer;
}

std::string json_escape(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char c : text) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (static_cast<unsigned char>(c) < 0x20) {
          char buffer[8];
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned char>(c));
          out += buffer;
        } else {
          out.push_back(c);
        }
    }
  }
  return out;
}

std::string status_json(const App& app, const DeviceInfo& info) {
  char buffer[2048];
  std::snprintf(buffer, sizeof(buffer),
                "{\"present\":%s,"
                "\"product\":\"%s\","
                "\"manufacturer\":\"%s\","
                "\"serial\":\"%s\","
                "\"tuner\":\"%s\","
                "\"tuner_type\":%u,"
                "\"gain_count\":%d,"
                "\"frequency_hz\":%u,"
                "\"sample_rate_sps\":%u,"
                "\"ppm\":%d,"
                "\"gain_tenths_db\":%d,"
                "\"gain_manual\":%s,"
                "\"agc\":%s,"
                "\"bias_tee\":%s,"
                "\"rtl_tcp\":{\"enabled\":%s,\"bind\":\"%s\",\"port\":%u,\"state\":\"%s\","
                "\"client_active\":%s,\"clients_accepted\":%u,\"clients_refused\":%u,"
                "\"commands_unsupported\":%u,\"bytes_sent\":%llu,\"iq_overrun_bytes\":%llu},"
                "\"samples_delivered\":%llu,"
                "\"last_error\":\"%s\"}",
                info.present ? "true" : "false", json_escape(info.product).c_str(),
                json_escape(info.manufacturer).c_str(), json_escape(info.serial).c_str(),
                rtl_tcp::tuner_type_name(info.tuner_type), info.tuner_type, info.gain_count,
                app.receiver().frequency_hz(), app.receiver().sample_rate_sps(), app.receiver().ppm(),
                app.receiver().gain(), app.receiver().gain_is_manual() ? "true" : "false",
                app.receiver().agc() ? "true" : "false", app.receiver().bias_tee() ? "true" : "false",
                app.rtl_tcp_enabled() ? "true" : "false", json_escape(app.bind()).c_str(),
                app.rtl_tcp_port(), rtl_tcp::server_state_name(app.server_state()),
                app.client_active() ? "true" : "false", app.clients_accepted(), app.clients_refused(),
                app.commands_unsupported(),
                static_cast<unsigned long long>(app.bytes_sent()),
                static_cast<unsigned long long>(app.iq_overrun_bytes()),
                static_cast<unsigned long long>(app.samples_delivered()),
                json_escape(app.last_error()).c_str());
  return buffer;
}

}  // namespace status
}  // namespace orcsdr::pi
