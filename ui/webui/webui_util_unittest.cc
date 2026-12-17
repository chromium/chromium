// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/webui_util.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/values.h"
#include "content/public/browser/web_ui_data_source.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/resource/mock_resource_bundle_delegate.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/webui/resource_path.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace webui {
namespace {

constexpr int kTestHtmlResourceId = 101;
constexpr char kHtmlWithImportMap[] =
    "<!doctype html><html><head>"
    "<script type=\"importmap\">{\"imports\":{\"foo.js\":\"/bar.js\"}}</script>"
    "<script type=\"module\" src=\"app.js\"></script>"
    "</head></html>";
// Base64-encoded SHA-256 of `{"imports":{"foo.js":"/bar.js"}}`.
constexpr char kExpectedImportMapHash[] =
    "lp8YZi0bVvMlAozOf6QtviZ2XM03HfuW86beEwSOM30=";
constexpr char kHtmlWithoutImportMap[] =
    "<!doctype html><html><head>"
    "<script type=\"module\" src=\"app.js\"></script>"
    "</head></html>";

class FakeWebUIDataSource : public content::WebUIDataSource {
 public:
  explicit FakeWebUIDataSource(std::string source_name)
      : source_name_(std::move(source_name)) {}
  ~FakeWebUIDataSource() override = default;

  std::optional<std::string> GetContentSecurityPolicy(
      network::mojom::CSPDirectiveName directive) const {
    auto it = csp_overrides_.find(directive);
    if (it == csp_overrides_.end()) {
      return std::nullopt;
    }
    return it->second;
  }

  bool replace_i18n_in_js_enabled() const {
    return replace_i18n_in_js_enabled_;
  }

  // content::WebUIDataSource:
  void AddString(std::string_view name, std::u16string_view value) override {}
  void AddString(std::string_view name, std::string_view value) override {}
  void AddLocalizedString(std::string_view name, int ids) override {}
  void AddLocalizedStrings(base::span<const LocalizedString> strings) override {
  }
  void AddLocalizedStrings(const base::DictValue& localized_strings) override {}
  void AddBoolean(std::string_view name, bool value) override {}
  void AddInteger(std::string_view name, int32_t value) override {}
  void AddDouble(std::string_view name, double value) override {}
  void UseStringsJs() override {}
  void AddResourcePath(std::string_view path, int resource_id) override {}
  void AddResourcePaths(base::span<const ResourcePath> paths) override {}
  void SetDefaultResource(int resource_id) override {}
  void SetResourcePathToResponse(std::string_view path,
                                 std::string_view content) override {}
  void PopulateWebUIResources(
      base::flat_map<std::string, std::string>& map) const override {}
  void SetRequestFilter(const ShouldHandleRequestCallback& should_handle,
                        const HandleRequestCallback& handle) override {}
  void OverrideContentSecurityPolicy(network::mojom::CSPDirectiveName directive,
                                     const std::string& value) override {
    csp_overrides_[directive] = value;
  }
  void OverrideCrossOriginOpenerPolicy(const std::string& value) override {}
  void OverrideCrossOriginEmbedderPolicy(const std::string& value) override {}
  void OverrideCrossOriginResourcePolicy(const std::string& value) override {}
  void SetAllowAllOrigins(bool allow_all_origins) override {}
  void AddAccessControlAllowOrigin(const url::Origin& origin) override {}
  void DisableTrustedTypesCSP() override {}
  void DisableDenyXFrameOptions() override {}
  void AddFrameAncestor(const GURL& frame_ancestor) override {}
  void EnableReplaceI18nInJS() override { replace_i18n_in_js_enabled_ = true; }
  void EnableStaticResourceCaching() override {}
  std::string GetSource() override { return source_name_; }
  url::Origin GetOrigin() override { return url::Origin(); }
  void SetSupportedScheme(std::string_view scheme) override {}

