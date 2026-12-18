// FH1-nx: Pure, SDK-free Forza Live Server Browser core (matching ForzaHorizon1-ReImagined #587).
// Handles host[:port] normalization, Ed25519-verified /servers.json parsing, /status parsing,
// HTTP response decoding, and server list merging/persistence.
#pragma once

#include "ed25519.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace forza::server_browser {

inline constexpr const char* kPublicServer = "forza-reimagined.playit.plus:56677";
inline constexpr uint16_t kDefaultUdpPort = 21200;
inline constexpr const char* kListPublicKeyHex =
    "876e24c0835accbccaad988934dca7ea64a2869818dd14565bad4ff1934f91f7";
inline constexpr const char* kListPath = "/servers.json";
inline constexpr const char* kStatusPath = "/status";
inline constexpr const char* kListFormat = "forza-live-servers-1";
inline constexpr const char* kListTag = "FORZA-SERVERS-V1\n";
inline constexpr size_t kMaxListBytes = 256u * 1024u;
inline constexpr size_t kMaxStatusBytes = 64u * 1024u;
inline constexpr size_t kMaxSavedServers = 50u;

enum class ServerKind : uint8_t {
  kMain = 0,
  kListed = 1,
  kAdded = 2,
};

struct ServerEntry {
  std::string name;
  std::string address;  // normalized host[:port]
  std::string region;
  std::string contact;
  std::string server_id;
  bool verified = false;
  ServerKind kind = ServerKind::kListed;
};

struct ServerStatus {
  bool checked = false;
  bool probing = false;
  bool up = false;
  int players = -1;  // -1 = unknown / not reported
  int ping_ms = -1;  // -1 = unknown
  std::string error;
};

struct HttpEndpoint {
  std::string host;
  uint16_t udp_port = 0;
  uint16_t http_port = 0;
};

