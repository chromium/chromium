// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/with_feature_override.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#include "chrome/common/extensions/manifest_tests/chrome_manifest_test.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/install_warning.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/manifest_handler.h"
#include "extensions/common/mojom/manifest.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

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

// Returns MV3 manifest JSON with `homepage_url_json` as the
// "agent.homepage_url" value.
std::string GetAgentHomepageManifestJson(const char* homepage_url_json) {
  return GetManifestJson(
      base::StringPrintf(R"({"homepage_url": %s})", homepage_url_json).c_str());
}

// Returns MV3 manifest JSON with `default_flyout_json` as the
// "agent.default_flyout" value.
std::string GetAgentDefaultFlyoutManifestJson(const char* default_flyout_json) {
  return GetManifestJson(
      base::StringPrintf(R"({"default_flyout": %s})", default_flyout_json)
          .c_str());
}

scoped_refptr<Extension> CreateUnpackedExtension(const base::FilePath& dir,
                                                 base::DictValue agent_dict,
                                                 std::u16string* error) {
  base::DictValue manifest;
  manifest.Set("name", "Test");
  manifest.Set("version", "1.0");
  manifest.Set("manifest_version", 3);
  manifest.Set("agent", std::move(agent_dict));
  return Extension::Create(dir, mojom::ManifestLocation::kUnpacked, manifest,
                           Extension::NO_FLAGS, "", error);
}

constexpr char kTestExtensionId[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

}  // namespace

// Loads manifests with the `kApiAgent` feature enabled.
class AgentManifestTest : public ChromeManifestTest {
 protected:
  // ManifestTest:
  std::string GetTestExtensionID() const override { return kTestExtensionId; }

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
  EXPECT_TRUE(AgentInfo::GetHomepageURL(*extension).is_empty());
  EXPECT_TRUE(AgentInfo::GetDefaultFlyoutURL(*extension).is_empty());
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

// Tests that omitting "agent.homepage_url" yields an empty homepage URL.
TEST_F(AgentManifestTest, HomepageUrlOmitted) {
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(ManifestData::FromJSON(GetManifestJson("{}")),
                           mojom::ManifestLocation::kUnpacked);
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(AgentInfo::IsAgent(*extension));
  EXPECT_TRUE(AgentInfo::GetHomepageURL(*extension).is_empty());
  EXPECT_TRUE(AgentInfo::GetDefaultFlyoutURL(*extension).is_empty());
}

// Tests that valid relative "agent.default_flyout" paths resolve against the
// extension's resource URL.
TEST_F(AgentManifestTest, DefaultFlyoutRelativePath) {
  for (const char* path : {"flyout.html", "/ui/flyout.html?tab=1#top"}) {
    SCOPED_TRACE(path);
    scoped_refptr<Extension> extension = LoadAndExpectSuccess(
        ManifestData::FromJSON(GetAgentDefaultFlyoutManifestJson(
            base::StringPrintf(R"("%s")", path).c_str())),
        mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
    EXPECT_EQ(extension->GetResourceURL(path),
              AgentInfo::GetDefaultFlyoutURL(*extension));
  }
}

// Tests that non-relative or invalid "agent.default_flyout" values fail load.
TEST_F(AgentManifestTest, DefaultFlyoutInvalid) {
  for (
      const char* value : {
          "123",
          "true",
          "null",
          "[]",
          "{}",
          R"("")",
          R"("/")",
          R"("https://example.com/flyout.html")",
          R"("http://example.com/flyout.html")",
          R"("chrome://settings")",
          "\"javascript:alert(1)\"",
          R"("file:///etc/passwd")",
          R"("data:text/html,hi")",
          R"("//evil.com/flyout.html")",
          R"("chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/flyout.html")",
          R"("filesystem:chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/temporary/flyout.html")",
          R"("blob:chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/00000000-0000-0000-0000-000000000000")",
      }) {
    SCOPED_TRACE(value);
    LoadAndExpectError(
        ManifestData::FromJSON(GetAgentDefaultFlyoutManifestJson(value)),
        u"Invalid value for 'agent.default_flyout'.",
        mojom::ManifestLocation::kUnpacked);
  }
}

// Tests that a relative "agent.default_flyout" pointing to an existing file on
// disk passes validation.
TEST_F(AgentManifestTest, ValidateDefaultFlyoutFileExists) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().AppendASCII("flyout.html"),
                              "<html></html>"));

  for (const char* path : {"flyout.html", "flyout.html?tab=1#top"}) {
    SCOPED_TRACE(path);
    std::u16string parse_error;
    scoped_refptr<Extension> extension = CreateUnpackedExtension(
        temp_dir.GetPath(), base::DictValue().Set("default_flyout", path),
        &parse_error);
    ASSERT_TRUE(extension) << parse_error;

    std::string validate_error;
    std::vector<InstallWarning> warnings;
    EXPECT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                   &validate_error, &warnings));
    EXPECT_TRUE(validate_error.empty());
    EXPECT_TRUE(warnings.empty());
  }
}