 private:
  std::string source_name_;
  base::flat_map<network::mojom::CSPDirectiveName, std::string> csp_overrides_;
  bool replace_i18n_in_js_enabled_ = false;
};

class UiWebUIUtilTest : public testing::Test {
 protected:
  testing::NiceMock<ui::MockResourceBundleDelegate> delegate_;
  ui::ResourceBundle test_bundle_{&delegate_};
  ui::ResourceBundle::SharedInstanceSwapperForTesting bundle_swapper_{
      &test_bundle_};
};

TEST_F(UiWebUIUtilTest, EnableImportMapCSPTrusted) {
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithImportMap)));

  FakeWebUIDataSource source("my-webui");
  EnableImportMapCSP(&source, base::span_from_ref(kTestHtmlResourceId));

  EXPECT_EQ(std::string("script-src chrome://resources chrome://webui-test "
                        "'self' 'sha256-") +
                kExpectedImportMapHash + "';",
            source.GetContentSecurityPolicy(
                network::mojom::CSPDirectiveName::ScriptSrc));
}

TEST_F(UiWebUIUtilTest, EnableImportMapCSPUntrusted) {
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithImportMap)));

  FakeWebUIDataSource source("chrome-untrusted://my-webui/");
  EnableImportMapCSP(&source, base::span_from_ref(kTestHtmlResourceId));

  EXPECT_EQ(std::string("script-src chrome-untrusted://resources "
                        "chrome-untrusted://webui-test 'self' 'sha256-") +
                kExpectedImportMapHash + "';",
            source.GetContentSecurityPolicy(
                network::mojom::CSPDirectiveName::ScriptSrc));
}

TEST_F(UiWebUIUtilTest, EnableImportMapCSPNoImportMap) {
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillRepeatedly(testing::Return(std::string(kHtmlWithoutImportMap)));

  FakeWebUIDataSource fresh_source("my-webui");
  EnableImportMapCSP(&fresh_source, base::span_from_ref(kTestHtmlResourceId));
  EXPECT_EQ(std::nullopt, fresh_source.GetContentSecurityPolicy(
                              network::mojom::CSPDirectiveName::ScriptSrc));

  FakeWebUIDataSource empty_source("my-webui");
  EnableImportMapCSP(&empty_source, {});
  EXPECT_EQ(std::nullopt, empty_source.GetContentSecurityPolicy(
                              network::mojom::CSPDirectiveName::ScriptSrc));

  FakeWebUIDataSource initialized_source("my-webui");
  SetJSModuleDefaults(&initialized_source);
  EnableImportMapCSP(&initialized_source,
                     base::span_from_ref(kTestHtmlResourceId));
  EXPECT_EQ("script-src chrome://resources chrome://webui-test 'self';",
            initialized_source.GetContentSecurityPolicy(
                network::mojom::CSPDirectiveName::ScriptSrc));
}

TEST_F(UiWebUIUtilTest, SetupWebUIDataSourceIncludesImportMapCSP) {
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithImportMap)));

  FakeWebUIDataSource source("my-webui");
  SetupWebUIDataSource(&source, {}, kTestHtmlResourceId);

  EXPECT_EQ(std::string("script-src chrome://resources chrome://webui-test "
                        "'self' 'sha256-") +
                kExpectedImportMapHash + "';",
            source.GetContentSecurityPolicy(
                network::mojom::CSPDirectiveName::ScriptSrc));
}

TEST_F(UiWebUIUtilTest, SetJSModuleDefaultsEnableReplaceI18nInJS) {
  FakeWebUIDataSource default_source("my-webui");
  SetJSModuleDefaults(&default_source);
  EXPECT_TRUE(default_source.replace_i18n_in_js_enabled());

  FakeWebUIDataSource opt_out_source("my-webui");
  SetJSModuleDefaults(&opt_out_source, /*enable_replace_i18n_in_js=*/false);
  EXPECT_FALSE(opt_out_source.replace_i18n_in_js_enabled());
}

TEST_F(UiWebUIUtilTest, SetupWebUIDataSourceEnableReplaceI18nInJS) {
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillRepeatedly(testing::Return(std::string(kHtmlWithImportMap)));

  FakeWebUIDataSource default_source("my-webui");
  SetupWebUIDataSource(&default_source, {}, kTestHtmlResourceId);
  EXPECT_TRUE(default_source.replace_i18n_in_js_enabled());

  FakeWebUIDataSource opt_out_source("my-webui");
  SetupWebUIDataSource(&opt_out_source, {}, kTestHtmlResourceId,
                       /*enable_replace_i18n_in_js=*/false);
  EXPECT_FALSE(opt_out_source.replace_i18n_in_js_enabled());
}

