// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/theme_colors_source_manager.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/web_contents_tester.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "services/network/public/cpp/cors/cors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/local_resource_loader_config.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::ExplainMatchResult;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Pointee;

class TestInitialWebUIConfig
    : public content::DefaultWebUIConfig<content::WebUIController> {
 public:
  TestInitialWebUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme, "foo-bar") {}

  bool SupportsInProcessResourceLoadingV2() const override { return true; }
  bool IsInitialWebUI() const override { return true; }
};

// Matcher for a parsed header in `blink::mojom::LocalResourceSource::headers`.
MATCHER_P2(HasHeader, name, value_matcher, "") {
  auto headers = base::MakeRefCounted<net::HttpResponseHeaders>(arg.headers);
  if (headers->response_code() != 200) {
    *result_listener << "expected HTTP 200 status, got "
                     << headers->response_code();
    return false;
  }
  std::optional<std::string> value = headers->GetNormalizedHeader(name);
  if (!value) {
    *result_listener << "does not contain header '" << name << "'";
    return false;
  }
  return ExplainMatchResult(value_matcher, *value, result_listener);
}

// Matcher for a resource in
// `blink::mojom::LocalResourceSource::path_to_resource_map`.
// Verifies that the map contains `path`, and that the resource value is a
// response body matching `content_matcher`.
MATCHER_P2(HasResource, path, content_matcher, "") {
  auto it = arg.path_to_resource_map.find(path);
  if (it == arg.path_to_resource_map.end()) {
    *result_listener << "does not contain resource '" << path << "'";
    return false;
  }
  const auto& value = it->second;
  if (!value->is_response_body()) {
    *result_listener << "resource '" << path << "' is not a response body";
    return false;
  }
  std::string content(value->get_response_body().begin(),
                      value->get_response_body().end());
  return ExplainMatchResult(content_matcher, content, result_listener);
}

// Matcher for `blink::mojom::LocalResourceLoaderConfig`.
// Verifies that the config contains a source for "chrome://theme/" that matches
// `source_matcher`.
MATCHER_P(ContainsThemeSource, source_matcher, "") {
  url::Origin theme_origin = url::Origin::Create(GURL("chrome://theme/"));
  auto it = arg.sources.find(theme_origin);
  if (it == arg.sources.end()) {
    *result_listener << "does not contain theme source at " << theme_origin;
    return false;
  }
  return ExplainMatchResult(source_matcher, it->second, result_listener);
}

}  // namespace

class ThemeColorsSourceManagerTest : public ChromeRenderViewHostTestHarness {
 public:
  ThemeColorsSourceManagerTest() {
    feature_list_.InitAndEnableFeature(
        features::kWebUIInProcessResourceLoadingV2);
  }
  ~ThemeColorsSourceManagerTest() override = default;

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that the correct CSS is generated when a valid ColorProvider is
// present, and that the resource is mapped under the theme origin.
TEST_F(ThemeColorsSourceManagerTest,
       PopulateLocalResourceLoaderConfig_GeneratesCss) {
  ThemeColorsSourceManager* manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile());
  ASSERT_TRUE(manager);

  blink::mojom::LocalResourceLoaderConfig config;
  url::Origin requesting_origin =
      url::Origin::Create(GURL("chrome://webui-toolbar.top-chrome/"));

  ui::ColorProvider color_provider;
  color_provider.SetColorForTesting(ui::kColorAccent,
                                    SkColorSetRGB(0x12, 0x34, 0x56));
  manager->SetColorProviderForTesting(&color_provider);

  manager->PopulateLocalResourceLoaderConfig(&config, requesting_origin,
                                             web_contents());

  EXPECT_THAT(
      config,
      ContainsThemeSource(Pointee(AllOf(
          HasResource(
              "colors.css?sets=ui,chrome",
              AllOf(HasSubstr("--color-accent:#123456ff;"),
                    HasSubstr("--color-app-menu-highlight-severity-low:"),
                    Not(HasSubstr("--user-color-source")),
                    Not(HasSubstr("baseline-grayscale")),
                    Not(HasSubstr("baseline-default")))),
          // Implementation adds headers if requesting origin != theme
          // origin, and chrome://webui-toolbar != chrome://theme.
          HasHeader(network::cors::header_names::kAccessControlAllowOrigin,
                    "chrome://webui-toolbar.top-chrome"),
          Not(HasHeader(net::HttpResponseHeaders::kCacheControl, _))))));
}