// Tests that a relative "agent.default_flyout" pointing to a missing file fails
// validation.
TEST_F(AgentManifestTest, ValidateDefaultFlyoutFileMissing) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  std::u16string parse_error;
  scoped_refptr<Extension> extension = CreateUnpackedExtension(
      temp_dir.GetPath(),
      base::DictValue().Set("default_flyout", "missing_flyout.html"),
      &parse_error);
  ASSERT_TRUE(extension) << parse_error;

  std::string validate_error;
  std::vector<InstallWarning> warnings;
  EXPECT_FALSE(ManifestHandler::ValidateExtension(extension.get(),
                                                  &validate_error, &warnings));
  EXPECT_EQ("Agent default_flyout file path must exist.", validate_error);
}

// Tests that valid relative extension paths resolve against the extension's
// resource URL.
TEST_F(AgentManifestTest, HomepageUrlRelativePath) {
  for (const char* path : {"newtab.html", "/pages/home.html?tab=1#top"}) {
    SCOPED_TRACE(path);
    scoped_refptr<Extension> extension = LoadAndExpectSuccess(
        ManifestData::FromJSON(GetAgentHomepageManifestJson(
            base::StringPrintf(R"("%s")", path).c_str())),
        mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
    EXPECT_EQ(extension->GetResourceURL(path),
              AgentInfo::GetHomepageURL(*extension));
  }
}

// Tests that valid https:// URLs, and http:// URLs on localhost, are accepted
// as-is.
TEST_F(AgentManifestTest, HomepageUrlHttpsAndLocalhost) {
  for (const char* url :
       {"https://example.com/", "https://example.com/chat?tab=1#top",
        "http://localhost:8080/chat", "http://127.0.0.1:8080/"}) {
    SCOPED_TRACE(url);
    scoped_refptr<Extension> extension = LoadAndExpectSuccess(
        ManifestData::FromJSON(GetAgentHomepageManifestJson(
            base::StringPrintf(R"("%s")", url).c_str())),
        mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
    EXPECT_EQ(GURL(url), AgentInfo::GetHomepageURL(*extension));
  }
}

// Tests that http:// is only accepted on localhost, and only if the extension
// is unpacked.
TEST_F(AgentManifestTest, HomepageUrlInsecure) {
  constexpr struct {
    const char* url;
    mojom::ManifestLocation location;
  } kTestCases[] = {
      {"http://example.com/", mojom::ManifestLocation::kUnpacked},
      {"http://example.com/", mojom::ManifestLocation::kInternal},
      {"http://localhost:8080/", mojom::ManifestLocation::kInternal},
  };
  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.url);
    LoadAndExpectError(
        ManifestData::FromJSON(GetAgentHomepageManifestJson(
            base::StringPrintf(R"("%s")", test_case.url).c_str())),
        u"'agent.homepage_url' must use HTTPS. Unpacked "
        u"extensions can also use HTTP on localhost.",
        test_case.location);
  }
}

// Tests that invalid "agent.homepage_url" values fail the load.
TEST_F(AgentManifestTest, HomepageUrlInvalid) {
  for (
      const char* value : {
          "123",
          "true",
          "null",
          "[]",
          "{}",
          R"("")",
          R"("/")",
          R"("chrome://settings")",
          "\"javascript:alert(1)\"",
          R"("file:///etc/passwd")",
          R"("data:text/html,hi")",
          R"("//evil.com/page")",
          R"("chrome-extension://aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/page.html")",
          R"("filesystem:chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/temporary/page.html")",
          R"("blob:chrome-extension://bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/00000000-0000-0000-0000-000000000000")",
      }) {
    SCOPED_TRACE(value);
    LoadAndExpectError(
        ManifestData::FromJSON(GetAgentHomepageManifestJson(value)),
        u"Invalid value for 'agent.homepage_url'.",
        mojom::ManifestLocation::kUnpacked);
  }
}

// Tests that a relative "agent.homepage_url" pointing to an existing file on
// disk passes validation.
TEST_F(AgentManifestTest, ValidateHomepageUrlRelativeFileExists) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().AppendASCII("newtab.html"),
                              "<html></html>"));

  for (const char* path : {"newtab.html", "newtab.html?tab=1#top"}) {
    SCOPED_TRACE(path);
    std::u16string parse_error;
    scoped_refptr<Extension> extension = CreateUnpackedExtension(
        temp_dir.GetPath(), base::DictValue().Set("homepage_url", path),
        &parse_error);
    ASSERT_TRUE(extension) << parse_error;

    std::string validate_error;
    std::vector<InstallWarning> warnings;
    EXPECT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                   &validate_error, &warnings));
    EXPECT_TRUE(validate_error.empty());
    EXPECT_TRUE(warnings.empty());
  }
}

