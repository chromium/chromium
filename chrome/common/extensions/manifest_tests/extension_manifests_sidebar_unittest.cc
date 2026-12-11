// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/cstring_view.h"
#include "base/strings/stringprintf.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/values_test_util.h"
#include "base/test/with_feature_override.h"
#include "chrome/common/extensions/api/sidebar/sidebar_info.h"
#include "chrome/common/extensions/manifest_tests/chrome_manifest_test.h"
#include "components/version_info/channel.h"
#include "extensions/common/error_utils.h"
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

constexpr char kTestExtensionId[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";

// Returns MV3 manifest JSON with `sidebar` as the "sidebar" key's value.
std::string GetManifestJson(const std::string& sidebar) {
  constexpr char kManifestStub[] =
      R"({
        "name": "Test",
        "version": "1.0",
        "manifest_version": 3,
        "sidebar": %s
      })";
  return base::StringPrintf(kManifestStub, sidebar.c_str());
}

}  // namespace

// Loads manifests with the `kApiSidebar` feature enabled.
class SidebarManifestTest : public ChromeManifestTest {
 protected:
  // ManifestTest:
  std::string GetTestExtensionID() const override { return kTestExtensionId; }

  // Returns manifest data with `sidebar` as the "sidebar" key's value.
  ManifestData GetManifestData(const std::string& sidebar) {
    return ManifestData::FromJSON(GetManifestJson(sidebar));
  }

  // Loads a manifest with `sidebar` as the "sidebar" key's value. Expects:
  // - Exactly one warning, for an invalid "default_path".
  // - Sidebar info with no default URL.
  void ExpectDefaultPathWarning(const std::string& sidebar) {
    scoped_refptr<Extension> extension = LoadAndExpectWarning(
        GetManifestData(sidebar),
        manifest_errors::kSidebarManifestDefaultPathInvalid);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(SidebarInfo::HasSidebar(*extension));
    EXPECT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
  }

 private:
  base::test::ScopedFeatureList feature_list_{extensions_features::kApiSidebar};
};

// Tests that `SidebarInfo` exposes a valid "sidebar.default_path" without
// install warnings.
TEST_F(SidebarManifestTest, DefaultPath) {
  scoped_refptr<Extension> extension = LoadAndExpectSuccess(
      GetManifestData(R"({"default_path": "panel.html"})"));
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(SidebarInfo::HasSidebar(*extension));
  EXPECT_EQ(extension->GetResourceURL("panel.html"),
            SidebarInfo::GetDefaultUrl(*extension));
}

// Tests that an empty "sidebar" key loads without warnings, since
// "default_path" is optional.
TEST_F(SidebarManifestTest, EmptyDictionary) {
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(GetManifestData("{}"));
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_TRUE(SidebarInfo::HasSidebar(*extension));
  EXPECT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
}

// Tests that an extension without a "sidebar" key loads without sidebar info or
// install warnings.
TEST_F(SidebarManifestTest, NoSidebarKey) {
  constexpr char kManifest[] = R"({
    "name": "Test",
    "version": "1.0",
    "manifest_version": 3
  })";
  scoped_refptr<Extension> extension =
      LoadAndExpectSuccess(ManifestData::FromJSON(kManifest));
  ASSERT_TRUE(extension);
  EXPECT_TRUE(extension->install_warnings().empty());
  EXPECT_FALSE(SidebarInfo::HasSidebar(*extension));
  EXPECT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
}

// Tests that invalid "sidebar.default_path" values load with a warning and no
// default URL.
TEST_F(SidebarManifestTest, InvalidDefaultPathsWarn) {
  // Empty, root, query-only, directory, encoded backslash, other-origin,
  // external, and same-origin blob or filesystem URLs are invalid.
  const std::string kInvalidPaths[] = {
      "",
      "/",
      "?",
      "dir/",
      "dir%5Cpanel.html",
      "//other-host/panel.html",
      "https://example.com",
      base::StringPrintf("blob:chrome-extension://%s/panel.html",
                         kTestExtensionId),
      base::StringPrintf(
          "filesystem:chrome-extension://%s/temporary/panel.html",
          kTestExtensionId),
  };

  for (const std::string& path : kInvalidPaths) {
    SCOPED_TRACE(path);
    ExpectDefaultPathWarning(
        base::StringPrintf(R"({"default_path": "%s"})", path.c_str()));
  }
}

