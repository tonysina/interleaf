#pragma once

#include <initializer_list>
#include <string_view>

#include "HttpRedirectPolicy.h"

// Browsers send Origin on every WebSocket handshake and CORS does not apply,
// so the upload socket accepts a page only when it was served by this device's
// own portal (plain http on port 80). Non-browser clients send no Origin.
inline bool originMatchesHost(std::string_view origin, const std::string_view host) {
  constexpr std::string_view scheme = "http://";
  if (host.empty() || origin.size() <= scheme.size() ||
      !HttpRedirectPolicy::equalsIgnoreCase(origin.substr(0, scheme.size()), scheme))
    return false;
  origin.remove_prefix(scheme.size());
  if (origin.size() > host.size() && origin.substr(host.size()) == ":80") origin.remove_suffix(3);
  return HttpRedirectPolicy::equalsIgnoreCase(origin, host);
}

// True when origin is a page served by one of the device's hosts. A host that is
// down ("0.0.0.0", or "" for an AP that is off) never matches.
inline bool originNamesAnyHost(const std::string_view origin, const std::initializer_list<std::string_view> hosts) {
  for (const std::string_view host : hosts) {
    if (host != "0.0.0.0" && originMatchesHost(origin, host)) return true;
  }
  return false;
}