// Tests that a relative "agent.homepage_url" pointing to a missing file fails
// validation.
TEST_F(AgentManifestTest, ValidateHomepageUrlRelativeFileMissing) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  std::u16string parse_error;
  scoped_refptr<Extension> extension = CreateUnpackedExtension(
      temp_dir.GetPath(),
      base::DictValue().Set("homepage_url", "does_not_exist.html"),
      &parse_error);
  ASSERT_TRUE(extension) << parse_error;

  std::string validate_error;
  std::vector<InstallWarning> warnings;
  EXPECT_FALSE(ManifestHandler::ValidateExtension(extension.get(),
                                                  &validate_error, &warnings));
  EXPECT_EQ("Agent homepage_url file path must exist.", validate_error);
}

// Tests that an https:// "agent.homepage_url" passes validation without any
// file on disk.
TEST_F(AgentManifestTest, ValidateHomepageUrlHttpsDoesNotRequireFile) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  std::u16string parse_error;
  scoped_refptr<Extension> extension = CreateUnpackedExtension(
      temp_dir.GetPath(),
      base::DictValue().Set("homepage_url", "https://example.com/"),
      &parse_error);
  ASSERT_TRUE(extension) << parse_error;

  std::string validate_error;
  std::vector<InstallWarning> warnings;
  EXPECT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings));
  EXPECT_TRUE(validate_error.empty());
  EXPECT_TRUE(warnings.empty());
}

// Tests that omitting "agent.homepage_url" passes validation.
TEST_F(AgentManifestTest, ValidateHomepageUrlOmitted) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  std::u16string parse_error;
  scoped_refptr<Extension> extension = CreateUnpackedExtension(
      temp_dir.GetPath(), base::DictValue(), &parse_error);
  ASSERT_TRUE(extension) << parse_error;

  std::string validate_error;
  std::vector<InstallWarning> warnings;
  EXPECT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings));
  EXPECT_TRUE(validate_error.empty());
  EXPECT_TRUE(warnings.empty());
}

// Tests that the "agent" key is available on the stable channel when
// `kApiAgent` is enabled.
TEST_F(AgentManifestTest, AvailableOnStableChannel) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  ManifestData manifest = ManifestData::FromJSON(
      GetAgentHomepageManifestJson(R"("https://example.com/")"));
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(manifest, mojom::ManifestLocation::kUnpacked);
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(AgentInfo::IsAgent(*extension));
  EXPECT_EQ(GURL("https://example.com/"),
            AgentInfo::GetHomepageURL(*extension));
}

// Tests that the "agent" key is available for regular (internal / Chrome Web
// Store) extensions when `kApiAgent` is enabled.
TEST_F(AgentManifestTest, AvailableForInternalLocation) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(ManifestData::FromJSON(GetManifestJson("{}")),
                           mojom::ManifestLocation::kInternal);
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(AgentInfo::IsAgent(*extension));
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
// - With the feature on, `"agent"` loads without warnings and populates agent
//   info.
// - With the feature off, Chrome warns and loads the extension without agent
//   info.
TEST_P(AgentManifestFeatureTest, FeatureGating) {
  ScopedCurrentChannel stable(version_info::Channel::STABLE);
  ManifestData manifest = ManifestData::FromJSON(GetManifestJson(
      R"({"homepage_url": "https://example.com/", "default_flyout": "flyout.html"})"));
  if (IsParamFeatureEnabled()) {
    scoped_refptr<Extension> extension =
        LoadAndExpectSuccess(manifest, mojom::ManifestLocation::kUnpacked);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(extension->install_warnings().empty());
    EXPECT_TRUE(AgentInfo::IsAgent(*extension));
    EXPECT_EQ(GURL("https://example.com/"),
              AgentInfo::GetHomepageURL(*extension));
    EXPECT_EQ(extension->GetResourceURL("flyout.html"),
              AgentInfo::GetDefaultFlyoutURL(*extension));
    return;
  }

  scoped_refptr<Extension> extension = LoadAndExpectWarning(
      manifest, "'agent' requires the 'ApiAgent' feature flag to be enabled.",
      mojom::ManifestLocation::kUnpacked);
  ASSERT_TRUE(extension);
  EXPECT_FALSE(AgentInfo::IsAgent(*extension));
  EXPECT_TRUE(AgentInfo::GetHomepageURL(*extension).is_empty());
  EXPECT_TRUE(AgentInfo::GetDefaultFlyoutURL(*extension).is_empty());
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(AgentManifestFeatureTest);

}  // namespace extensions