// Tests that "sidebar.default_path" values that are not plain relative paths,
// but resolve inside the extension, load and store the resolved URL.
TEST_F(SidebarManifestTest, SameOriginDefaultPathsResolveInsideExtension) {
  const std::string kSameOriginPaths[] = {
      "../panel.html",
      "..\\\\panel.html",
      "dir\\\\..\\\\panel.html",
      base::StringPrintf("//%s/panel.html", kTestExtensionId),
      base::StringPrintf("chrome-extension://%s/panel.html", kTestExtensionId),
  };
  const GURL expected_url(
      base::StringPrintf("chrome-extension://%s/panel.html", kTestExtensionId));

  for (const std::string& path : kSameOriginPaths) {
    SCOPED_TRACE(path);
    scoped_refptr<Extension> extension = LoadAndExpectSuccess(GetManifestData(
        base::StringPrintf(R"({"default_path": "%s"})", path.c_str())));
    ASSERT_TRUE(extension);
    EXPECT_EQ(expected_url, SidebarInfo::GetDefaultUrl(*extension));
  }
}

// Tests that a "sidebar.default_path" that is not a string loads with a warning
// and no default URL.
TEST_F(SidebarManifestTest, DefaultPathWrongTypeWarns) {
  static constexpr base::cstring_view kWrongTypeValues[] = {"{}", "[]", "1",
                                                            "true", "null"};

  for (base::cstring_view value : kWrongTypeValues) {
    SCOPED_TRACE(value);
    ExpectDefaultPathWarning(
        base::StringPrintf(R"({"default_path": %s})", value.c_str()));
  }
}

// Tests that a "sidebar" key that is not a dictionary fails the load.
TEST_F(SidebarManifestTest, SidebarWrongType) {
  LoadAndExpectError(GetManifestData(R"("")"),
                     ErrorUtils::FormatErrorMessage(
                         manifest_errors::kInvalidManifestKey, "sidebar"));
}

// Loads manifests with the `kApiSidebar` feature on or off.
class SidebarManifestFeatureTest : public base::test::WithFeatureOverride,
                                   public ChromeManifestTest {
 public:
  SidebarManifestFeatureTest()
      : WithFeatureOverride(extensions_features::kApiSidebar) {}
};