TEST_F(UiWebUIUtilTest, GetImportMapCSPHash) {
  static constexpr int kNoImportMapResourceId = 102;
  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithImportMap)));
  EXPECT_CALL(delegate_, LoadDataResourceString(kNoImportMapResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithoutImportMap)));

  EXPECT_EQ(std::string("'sha256-") + kExpectedImportMapHash + "'",
            GetImportMapCSPHash(kTestHtmlResourceId));
  EXPECT_EQ(std::nullopt, GetImportMapCSPHash(kNoImportMapResourceId));
}

TEST_F(UiWebUIUtilTest, EnableImportMapCSPMultipleResources) {
  static constexpr int kSecondHtmlResourceId = 102;
  static constexpr int kNoImportMapResourceId = 103;
  static constexpr int kDuplicateImportMapResourceId = 104;
  static constexpr char kSecondHtmlWithImportMap[] =
      "<!doctype html><html><head>"
      "<script type=\"importmap\">{\"imports\":{\"baz.js\":\"/qux.js\"}}"
      "</script></head></html>";
  // Base64-encoded SHA-256 of `{"imports":{"baz.js":"/qux.js"}}`.
  static constexpr char kExpectedSecondImportMapHash[] =
      "vOC4NnWIi9ZiDOHidrKaYqI+Yrb093S22z76JRCXz3k=";
  static constexpr char kDuplicateHtmlWithImportMap[] =
      "<!doctype html><html><head><title>Other Entrypoint</title>"
      "<script type=\"importmap\">{\"imports\":{\"foo.js\":\"/bar.js\"}}"
      "</script></head></html>";

  EXPECT_CALL(delegate_, LoadDataResourceString(kTestHtmlResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithImportMap)));
  EXPECT_CALL(delegate_, LoadDataResourceString(kSecondHtmlResourceId))
      .WillOnce(testing::Return(std::string(kSecondHtmlWithImportMap)));
  EXPECT_CALL(delegate_, LoadDataResourceString(kNoImportMapResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithoutImportMap)));
  EXPECT_CALL(delegate_, LoadDataResourceString(kDuplicateImportMapResourceId))
      .WillOnce(testing::Return(std::string(kDuplicateHtmlWithImportMap)));

  FakeWebUIDataSource source("my-webui");
  const int resource_ids[] = {kTestHtmlResourceId, kNoImportMapResourceId,
                              kSecondHtmlResourceId,
                              kDuplicateImportMapResourceId};
  EnableImportMapCSP(&source, resource_ids);

  EXPECT_EQ(std::string("script-src chrome://resources chrome://webui-test "
                        "'self' 'sha256-") +
                kExpectedImportMapHash + "' 'sha256-" +
                kExpectedSecondImportMapHash + "';",
            source.GetContentSecurityPolicy(
                network::mojom::CSPDirectiveName::ScriptSrc));
}

TEST_F(UiWebUIUtilTest, EnableImportMapCSPMultipleResourcesNoImportMap) {
  static constexpr int kFirstNoImportMapResourceId = 102;
  static constexpr int kSecondNoImportMapResourceId = 103;

  EXPECT_CALL(delegate_, LoadDataResourceString(kFirstNoImportMapResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithoutImportMap)));
  EXPECT_CALL(delegate_, LoadDataResourceString(kSecondNoImportMapResourceId))
      .WillOnce(testing::Return(std::string(kHtmlWithoutImportMap)));

  FakeWebUIDataSource source("my-webui");
  const int resource_ids[] = {kFirstNoImportMapResourceId,
                              kSecondNoImportMapResourceId};
  EnableImportMapCSP(&source, resource_ids);
  EXPECT_EQ(std::nullopt, source.GetContentSecurityPolicy(
                              network::mojom::CSPDirectiveName::ScriptSrc));
}

}  // namespace
}  // namespace webui
