// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/web_test/renderer/test_runner_utils.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "url/gurl.h"

namespace content {

namespace {

struct ResourceScriptRedirect {
  std::string_view from;
  std::string_view to;
};

// Paths are relative to `chromium/src/`.
// LINT.IfChange(WPTResourceScripts)
constexpr ResourceScriptRedirect kWPTResourceScriptRedirects[] = {
    {"/third_party/blink/web_tests/resources/check-layout-th.js",
     "/third_party/blink/web_tests/external/wpt/resources/check-layout-th.js"},
    {"/third_party/blink/web_tests/resources/testdriver-actions.js",
     "/third_party/wpt_tools/src/resources/testdriver-actions.js"},
    {"/third_party/blink/web_tests/resources/testdriver.js",
     "/third_party/wpt_tools/src/resources/testdriver.js"},
    {"/third_party/blink/web_tests/resources/testharness.js",
     "/third_party/blink/web_tests/external/wpt/resources/testharness.js"},
};
// LINT.ThenChange(//third_party/blink/tools/blinkpy/common/path_finder.py:WPTResourceScripts)

}  // namespace

// static
std::map<std::string_view, std::string_view>
TestRunnerUtils::ParseWebSettingsString(std::string_view web_settings) {
  std::map<std::string_view, std::string_view> settings;
  base::StringViewPairs key_value_pairs;
  base::SplitStringIntoKeyValueViewPairs(web_settings, ':', ',',
                                         &key_value_pairs);
  for (auto& [key, value] : key_value_pairs) {
    std::string_view trimmed_key =
        base::TrimWhitespaceASCII(key, base::TRIM_ALL);
    std::string_view trimmed_value =
        base::TrimWhitespaceASCII(value, base::TRIM_ALL);
    if (!trimmed_key.empty() && !trimmed_value.empty()) {
      settings[trimmed_key] = trimmed_value;
    }
  }

  return settings;
}

// static
GURL TestRunnerUtils::RedirectWPTResourceScript(const GURL& url) {
  if (!url.SchemeIsFile()) {
    return url;
  }
  std::string_view path = url.path();
  for (const auto& [from, to] : kWPTResourceScriptRedirects) {
    if (std::optional<std::string_view> prefix =
            base::RemoveSuffix(path, from)) {
      std::string new_path = base::StrCat({*prefix, to});
      GURL::Replacements replacements;
      replacements.SetPathStr(new_path);
      return url.ReplaceComponents(replacements);
    }
  }
  return url;
}

}  // namespace content
