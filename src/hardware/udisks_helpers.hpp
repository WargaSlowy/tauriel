#ifndef TAURIEL_SRC_HARDWARE_UDISKS_HELPERS_HPP
#define TAURIEL_SRC_HARDWARE_UDISKS_HELPERS_HPP

#include <systemd/sd-bus.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace tauriel::detail {

struct SdBusDeleter {
  void operator()(sd_bus* bus) const { sd_bus_flush_close_unref(bus); }
};

struct SdMessageDeleter {
  void operator()(sd_bus_message* message) const {
    sd_bus_message_unref(message);
  }
};

struct SdError {
  sd_bus_error value{};
  SdError() = default;
  SdError(const SdError&) = delete;
  SdError& operator=(const SdError&) = delete;
  ~SdError() { sd_bus_error_free(&value); }
  sd_bus_error* Out() {
    sd_bus_error_free(&value);
    value = {};
    return &value;
  }
};

using SdBusPtr = std::unique_ptr<sd_bus, SdBusDeleter>;
using SdMessagePtr = std::unique_ptr<sd_bus_message, SdMessageDeleter>;

inline std::optional<std::string> SdBusObjectPathProperty(
    sd_bus* bus, const std::string& path, const char* interface,
    const char* name) {
  SdError error;
  sd_bus_message* raw = nullptr;
  if (sd_bus_get_property(bus, "org.freedesktop.UDisks2", path.c_str(),
                          interface, name, error.Out(), &raw, "o") < 0) {
    return std::nullopt;
  }
  SdMessagePtr reply(raw);
  const char* value = nullptr;
  if (sd_bus_message_read(reply.get(), "o", &value) < 0 || value == nullptr) {
    return std::nullopt;
  }
  return std::string(value);
}

template <typename T>
inline std::optional<T> SdBusTrivialProperty(sd_bus* bus,
                                             const std::string& path,
                                             const char* interface,
                                             const char* name, char type) {
  T value{};
  SdError error;
  if (sd_bus_get_property_trivial(bus, "org.freedesktop.UDisks2", path.c_str(),
                                  interface, name, error.Out(), type,
                                  &value) < 0) {
    return std::nullopt;
  }
  return value;
}

}  // namespace tauriel::detail

#endif  // TAURIEL_SRC_HARDWARE_UDISKS_HELPERS_HPP
