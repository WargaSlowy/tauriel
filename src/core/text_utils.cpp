#include "tauriel/core/text_utils.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

std::string TrimStr(std::string s) {
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.back())) != 0) {
    s.pop_back();
  }
  while (!s.empty() &&
         std::isspace(static_cast<unsigned char>(s.front())) != 0) {
    s.erase(s.begin());
  }
  return s;
}

std::string LowerStr(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s) {
    out.push_back(
        static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return out;
}

std::string ReadSysfsLine(const std::string& path) {
  std::ifstream in(path);
  std::string line;
  if (!in || !std::getline(in, line)) {
    return {};
  }
  return line;
}

std::string SymlinkTarget(const std::string& path) {
  std::array<char, 4096> buf{};
  const ssize_t kLen = readlink(path.c_str(), buf.data(), buf.size() - 1);
  if (kLen <= 0) {
    return {};
  }
  buf[static_cast<std::size_t>(kLen)] = '\0';
  return {buf.data()};
}

std::string PathBase(const std::string& path) {
  if (path.empty() || path.back() == '/') {
    return {};
  }
  const std::size_t kSlash = path.find_last_of('/');
  return kSlash == std::string::npos ? path : path.substr(kSlash + 1);
}

std::vector<std::string> Tokenize(std::string_view text) {
  std::vector<std::string> tokens;
  std::istringstream ss{std::string(text)};
  std::string token;
  while (ss >> token) {
    tokens.push_back(token);
  }
  return tokens;
}

bool Contains(const std::vector<std::string>& tokens,
              const std::string& wanted) {
  return std::ranges::find(tokens, wanted) != tokens.end();
}

}  // namespace tauriel
