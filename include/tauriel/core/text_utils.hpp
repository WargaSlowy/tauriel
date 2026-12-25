#ifndef TAURIEL_CORE_TEXT_UTILS_HPP
#define TAURIEL_CORE_TEXT_UTILS_HPP

#include <string>
#include <string_view>
#include <vector>

namespace tauriel {

std::string TrimStr(std::string s);
std::string LowerStr(const std::string& s);
// Substring after the last '/', whole input when it has none, "" for
// "" or "/". Pure, no I/O.
std::string PathBase(const std::string& path);
std::string ReadSysfsLine(const std::string& path);
// Target of a symlink, or "" when unreadable/not a symlink.
std::string SymlinkTarget(const std::string& path);
std::vector<std::string> Tokenize(std::string_view text);
bool Contains(const std::vector<std::string>& tokens,
              const std::string& wanted);

}  // namespace tauriel

#endif  // TAURIEL_CORE_TEXT_UTILS_HPP
