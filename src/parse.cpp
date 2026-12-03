#include "parse.hpp"

#include <cctype>
#include <charconv>
#include <cmath>
#include <string>
#include <vector>

namespace tmon {
namespace {

std::string strip_ansi(std::string_view in) {
  std::string out;
  out.reserve(in.size());
  for (std::size_t i = 0; i < in.size(); ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c == 0x1b && i + 1 < in.size() && in[i + 1] == '[') {
      i += 2;
      while (i < in.size()) {
        const unsigned char e = static_cast<unsigned char>(in[i]);
        if (e >= 0x40 && e <= 0x7e) break;
        ++i;
      }
      continue;
    }
    if (c == '\r') continue;
    out.push_back(static_cast<char>(c));
  }
  return out;
}

std::vector<std::string> tokenize(std::string_view text) {
  std::vector<std::string> tokens;
  std::string cur;
  auto flush = [&] {
    if (!cur.empty()) {
      tokens.push_back(cur);
      cur.clear();
    }
  };
  for (char c : text) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f') flush();
    else cur.push_back(c);
  }
  flush();
  return tokens;
}

bool all_digits(std::string_view text) {
  if (text.empty()) return false;
  for (char c : text) {
    if (!std::isdigit(static_cast<unsigned char>(c))) return false;
  }
  return true;
}

bool is_ident(std::string_view token) {
  if (token.empty()) return false;
  const unsigned char first = static_cast<unsigned char>(token[0]);
  if (!(std::isalpha(first) || first == '_')) return false;
  for (char c : token) {
    const unsigned char u = static_cast<unsigned char>(c);
    if (!(std::isalnum(u) || u == '_')) return false;
  }
  return true;
}

bool is_date(std::string_view token) {
  return token.size() == 10 && token[4] == '-' && token[7] == '-' &&
         all_digits(token.substr(0, 4)) && all_digits(token.substr(5, 2)) &&
         all_digits(token.substr(8, 2));
}

bool is_time(std::string_view token) {
  if (token.size() < 8 || token[2] != ':' || token[5] != ':') return false;
  if (!all_digits(token.substr(0, 2)) || !all_digits(token.substr(3, 2)) ||
      !all_digits(token.substr(6, 2))) {
    return false;
  }
  if (token.size() == 8) return true;
  if (token[8] != '.' || token.size() == 9) return false;
  return all_digits(token.substr(9));
}

int parse_int(std::string_view token) {
  int value = 0;
  for (char c : token) value = value * 10 + (c - '0');
  return value;
}

// Milliseconds from the civil timestamp, interpreted as a fixed offset so
// deltas between two log lines do not depend on the local timezone.
std::int64_t stamp_to_ms(std::string_view date, std::string_view time) {
  const int year = parse_int(date.substr(0, 4));
  const unsigned month = static_cast<unsigned>(parse_int(date.substr(5, 2)));
  const unsigned day = static_cast<unsigned>(parse_int(date.substr(8, 2)));
  const int hour = parse_int(time.substr(0, 2));
  const int minute = parse_int(time.substr(3, 2));
  const int second = parse_int(time.substr(6, 2));
  int millis = 0;
  if (time.size() > 9) {
    const std::string_view frac = time.substr(9);
    int digits = 0;
    int value = 0;
    for (char c : frac) {
      if (digits == 3) break;
      value = value * 10 + (c - '0');
      ++digits;
    }
    while (digits < 3) {
      value *= 10;
      ++digits;
    }
    millis = value;
  }

  // Howard Hinnant's civil-from-days inverse. 1970-01-01 is day 0.
  int y = year;
  const unsigned m = month;
  const unsigned d = day;
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const std::int64_t days =
      static_cast<std::int64_t>(era) * 146097 + static_cast<std::int64_t>(doe) - 719468;

  return days * 86400000LL + static_cast<std::int64_t>(hour) * 3600000LL +
         static_cast<std::int64_t>(minute) * 60000LL +
         static_cast<std::int64_t>(second) * 1000LL + millis;
}

bool parse_number(std::string_view token, double& out) {
  if (token.empty()) return false;
  const char* begin = token.data();
  const char* end = begin + token.size();
  const auto result = std::from_chars(begin, end, out);
  return result.ec == std::errc{} && result.ptr == end && std::isfinite(out);
}

}  // namespace

ParseResult parse_log_line(std::string_view line) {
  ParseResult result;
  const std::string cleaned = strip_ansi(line);
  const std::vector<std::string> tokens = tokenize(cleaned);
  if (tokens.empty()) {
    result.blank = true;
    return result;
  }

  Parsed parsed;
  std::size_t index = 0;
  const bool dated = tokens.size() >= 2 && is_date(tokens[0]) && is_time(tokens[1]);
  if (dated) {
    parsed.timestamp = tokens[0] + " " + tokens[1];
    parsed.stamp_ms = stamp_to_ms(tokens[0], tokens[1]);
    index = 2;
  }

  if (!dated) {
    if (((tokens.size() - index) % 2) != 0) return result;
    for (; index < tokens.size(); index += 2) {
      double value = 0;
      if (!is_ident(tokens[index]) || !parse_number(tokens[index + 1], value)) return result;
      parsed.fields.push_back(Field{tokens[index], value});
    }
  } else {
    for (; index < tokens.size(); ++index) {
      if (index + 1 < tokens.size()) {
        double value = 0;
        if (is_ident(tokens[index]) && parse_number(tokens[index + 1], value)) {
          parsed.fields.push_back(Field{tokens[index], value});
          ++index;
        }
      }
    }
  }

  if (parsed.fields.empty()) return result;
  result.sample = std::move(parsed);
  return result;
}

}  // namespace tmon