// Tests that `kApiSidebar` gates parsing of the "sidebar" key.
// - With the feature on, an invalid "default_path" loads with a warning and
//   no default URL.
// - With the feature off, Chrome warns and loads the extension without sidebar
//   info.
TEST_P(SidebarManifestFeatureTest, FeatureGating) {
  ManifestData manifest = ManifestData::FromJSON(
      GetManifestJson(R"({"default_path": "https://example.com"})"));
  if (IsParamFeatureEnabled()) {
    scoped_refptr<Extension> extension = LoadAndExpectWarning(
        manifest, manifest_errors::kSidebarManifestDefaultPathInvalid);
    ASSERT_TRUE(extension);
    EXPECT_TRUE(SidebarInfo::HasSidebar(*extension));
    EXPECT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
    return;
  }

  scoped_refptr<Extension> extension = LoadAndExpectWarning(
      manifest,
      "'sidebar' requires the 'ApiSidebar' feature flag to be enabled.");
  ASSERT_TRUE(extension);
  EXPECT_FALSE(SidebarInfo::HasSidebar(*extension));
  EXPECT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(SidebarManifestFeatureTest);

// Creates unpacked extensions in a temp dir with the `kApiSidebar` feature
// enabled. The temp dir starts empty, so the "sidebar.default_path" file is
// missing unless the test writes it into `temp_dir_path()`.
class SidebarExtensionsTest : public testing::Test {
 public:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

 protected:
  // Returns the root dir of the extensions that `CreateExtension()` creates.
  const base::FilePath& temp_dir_path() const { return temp_dir_.GetPath(); }

  // Returns an extension with `sidebar` as the "sidebar" key's value. Sets
  // `error` and returns null if the manifest does not parse.
  scoped_refptr<Extension> CreateExtension(const std::string& sidebar,
                                           std::u16string* error) {
    return Extension::Create(
        temp_dir_path(), mojom::ManifestLocation::kUnpacked,
        base::test::ParseJsonDict(GetManifestJson(sidebar)),
        Extension::NO_FLAGS, error);
  }

 private:
  ScopedCurrentChannel current_channel_{version_info::Channel::UNKNOWN};
  base::test::ScopedFeatureList feature_list_{extensions_features::kApiSidebar};
  base::ScopedTempDir temp_dir_;
};

// Tests that validation passes with one warning when "sidebar.default_path"
// points to a file that is not in the extension, so the extension still loads.
TEST_F(SidebarExtensionsTest, ValidateFileDoesntExistWarns) {
  std::u16string error;
  scoped_refptr<Extension> extension =
      CreateExtension(R"({"default_path": "does_not_exist.html"})", &error);
  ASSERT_TRUE(extension) << error;

  // Validation succeeds, and the warning points at the "default_path" key.
  std::string validate_error;
  std::vector<InstallWarning> warnings;
  ASSERT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings))
      << validate_error;
  ASSERT_EQ(1u, warnings.size());
  EXPECT_EQ(manifest_errors::kSidebarManifestDefaultPathDoesNotExist,
            warnings[0].message);
  EXPECT_EQ("sidebar", warnings[0].key);
  EXPECT_EQ("default_path", warnings[0].specific);
}

// Tests that validation passes with no warnings when the
// "sidebar.default_path" file exists in the extension.
TEST_F(SidebarExtensionsTest, ValidateFileExistsNoWarning) {
  // Write the default page into the extension dir, then load the extension.
  ASSERT_TRUE(base::WriteFile(temp_dir_path().AppendASCII("panel.html"), ""));
  std::u16string error;
  scoped_refptr<Extension> extension =
      CreateExtension(R"({"default_path": "panel.html"})", &error);
  ASSERT_TRUE(extension) << error;

  // Validation succeeds and adds no warning for the existing file.
  std::string validate_error;
  std::vector<InstallWarning> warnings;
  ASSERT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings))
      << validate_error;
  EXPECT_TRUE(warnings.empty());
}

// Tests that validation adds no missing file warning for a
// "sidebar.default_path" that `SidebarManifestHandler::Parse()` already
// rejected, so the key does not get a second warning.
TEST_F(SidebarExtensionsTest, ValidateInvalidDefaultPathNoMissingFileWarning) {
  // Load an extension whose "default_path" is not an extension resource, so
  // parsing adds its own warning and stores no default URL.
  std::u16string error;
  scoped_refptr<Extension> extension =
      CreateExtension(R"({"default_path": "https://example.com"})", &error);
  ASSERT_TRUE(extension) << error;
  ASSERT_TRUE(SidebarInfo::GetDefaultUrl(*extension).is_empty());
  ASSERT_EQ(1u, extension->install_warnings().size());
  ASSERT_EQ(manifest_errors::kSidebarManifestDefaultPathInvalid,
            extension->install_warnings()[0].message);

  // Validation succeeds and does not warn about a missing file.
  std::string validate_error;
  std::vector<InstallWarning> warnings;
  ASSERT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings))
      << validate_error;
  EXPECT_TRUE(warnings.empty());
}

// Tests that validation passes with no warnings for an empty "sidebar" key,
// since there is no "default_path" file to check.
TEST_F(SidebarExtensionsTest, ValidateEmptySidebarNoWarning) {
  // Load an extension that omits "default_path".
  std::u16string error;
  scoped_refptr<Extension> extension = CreateExtension("{}", &error);
  ASSERT_TRUE(extension) << error;

  std::string validate_error;
  std::vector<InstallWarning> warnings;
  ASSERT_TRUE(ManifestHandler::ValidateExtension(extension.get(),
                                                 &validate_error, &warnings))
      << validate_error;
  EXPECT_TRUE(warnings.empty());
}

}  // namespace extensions
