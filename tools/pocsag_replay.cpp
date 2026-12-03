// Host runner for the POCSAG decoder: feeds raw CU8 IQ files (960 kS/s, the decoder's input rate) through
// Decoder::process_cu8 in 64 KiB chunks, the way the Tab5 delivers them, and prints one JSON line per page
// and one per file for the decoder counters. Used by tools/pocsag_inject.py. Host only; not part of the firmware.
//
// Build (from the repo root, in WSL or any host with g++):
//   g++ -std=c++17 -O2 -Iapps/orcsdr-tab5/ui tools/pocsag_replay.cpp apps/orcsdr-tab5/ui/pocsag_decoder_core.cpp -lm -o pocsag_replay
// Usage: pocsag_replay [--baud 512|1200|2400] [--polarity normal|inverted] file.cu8 [file2.cu8 ...]
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "pocsag_decoder_core.hpp"

namespace {

struct Context {
  const char* file;
};

void json_text(const char* text, uint16_t length) {
  std::putchar('"');
  for (uint16_t i = 0; i < length; ++i) {
    const unsigned char c = static_cast<unsigned char>(text[i]);
    if (c == '"' || c == '\\') std::printf("\\%c", c);
    else if (c < 0x20 || c >= 0x7F) std::printf("\\u%04x", c);
    else std::putchar(c);
  }
  std::putchar('"');
}

// A path as a JSON string: Windows separators and quotes escaped; other bytes (UTF-8 included) as they are.
void json_path(const char* path) {
  std::putchar('"');
  for (const char* p = path; *p; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') std::printf("\\%c", c);
    else if (c < 0x20) std::printf("\\u%04x", c);
    else std::putchar(c);
  }
  std::putchar('"');
}

void on_message(const orcsdr::pocsag::Message& m, void* context) {
  const Context* ctx = static_cast<const Context*>(context);
  std::printf("{\"file\":");
  json_path(ctx->file);
  std::printf(",\"kind\":\"page\",\"capcode\":%lu,\"function\":%u,\"baud\":%u,\"inverted\":%d,"
              "\"corrected_bits\":%u,\"uncorrectable_words\":%u,\"truncated\":%d,\"incomplete\":%d,\"text\":",
              static_cast<unsigned long>(m.capcode), m.function, m.baud, m.inverted ? 1 : 0,
              m.corrected_bits, m.uncorrectable_words, m.truncated ? 1 : 0, m.incomplete ? 1 : 0);
  json_text(m.text, m.text_length);
  std::printf("}\n");
}

}  // namespace

int main(int argc, char** argv) {
  using namespace orcsdr::pocsag;
  Baud baud = Baud::auto_detect;
  Polarity polarity = Polarity::auto_detect;
  std::vector<const char*> files;
  for (int i = 1; i < argc; ++i) {
    if (!std::strcmp(argv[i], "--baud") && i + 1 < argc) {
      const int v = std::atoi(argv[++i]);
      baud = v == 512 ? Baud::b512 : v == 1200 ? Baud::b1200 : v == 2400 ? Baud::b2400 : Baud::auto_detect;
    } else if (!std::strcmp(argv[i], "--polarity") && i + 1 < argc) {
      ++i;
      polarity = !std::strcmp(argv[i], "inverted") ? Polarity::inverted
               : !std::strcmp(argv[i], "normal") ? Polarity::normal : Polarity::auto_detect;
    } else {
      files.push_back(argv[i]);
    }
  }
  if (files.empty()) {
    std::fprintf(stderr, "usage: pocsag_replay [--baud N] [--polarity normal|inverted] file.cu8 ...\n");
    return 2;
  }
  std::vector<uint8_t> buffer(64 * 1024);
  for (const char* path : files) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) {
      std::printf("{\"file\":");
      json_path(path);
      std::printf(",\"kind\":\"error\",\"error\":\"cannot open\"}\n");
      continue;
    }
    Decoder decoder;   // a fresh decoder per file: counters and lock state never leak between trials
    decoder.configure(baud, polarity);
    Context ctx{path};
    size_t got;
    while ((got = std::fread(buffer.data(), 1, buffer.size(), f)) > 0)
      decoder.process_cu8(buffer.data(), got, on_message, &ctx);
    std::fclose(f);
    const Stats& s = decoder.stats();
    std::printf("{\"file\":");
    json_path(path);
    std::printf(",\"kind\":\"stats\",\"messages\":%lu,\"codewords\":%lu,\"valid\":%lu,\"corrected\":%lu,"
                "\"uncorrectable\":%lu,\"batches\":%lu,\"sync_losses\":%lu,\"baud\":%u,\"inverted\":%d}\n",
                static_cast<unsigned long>(s.messages_decoded), static_cast<unsigned long>(s.codewords_total),
                static_cast<unsigned long>(s.codewords_valid), static_cast<unsigned long>(s.codewords_corrected),
                static_cast<unsigned long>(s.codewords_uncorrectable), static_cast<unsigned long>(s.batches_synced),
                static_cast<unsigned long>(s.sync_losses), s.detected_baud, s.inverted ? 1 : 0);
  }
  return 0;
}
