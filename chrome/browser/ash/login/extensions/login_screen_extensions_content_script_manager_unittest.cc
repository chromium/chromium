// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/login/extensions/login_screen_extensions_content_script_manager.h"

#include <memory>
#include <string_view>
#include <vector>

#include "extensions/common/url_pattern.h"
#include "extensions/common/user_script.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash {
namespace {

std::unique_ptr<extensions::UserScript> MakeUserScript(
    const std::vector<std::string_view>& match_patterns) {
  auto script = std::make_unique<extensions::UserScript>();
  const int valid_schemes = extensions::UserScript::ValidUserScriptSchemes();
  for (std::string_view pattern_str : match_patterns) {
    URLPattern pattern(valid_schemes);
    EXPECT_EQ(URLPattern::ParseResult::kSuccess, pattern.Parse(pattern_str))
        << "Failed to parse pattern: " << pattern_str;
    script->add_url_pattern(pattern);
  }
  return script;
}

TEST(LoginScreenExtensionsContentScriptManagerTest, AllowedPatterns) {
  EXPECT_TRUE(LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
      *MakeUserScript({"https://*.cloud.imprivata.com/*"})));
  EXPECT_TRUE(LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
      *MakeUserScript({"https://idp.cloud.imprivata.com/*"})));
  EXPECT_TRUE(LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
      *MakeUserScript({"https://cloud.imprivata.com/*"})));
  EXPECT_TRUE(LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
      *MakeUserScript({"https://tenant.idp.cloud.imprivata.com/sso/*"})));
  EXPECT_TRUE(LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
      *MakeUserScript({"https://idp.cloud.imprivata.com/*",
                       "https://tenant.cloud.imprivata.com/auth/*"})));
}

TEST(LoginScreenExtensionsContentScriptManagerTest, DisallowedPatterns) {
  // Empty URL pattern set must be rejected.
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          extensions::UserScript()));

  // Wildcard / overly broad patterns that previously bypassed MatchesURL().
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"<all_urls>"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://*/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"*://*/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"*://*.cloud.imprivata.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"http://idp.cloud.imprivata.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"http://*.cloud.imprivata.com/*"})));

  // Parent/lookalike/unrelated domains.
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://*.imprivata.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://evilcloud.imprivata.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://cloud.imprivata.com.evil.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://www.example.com/*"})));

  // Multiple patterns where one is valid and another is disallowed.
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://*.cloud.imprivata.com/*",
                           "https://www.example.com/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://*.cloud.imprivata.com/*", "https://*/*"})));
  EXPECT_FALSE(
      LoginScreenExtensionsContentScriptManager::IsContentScriptAllowed(
          *MakeUserScript({"https://*.cloud.imprivata.com/*", "<all_urls>"})));
}

}  // namespace
}  // namespace ash