namespace detail {

inline std::string TrimAscii(std::string_view sv) {
  size_t b = 0;
  size_t e = sv.size();
  while (b < e && std::isspace(static_cast<unsigned char>(sv[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(sv[e - 1]))) --e;
  return std::string(sv.substr(b, e - b));
}

inline std::string CollapseSpaces(std::string_view sv, size_t max_len) {
  std::string out;
  out.reserve(std::min(sv.size(), max_len));
  bool in_space = true;
  for (char c : sv) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (std::isspace(uc)) {
      if (!in_space && out.size() < max_len) {
        out.push_back(' ');
        in_space = true;
      }
    } else if (uc >= 0x20) {
      if (out.size() < max_len) out.push_back(c);
      in_space = false;
    }
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

inline bool DecodeHexBytes(std::string_view hex, uint8_t* out, size_t expected_bytes) {
  if (hex.size() != expected_bytes * 2) return false;
  auto nibble = [](char c) -> int {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
  };
  for (size_t i = 0; i < expected_bytes; ++i) {
    const int hi = nibble(hex[2 * i]);
    const int lo = nibble(hex[2 * i + 1]);
    if (hi < 0 || lo < 0) return false;
    out[i] = uint8_t((hi << 4) | lo);
  }
  return true;
}

inline bool ContainsAsciiICase(std::string_view haystack, std::string_view needle) {
  if (needle.empty() || haystack.size() < needle.size()) return false;
  for (size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
    bool match = true;
    for (size_t j = 0; j < needle.size(); ++j) {
      if (std::tolower(static_cast<unsigned char>(haystack[i + j])) !=
          std::tolower(static_cast<unsigned char>(needle[j]))) {
        match = false;
        break;
      }
    }
    if (match) return true;
  }
  return false;
}

inline std::string DecodeChunkedBody(std::string_view body) {
  std::string out;
  size_t pos = 0;
  while (pos < body.size()) {
    const size_t eol = body.find("\r\n", pos);
    if (eol == std::string_view::npos) break;
    std::string hex_len(body.substr(pos, eol - pos));
    const size_t semi = hex_len.find(';');
    if (semi != std::string::npos) hex_len.resize(semi);
    hex_len = TrimAscii(hex_len);
    if (hex_len.empty()) break;
    char* endp = nullptr;
    const unsigned long chunk_len = std::strtoul(hex_len.c_str(), &endp, 16);
    if (!endp || *endp != '\0') break;
    pos = eol + 2;
    if (chunk_len == 0) break;
    if (pos + chunk_len > body.size()) {
      out.append(body.substr(pos));
      break;
    }
    out.append(body.substr(pos, chunk_len));
    pos += chunk_len;
    if (pos + 2 <= body.size() && body[pos] == '\r' && body[pos + 1] == '\n') pos += 2;
  }
  return out;
}

// Self-contained RFC 8259 JSON cursor with bounded recursion depth.
class JsonCursor {
 public:
  explicit JsonCursor(std::string_view s) : s_(s) {}

  void SkipWs() {
    while (pos_ < s_.size() &&
           (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
      ++pos_;
    }
  }

  bool Eof() {
    SkipWs();
    return pos_ >= s_.size();
  }

  char Peek() {
    SkipWs();
    return pos_ < s_.size() ? s_[pos_] : '\0';
  }

  bool Consume(char c) {
    SkipWs();
    if (pos_ < s_.size() && s_[pos_] == c) {
      ++pos_;
      return true;
    }
    return false;
  }

  bool ParseString(std::string& out) {
    SkipWs();
    if (pos_ >= s_.size() || s_[pos_] != '"') return false;
    ++pos_;
    out.clear();
    while (pos_ < s_.size()) {
      const char c = s_[pos_++];
      if (c == '"') return true;
      if (static_cast<unsigned char>(c) < 0x20) return false;
      if (c == '\\') {
        if (pos_ >= s_.size()) return false;
        const char esc = s_[pos_++];
        switch (esc) {
          case '"': out.push_back('"'); break;
          case '\\': out.push_back('\\'); break;
          case '/': out.push_back('/'); break;
          case 'b': out.push_back('\b'); break;
          case 'f': out.push_back('\f'); break;
          case 'n': out.push_back('\n'); break;
          case 'r': out.push_back('\r'); break;
          case 't': out.push_back('\t'); break;
          case 'u': {
            unsigned cp = 0;
            if (!ParseHex4(cp)) return false;
            if (cp >= 0xD800 && cp <= 0xDBFF && pos_ + 6 <= s_.size() && s_[pos_] == '\\' &&
                s_[pos_ + 1] == 'u') {
              const size_t saved = pos_;
              pos_ += 2;
              unsigned low = 0;
              if (ParseHex4(low) && low >= 0xDC00 && low <= 0xDFFF) {
                cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
              } else {
                pos_ = saved;
              }
            }
            AppendUtf8(out, cp);
            break;
          }
          default: return false;
        }
      } else {
        out.push_back(c);
      }
    }
    return false;
  }

  bool ParseBool(bool& out) {
    SkipWs();
    if (s_.substr(pos_, 4) == "true") {
      pos_ += 4;
      out = true;
      return true;
    }
    if (s_.substr(pos_, 5) == "false") {
      pos_ += 5;
      out = false;
      return true;
    }
    return false;
  }

  bool ParseNumber(double& out, bool& is_int, int64_t& int_val) {
    SkipWs();
    const size_t start = pos_;
    if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
    if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
      pos_ = start;
      return false;
    }
    if (s_[pos_] == '0') {
      ++pos_;
    } else {
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    bool has_frac_or_exp = false;
    if (pos_ < s_.size() && s_[pos_] == '.') {
      has_frac_or_exp = true;
      ++pos_;
      if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
        pos_ = start;
        return false;
      }
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
      has_frac_or_exp = true;
      ++pos_;
      if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
      if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
        pos_ = start;
        return false;
      }
      while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }
    const std::string token(s_.substr(start, pos_ - start));
    char* endp = nullptr;
    out = std::strtod(token.c_str(), &endp);
    if (!endp || *endp != '\0' || !std::isfinite(out)) {
      pos_ = start;
      return false;
    }
    is_int = false;
    int_val = 0;
    if (!has_frac_or_exp) {
      char* iend = nullptr;
      const long long parsed = std::strtoll(token.c_str(), &iend, 10);
      if (iend && *iend == '\0') {
        is_int = true;
        int_val = int64_t(parsed);
      }
    }
    return true;
  }

  bool SkipValue(int depth = 0) {
    if (depth > 32) return false;
    const char c = Peek();
    if (c == '"') {
      std::string dummy;
      return ParseString(dummy);
    }
    if (c == '{') {
      Consume('{');
      if (Consume('}')) return true;
      for (;;) {
        std::string key;
        if (!ParseString(key) || !Consume(':') || !SkipValue(depth + 1)) return false;
        if (Consume(',')) continue;
        return Consume('}');
      }
    }
    if (c == '[') {
      Consume('[');
      if (Consume(']')) return true;
      for (;;) {
        if (!SkipValue(depth + 1)) return false;
        if (Consume(',')) continue;
        return Consume(']');
      }
    }
    if (c == 't' || c == 'f') {
      bool b = false;
      return ParseBool(b);
    }
    if (c == 'n') {
      if (s_.substr(pos_, 4) == "null") {
        pos_ += 4;
        return true;
      }
      return false;
    }
    double d = 0.0;
    bool is_int = false;
    int64_t iv = 0;
    return ParseNumber(d, is_int, iv);
  }

 private:
  bool ParseHex4(unsigned& out) {
    if (pos_ + 4 > s_.size()) return false;
    out = 0;
    for (int i = 0; i < 4; ++i) {
      const char h = s_[pos_++];
      out <<= 4;
      if (h >= '0' && h <= '9') out |= unsigned(h - '0');
      else if (h >= 'a' && h <= 'f') out |= unsigned(h - 'a' + 10);
      else if (h >= 'A' && h <= 'F') out |= unsigned(h - 'A' + 10);
      else return false;
    }
    return true;
  }

  static void AppendUtf8(std::string& out, unsigned cp) {
    if (cp < 0x80) {
      out.push_back(char(cp));
    } else if (cp < 0x800) {
      out.push_back(char(0xC0 | (cp >> 6)));
      out.push_back(char(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
      out.push_back(char(0xE0 | (cp >> 12)));
      out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(char(0x80 | (cp & 0x3F)));
    } else {
      out.push_back(char(0xF0 | (cp >> 18)));
      out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
      out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
      out.push_back(char(0x80 | (cp & 0x3F)));
    }
  }

  std::string_view s_;
  size_t pos_ = 0;
};

}  // namespace detail

// Parses host[:port] into lowercase host, UDP port, and HTTP port (UDP + 1).
// Rejects empty/malformed hosts, URLs with schemes/paths, and ports outside 1..65534.
inline bool ParseEndpoint(std::string_view raw, HttpEndpoint& out) {
  out = HttpEndpoint{};
  std::string s = detail::TrimAscii(raw);
  if (s.empty() || s.size() > 255) return false;
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));

  std::string host = s;
  uint16_t udp_port = kDefaultUdpPort;
  const size_t colon = s.rfind(':');
  if (colon != std::string::npos) {
    if (s.find(':') != colon) return false;  // reject multiple colons / schemes
    const std::string port_str = s.substr(colon + 1);
    if (port_str.empty() || port_str.size() > 5) return false;
    for (char c : port_str) {
      if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    const long p = std::strtol(port_str.c_str(), nullptr, 10);
    if (p < 1 || p > 65534) return false;
    udp_port = uint16_t(p);
    host = s.substr(0, colon);
  }
  if (host.empty() || host == "." || host == ".." || host.front() == '.' || host.back() == '.') {
    return false;
  }
  for (char c : host) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (!(std::isalnum(uc) || c == '.' || c == '-')) return false;
  }
  out.host = std::move(host);
  out.udp_port = udp_port;
  out.http_port = uint16_t(udp_port + 1);
  return true;
}

// Returns normalized lowercase host[:port] if valid, else empty string.
inline std::string NormalizeAddress(std::string_view raw) {
  HttpEndpoint ep;
  if (!ParseEndpoint(raw, ep)) return {};
  std::string s = detail::TrimAscii(raw);
  for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

inline bool IsMainAddress(std::string_view address) {
  return NormalizeAddress(address) == NormalizeAddress(kPublicServer);
}

// Parses raw HTTP/1.x response into status code and decoded body (supports chunked transfer).
inline bool ParseHttpResponse(std::string_view raw, int& out_status, std::string& out_body) {
  out_status = 0;
  out_body.clear();
  const size_t sep = raw.find("\r\n\r\n");
  if (sep == std::string_view::npos) return false;
  const std::string_view headers = raw.substr(0, sep);
  const size_t line_end = headers.find("\r\n");
  const std::string_view status_line =
      line_end == std::string_view::npos ? headers : headers.substr(0, line_end);
  const size_t sp = status_line.find(' ');
  if (sp == std::string_view::npos || sp + 4 > status_line.size()) return false;
  const std::string code_str(status_line.substr(sp + 1, 3));
  for (char c : code_str) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  out_status = std::atoi(code_str.c_str());

  const std::string_view body = raw.substr(sep + 4);
  if (detail::ContainsAsciiICase(headers, "transfer-encoding: chunked")) {
    out_body = detail::DecodeChunkedBody(body);
  } else {
    out_body.assign(body.data(), body.size());
  }
  return true;
}

// Verifies and parses a /servers.json document signed with Ed25519 LIST_KEY.
// `now_unix`: current Unix timestamp in seconds (if < 1577836800.0, expiry check is skipped for
// unset console clocks; otherwise rejects expired lists).
inline bool ParseSignedServerList(std::string_view json_body, std::string_view public_key_hex,
                                  double now_unix, std::vector<ServerEntry>& out_servers,
                                  std::string& out_error) {
  out_servers.clear();
  out_error.clear();

  ed25519::PublicKey pub{};
  if (!detail::DecodeHexBytes(public_key_hex, pub.data(), pub.size())) {
    out_error = "LIST KEY DAMAGED";
    return false;
  }

  // 1. Parse outer document: {"format", "list", "signature"}
  detail::JsonCursor cur(json_body);
  if (!cur.Consume('{')) {
    out_error = "NOT A SERVER LIST";
    return false;
  }
  std::string format, list_text, sig_hex;
  bool has_format = false, has_list = false, has_sig = false;
  if (!cur.Consume('}')) {
    for (;;) {
      std::string key;
      if (!cur.ParseString(key) || !cur.Consume(':')) {
        out_error = "NOT A SERVER LIST";
        return false;
      }
      if (key == "format") {
        if (!cur.ParseString(format)) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
        has_format = true;
      } else if (key == "list") {
        if (!cur.ParseString(list_text)) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
        has_list = true;
      } else if (key == "signature") {
        if (!cur.ParseString(sig_hex)) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
        has_sig = true;
      } else {
        if (!cur.SkipValue()) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
      }
      if (cur.Consume(',')) continue;
      if (!cur.Consume('}')) {
        out_error = "NOT A SERVER LIST";
        return false;
      }
      break;
    }
  }
  if (!has_format || !has_list || !has_sig || format != kListFormat) {
    out_error = "NOT A SERVER LIST";
    return false;
  }

  // 2. Verify Ed25519 signature over "FORZA-SERVERS-V1\n" + list_text
  ed25519::Signature sig{};
  if (!detail::DecodeHexBytes(sig_hex, sig.data(), sig.size())) {
    out_error = "INVALID SIGNATURE";
    return false;
  }
  const std::string signed_msg = std::string(kListTag) + list_text;
  if (!ed25519::Verify(pub, signed_msg, sig)) {
    out_error = "INVALID SIGNATURE";
    return false;
  }

  // 3. Parse inner list JSON: {"expires": <num>, "servers": [...]}
  detail::JsonCursor inner(list_text);
  if (!inner.Consume('{')) {
    out_error = "NOT A SERVER LIST";
    return false;
  }
  bool has_expires = false;
  bool has_servers = false;
  double expires = 0.0;
  std::vector<ServerEntry> parsed;
  std::set<std::string> seen;

  if (!inner.Consume('}')) {
    for (;;) {
      std::string key;
      if (!inner.ParseString(key) || !inner.Consume(':')) {
        out_error = "NOT A SERVER LIST";
        return false;
      }
      if (key == "expires") {
        bool is_int = false;
        int64_t iv = 0;
        if (!inner.ParseNumber(expires, is_int, iv)) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
        has_expires = true;
      } else if (key == "servers") {
        if (!inner.Consume('[')) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
        has_servers = true;
        if (!inner.Consume(']')) {
          for (;;) {
            if (inner.Peek() == '{') {
              inner.Consume('{');
              std::string name, address, region, contact, sid;
              bool verified = false;
              bool is_main = false;
              if (!inner.Consume('}')) {
                for (;;) {
                  std::string fk;
                  if (!inner.ParseString(fk) || !inner.Consume(':')) {
                    out_error = "NOT A SERVER LIST";
                    return false;
                  }
                  if (fk == "name" && inner.Peek() == '"') {
                    if (!inner.ParseString(name)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "address" && inner.Peek() == '"') {
                    if (!inner.ParseString(address)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "region" && inner.Peek() == '"') {
                    if (!inner.ParseString(region)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "contact" && inner.Peek() == '"') {
                    if (!inner.ParseString(contact)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "id" && inner.Peek() == '"') {
                    if (!inner.ParseString(sid)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "verified" && (inner.Peek() == 't' || inner.Peek() == 'f')) {
                    if (!inner.ParseBool(verified)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else if (fk == "main" && (inner.Peek() == 't' || inner.Peek() == 'f')) {
                    if (!inner.ParseBool(is_main)) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  } else {
                    if (!inner.SkipValue()) {
                      out_error = "NOT A SERVER LIST";
                      return false;
                    }
                  }
                  if (inner.Consume(',')) continue;
                  if (!inner.Consume('}')) {
                    out_error = "NOT A SERVER LIST";
                    return false;
                  }
                  break;
                }
              }
              const std::string clean_name = detail::CollapseSpaces(name, 48);
              const std::string norm_addr = NormalizeAddress(address);
              if (!clean_name.empty() && !norm_addr.empty() && seen.insert(norm_addr).second) {
                ServerEntry e;
                e.name = clean_name;
                e.address = norm_addr;
                e.region = detail::CollapseSpaces(region, 32);
                e.contact = detail::CollapseSpaces(contact, 120);
                e.server_id = detail::CollapseSpaces(sid, 64);
                e.verified = verified;
                e.kind = (is_main && parsed.empty()) ? ServerKind::kMain : ServerKind::kListed;
                parsed.push_back(std::move(e));
              }
            } else {
              if (!inner.SkipValue()) {
                out_error = "NOT A SERVER LIST";
                return false;
              }
            }
            if (inner.Consume(',')) continue;
            if (!inner.Consume(']')) {
              out_error = "NOT A SERVER LIST";
              return false;
            }
            break;
          }
        }
      } else {
        if (!inner.SkipValue()) {
          out_error = "NOT A SERVER LIST";
          return false;
        }
      }
      if (inner.Consume(',')) continue;
      if (!inner.Consume('}')) {
        out_error = "NOT A SERVER LIST";
        return false;
      }
      break;
    }
  }

  if (!has_expires || !has_servers) {
    out_error = "NOT A SERVER LIST";
    return false;
  }
  // Only enforce expiry when clock looks valid (>= 2020-01-01 UTC) so unset Switch RTC won't fail.
  if (now_unix >= 1577836800.0 && now_unix > expires) {
    out_error = "LIST EXPIRED (CHECK CLOCK)";
    return false;
  }

  out_servers = std::move(parsed);
  return true;
}

// Parses GET /status JSON body: expects {"server": "forza-live", "players": <non-negative int>}.
inline bool ParseStatusJson(std::string_view json_body, int& out_players, std::string& out_error) {
  out_players = -1;
  out_error.clear();
  detail::JsonCursor cur(json_body);
  if (!cur.Consume('{')) {
    out_error = "NOT A FORZA LIVE SERVER";
    return false;
  }
  std::string server_tag;
  bool has_server = false;
  int players = -1;
  if (!cur.Consume('}')) {
    for (;;) {
      std::string key;
      if (!cur.ParseString(key) || !cur.Consume(':')) {
        out_error = "BAD STATUS JSON";
        return false;
      }
      if (key == "server" && cur.Peek() == '"') {
        if (!cur.ParseString(server_tag)) {
          out_error = "BAD STATUS JSON";
          return false;
        }
        has_server = true;
      } else if (key == "players") {
        double num = 0.0;
        bool is_int = false;
        int64_t iv = 0;
        if (cur.ParseNumber(num, is_int, iv)) {
          if (is_int && iv >= 0 && iv <= 1000000) players = int(iv);
        } else if (!cur.SkipValue()) {
          out_error = "BAD STATUS JSON";
          return false;
        }
      } else {
        if (!cur.SkipValue()) {
          out_error = "BAD STATUS JSON";
          return false;
        }
      }
      if (cur.Consume(',')) continue;
      if (!cur.Consume('}')) {
        out_error = "BAD STATUS JSON";
        return false;
      }
      break;
    }
  }
  if (!has_server || server_tag != "forza-live") {
    out_error = "NOT A FORZA LIVE SERVER";
    return false;
  }
  out_players = players;
  return true;
}

// Parses comma-separated saved server addresses, normalizing and deduplicating.
inline std::vector<std::string> ParseSavedList(std::string_view csv) {
  std::vector<std::string> out;
  std::set<std::string> seen;
  size_t pos = 0;
  while (pos <= csv.size()) {
    const size_t comma = csv.find(',', pos);
    const std::string_view tok =
        comma == std::string_view::npos ? csv.substr(pos) : csv.substr(pos, comma - pos);
    const std::string norm = NormalizeAddress(tok);
    if (!norm.empty() && !IsMainAddress(norm) && seen.insert(norm).second) {
      out.push_back(norm);
    }
    if (comma == std::string_view::npos) break;
    pos = comma + 1;
  }
  if (out.size() > kMaxSavedServers) {
    out.erase(out.begin(), out.begin() + ptrdiff_t(out.size() - kMaxSavedServers));
  }
  return out;
}

inline std::string FormatSavedList(const std::vector<std::string>& addrs) {
  std::string out;
  for (size_t i = 0; i < addrs.size(); ++i) {
    if (i) out.push_back(',');
    out += addrs[i];
  }
  return out;
}

// Builds the ordered Server Browser list: Main Server -> Listed Community Servers -> Saved/Active Custom Servers.
inline std::vector<ServerEntry> MergeEntries(const std::vector<ServerEntry>& listed,
                                             const std::vector<std::string>& saved,
                                             std::string_view active_address) {
  ServerEntry main_entry;
  bool found_main = false;
  for (const auto& s : listed) {
    if (s.kind == ServerKind::kMain) {
      main_entry = s;
      found_main = true;
      break;
    }
  }
  if (!found_main) {
    main_entry.name = "Forza Live (Main)";
    main_entry.address = kPublicServer;
    main_entry.verified = true;
    main_entry.kind = ServerKind::kMain;
  }

  std::vector<ServerEntry> rows;
  std::set<std::string> seen;
  rows.push_back(main_entry);
  seen.insert(NormalizeAddress(main_entry.address));
  seen.insert(NormalizeAddress(kPublicServer));

  for (const auto& s : listed) {
    const std::string norm = NormalizeAddress(s.address);
    if (!norm.empty() && seen.insert(norm).second) {
      rows.push_back(s);
    }
  }
  for (const auto& addr : saved) {
    const std::string norm = NormalizeAddress(addr);
    if (!norm.empty() && seen.insert(norm).second) {
      ServerEntry e;
      e.name = norm;
      e.address = norm;
      e.kind = ServerKind::kAdded;
      rows.push_back(std::move(e));
    }
  }
  const std::string active_norm = NormalizeAddress(active_address);
  if (!active_norm.empty() && seen.insert(active_norm).second) {
    ServerEntry e;
    e.name = active_norm;
    e.address = active_norm;
    e.kind = ServerKind::kAdded;
    rows.push_back(std::move(e));
  }
  return rows;
}

}  // namespace forza::server_browser