// Verifies cross-origin resource access. Checks that the
// Access-Control-Allow-Origin header is set correctly to allow the requesting
// origin (e.g. chrome://foo-bar) to fetch the resource from chrome://theme.
TEST_F(ThemeColorsSourceManagerTest,
       PopulateLocalResourceLoaderConfig_CrossOrigin) {
  ThemeColorsSourceManager* manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile());
  ASSERT_TRUE(manager);

  blink::mojom::LocalResourceLoaderConfig config;
  url::Origin requesting_origin =
      url::Origin::Create(GURL("chrome://foo-bar/"));

  manager->PopulateLocalResourceLoaderConfig(&config, requesting_origin,
                                             web_contents());

  EXPECT_THAT(
      config,
      ContainsThemeSource(Pointee(AllOf(
          HasHeader(network::cors::header_names::kAccessControlAllowOrigin,
                    "chrome://foo-bar"),
          HasHeader(net::HttpResponseHeaders::kVary,
                    net::HttpRequestHeaders::kOrigin),
          Not(HasHeader(net::HttpResponseHeaders::kCacheControl, _)),
          HasResource("colors.css?sets=ui,chrome",
                      AllOf(Not(IsEmpty()), HasSubstr("--color-accent:"),
                            Not(HasSubstr("--user-color-source"))))))));
}

// Verifies that generated CSS never contains `--user-color-source` across both
// default baseline and grayscale themes and under both optimization flag
// states.
TEST_F(
    ThemeColorsSourceManagerTest,
    PopulateLocalResourceLoaderConfig_BaselineAndGrayscaleOmitUserColorSource) {
  ThemeColorsSourceManager* manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile());
  ASSERT_TRUE(manager);
  ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile());
  ASSERT_TRUE(theme_service);

  ui::ColorProvider color_provider;
  manager->SetColorProviderForTesting(&color_provider);
  url::Origin requesting_origin =
      url::Origin::Create(GURL("chrome://webui-toolbar.top-chrome/"));

  auto expect_css_without_user_color_source = [&]() {
    for (bool feature_enabled : {false, true}) {
      SCOPED_TRACE(feature_enabled);
      base::test::ScopedFeatureList optimization_feature;
      optimization_feature.InitWithFeatureState(
          features::kColorIdCssStyleSheetOptimization, feature_enabled);

      blink::mojom::LocalResourceLoaderConfig config;
      manager->PopulateLocalResourceLoaderConfig(&config, requesting_origin,
                                                 web_contents());
      EXPECT_THAT(
          config,
          ContainsThemeSource(Pointee(HasResource(
              "colors.css?sets=ui,chrome",
              AllOf(HasSubstr("--color-accent:"),
                    HasSubstr("--color-app-menu-highlight-severity-low:"),
                    Not(HasSubstr("--user-color-source")),
                    Not(HasSubstr("baseline-grayscale")),
                    Not(HasSubstr("baseline-default")))))));
    }
  };

  ASSERT_TRUE(theme_service->GetIsBaseline());
  ASSERT_FALSE(theme_service->GetIsGrayscale());
  expect_css_without_user_color_source();

  theme_service->SetIsGrayscale(true);
  ASSERT_TRUE(theme_service->GetIsGrayscale());
  expect_css_without_user_color_source();
}

// Verifies that PopulateLocalResourceLoaderConfig succeeds without requiring a
// ThemeService instance on the profile when a ColorProvider is available.
TEST_F(ThemeColorsSourceManagerTest,
       PopulateLocalResourceLoaderConfig_WithoutThemeService) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      ThemeServiceFactory::GetInstance(),
      BrowserContextKeyedServiceFactory::TestingFactory());
  std::unique_ptr<TestingProfile> profile_without_theme_service =
      builder.Build();
  ASSERT_EQ(
      ThemeServiceFactory::GetForProfile(profile_without_theme_service.get()),
      nullptr);

  ThemeColorsSourceManager manager(profile_without_theme_service.get());
  ui::ColorProvider color_provider;
  color_provider.SetColorForTesting(ui::kColorAccent,
                                    SkColorSetRGB(0x12, 0x34, 0x56));
  manager.SetColorProviderForTesting(&color_provider);

  blink::mojom::LocalResourceLoaderConfig config;
  url::Origin requesting_origin =
      url::Origin::Create(GURL("chrome://webui-toolbar.top-chrome/"));
  manager.PopulateLocalResourceLoaderConfig(&config, requesting_origin,
                                            web_contents());

  EXPECT_THAT(config,
              ContainsThemeSource(Pointee(HasResource(
                  "colors.css?sets=ui,chrome",
                  AllOf(HasSubstr("--color-accent:#123456ff;"),
                        HasSubstr("--color-app-menu-highlight-severity-low:"),
                        Not(HasSubstr("--user-color-source")),
                        Not(HasSubstr("baseline-grayscale")),
                        Not(HasSubstr("baseline-default")))))));
}

