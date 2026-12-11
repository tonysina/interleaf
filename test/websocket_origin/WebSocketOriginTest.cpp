#include <gtest/gtest.h>

#include "WebSocketOrigin.h"

TEST(WebSocketOrigin, AcceptsThePortalItself) {
  EXPECT_TRUE(originMatchesHost("http://192.168.1.20", "192.168.1.20"));
  EXPECT_TRUE(originMatchesHost("http://192.168.1.20:80", "192.168.1.20"));
  EXPECT_TRUE(originMatchesHost("HTTP://InterLeaf.local", "interleaf.local"));
}

TEST(WebSocketOrigin, RejectsEveryOtherPage) {
  for (const char* origin :
       {"http://evil.example", "http://192.168.1.200", "http://192.168.1.2", "http://192.168.1.20:8080",
        "http://192.168.1.20:81", "https://192.168.1.20", "http://192.168.1.20.evil.example",
        "http://user@192.168.1.20", "null", "", "http://", "file://192.168.1.20", "http://192.168.1.20/"})
    EXPECT_FALSE(originMatchesHost(origin, "192.168.1.20")) << origin;
  // An unknown address (e.g. AP down: 0.0.0.0 is not passed) never matches.
  EXPECT_FALSE(originMatchesHost("http://", ""));
  EXPECT_FALSE(originMatchesHost("http://x", ""));
}

// The CSRF check on every mutating HTTP route and the upload socket share this decision.
TEST(WebSocketOrigin, AllowsOnlyPagesFromADeviceHost) {
  // Station IP, AP IP (AP on), hostname, mDNS name.
  const auto device = [](const char* origin, const char* apIp) {
    return originNamesAnyHost(origin, {"192.168.1.20", apIp, "InterLeaf-AABB", "interleaf.local"});
  };
  for (const char* origin :
       {"http://192.168.1.20", "http://192.168.4.1", "http://interleaf-aabb", "http://interleaf.local:80"})
    EXPECT_TRUE(device(origin, "192.168.4.1")) << origin;
  for (const char* origin : {"http://evil.example", "null", "", "http://0.0.0.0", "https://192.168.1.20"})
    EXPECT_FALSE(device(origin, "192.168.4.1")) << origin;
  // AP off: its stale address is passed as "" and must not match.
  EXPECT_FALSE(device("http://192.168.4.1", ""));
  // Interface down: 0.0.0.0 never matches.
  EXPECT_FALSE(originNamesAnyHost("http://0.0.0.0", {"0.0.0.0"}));
}
