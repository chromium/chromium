// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/version_info/channel.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/common/extensions/manifest_tests/chrome_manifest_test.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace extensions {

namespace {

// Returns MV3 manifest JSON with `agent` as the "agent" key's value.
std::string GetManifestJson(const char* agent) {
  constexpr char kManifestStub[] =
      R"({
        "name": "Test",
        "version": "1.0",
        "manifest_version": 3,
        "agent": %s
      })";
  return base::StringPrintf(kManifestStub, agent);
}

}  // namespace

// Loads manifests with the `kApiAgent` feature enabled.
class AgentManifestTest : public ChromeManifestTest {
 private:
  base::test::ScopedFeatureList feature_list_{extensions_features::kApiAgent};
};

// Tests that an extension without an "agent" key loads without warnings and is
// not marked as an agent.
TEST_F(AgentManifestTest, NoAgentKey) {
  constexpr char kManifest[] = R"({
    "name": "Test",
    "version": "1.0",
    "manifest_version": 3
  })";
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(ManifestData::FromJSON(kManifest));
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_FALSE(AgentInfo::IsAgent(*extension));
}

// Tests that an "agent" key that is not a dictionary fails the load.
TEST_F(AgentManifestTest, NonDictionaryValue) {
  for (const char* value : {R"("")", "[]", "true", "1", "null"}) {
    SCOPED_TRACE(value);
    LoadAndExpectError(ManifestData::FromJSON(GetManifestJson(value)),
                       manifest_errors::kInvalidAgent,
                       mojom::ManifestLocation::kUnpacked);
  }
}

// Tests that the "agent" key is restricted to the canary channel or newer.
TEST_F(AgentManifestTest, ChannelRestriction) {
  ManifestData manifest = ManifestData::FromJSON(GetManifestJson("{}"));
  {
    ScopedCurrentChannel canary(version_info::Channel::CANARY);
    scoped_refptr<Extension> extension =
        LoadAndExpectSuccess(manifest, mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
  }
  {
    ScopedCurrentChannel dev(version_info::Channel::DEV);
    scoped_refptr<Extension> extension = LoadAndExpectWarning(
        manifest,
        "'agent' requires canary channel or newer, but this is the dev "
        "channel.",
        mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_FALSE(AgentInfo::IsAgent(*extension));
  }
}

// Tests that the "agent" key is restricted to unpacked extensions.
TEST_F(AgentManifestTest, RequiresUnpackedLocation) {
  scoped_refptr<Extension> extension = LoadAndExpectWarning(
      ManifestData::FromJSON(GetManifestJson("{}")),
      "'agent' is not allowed for specified install location.",
      mojom::ManifestLocation::kInternal);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(AgentInfo::IsAgent(*extension));
}

// Tests that the "agent" key requires Manifest V3.
TEST_F(AgentManifestTest, RequiresManifestV3) {
  constexpr char kManifest[] = R"({
    "name": "Test",
    "version": "1.0",
    "manifest_version": 2,
    "agent": {}
  })";
  // Unpacked Manifest V2 extensions also get a deprecation warning.
  scoped_refptr<Extension> extension = LoadAndExpectWarnings(
      ManifestData::FromJSON(kManifest),
      {manifest_errors::kManifestV2IsDeprecatedWarning,
       "'agent' requires manifest version of at least 3."},
      mojom::ManifestLocation::kUnpacked);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(AgentInfo::IsAgent(*extension));
}

// Loads manifests with the `kApiAgent` feature on or off.
class AgentManifestFeatureTest : public base::test::WithFeatureOverride,
                                 public ChromeManifestTest {
 public:
  AgentManifestFeatureTest()
      : WithFeatureOverride(extensions_features::kApiAgent) {}
};

// Tests that `kApiAgent` gates parsing of the "agent" key.
// - With the feature on, `"agent": {}` loads without warnings and marks the
//   extension as an agent.
// - With the feature off, Chrome warns and loads the extension without agent
//   info.
TEST_P(AgentManifestFeatureTest, FeatureGating) {
  ManifestData manifest = ManifestData::FromJSON(GetManifestJson("{}"));
  if (IsParamFeatureEnabled()) {
    scoped_refptr<Extension> extension =
        LoadAndExpectSuccess(manifest, mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
    return;
  }

  scoped_refptr<Extension> extension = LoadAndExpectWarning(
      manifest, "'agent' requires the 'ApiAgent' feature flag to be enabled.",
      mojom::ManifestLocation::kUnpacked);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(AgentInfo::IsAgent(*extension));
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(AgentManifestFeatureTest);

}  // namespace extensions