// Verifies that the static overload generates the CSS from a ColorProvider.
TEST_F(ThemeColorsSourceManagerTest,
       PopulateLocalResourceLoaderConfigFromColorProvider) {
  blink::mojom::LocalResourceLoaderConfig config;
  const url::Origin requesting_origin =
      url::Origin::Create(GURL("chrome://webui-toolbar.top-chrome/"));
  ui::ColorProvider color_provider;
  color_provider.SetColorForTesting(ui::kColorAccent,
                                    SkColorSetRGB(0x12, 0x34, 0x56));

  ThemeColorsSourceManager::PopulateLocalResourceLoaderConfig(
      &config, requesting_origin, color_provider);

  EXPECT_THAT(
      config,
      ContainsThemeSource(Pointee(AllOf(
          HasResource("colors.css?sets=ui,chrome",
                      HasSubstr("--color-accent:#123456ff;")),
          HasHeader(network::cors::header_names::kAccessControlAllowOrigin,
                    "chrome://webui-toolbar.top-chrome"),
          Not(HasHeader(net::HttpResponseHeaders::kCacheControl, _))))));
}

// Verifies that opting into versioned URLs keys the theme resource by
// `ColorProvider::unique_id()` and populates the requesting origin's
// `replacement_strings` for HTML template expansion.
TEST_F(ThemeColorsSourceManagerTest,
       PopulateLocalResourceLoaderConfig_VersionedUrl) {
  base::test::ScopedFeatureList initial_webui_feature(features::kInitialWebUI);
  content::ScopedWebUIConfigRegistration config_registration(
      std::make_unique<TestInitialWebUIConfig>());

  const GURL initial_webui_url("chrome://foo-bar/");
  content::WebContents::CreateParams initial_params(
      profile(),
      content::SiteInstance::CreateForURL(profile(), initial_webui_url));
  initial_params.is_for_initial_webui = true;
  std::unique_ptr<content::WebContents> initial_contents = base::WrapUnique(
      content::WebContentsTester::CreateTestWebContents(initial_params));
  ASSERT_TRUE(initial_contents->IsForInitialWebUI());

  ThemeColorsSourceManager* manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile());
  ASSERT_TRUE(manager);

  const url::Origin requesting_origin = url::Origin::Create(initial_webui_url);
  ui::ColorProvider color_provider1;
  color_provider1.SetColorForTesting(ui::kColorAccent,
                                     SkColorSetRGB(0x12, 0x34, 0x56));
  manager->SetColorProviderForTesting(&color_provider1);

  // Pre-populate the requesting origin with the empty fallback string, as
  // `WebUIImpl::AddDataSourceToConfig()` does before calling the controller.
  blink::mojom::LocalResourceLoaderConfig config1;
  auto requesting_source = blink::mojom::LocalResourceSource::New();
  requesting_source->replacement_strings
      [ThemeColorsSourceManager::kColorsCssVersionParamKey] = "";
  config1.sources[requesting_origin] = std::move(requesting_source);

  manager->PopulateLocalResourceLoaderConfig(&config1, requesting_origin,
                                             initial_contents.get(),
                                             /*use_versioned_url=*/true);

  const std::string version1 =
      base::NumberToString(color_provider1.unique_id());
  const std::string expected_path1 =
      base::StrCat({"colors.css?sets=ui,chrome&version=", version1});
  EXPECT_THAT(
      config1,
      ContainsThemeSource(Pointee(AllOf(
          HasResource(expected_path1, HasSubstr("--color-accent:#123456ff;")),
          Not(HasResource("colors.css?sets=ui,chrome", _)),
          HasHeader(network::cors::header_names::kAccessControlAllowOrigin,
                    requesting_origin.Serialize()),
          HasHeader(net::HttpResponseHeaders::kVary,
                    net::HttpRequestHeaders::kOrigin),
          Not(HasHeader(net::HttpResponseHeaders::kCacheControl, _))))));
  EXPECT_EQ(config1.sources[requesting_origin]->replacement_strings
                [ThemeColorsSourceManager::kColorsCssVersionParamKey],
            base::StrCat({"&version=", version1}));

  // A distinct `ColorProvider` produces a distinct version param and map key.
  ui::ColorProvider color_provider2;
  ASSERT_NE(color_provider1.unique_id(), color_provider2.unique_id());
  manager->SetColorProviderForTesting(&color_provider2);

  blink::mojom::LocalResourceLoaderConfig config2;
  config2.sources[requesting_origin] = blink::mojom::LocalResourceSource::New();
  manager->PopulateLocalResourceLoaderConfig(&config2, requesting_origin,
                                             initial_contents.get(),
                                             /*use_versioned_url=*/true);

  const std::string version2 =
      base::NumberToString(color_provider2.unique_id());
  const std::string expected_path2 =
      base::StrCat({"colors.css?sets=ui,chrome&version=", version2});
  EXPECT_THAT(config2, ContainsThemeSource(Pointee(
                           HasResource(expected_path2, Not(IsEmpty())))));
  EXPECT_EQ(config2.sources[requesting_origin]->replacement_strings
                [ThemeColorsSourceManager::kColorsCssVersionParamKey],
            base::StrCat({"&version=", version2}));
}
