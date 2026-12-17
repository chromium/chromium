// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/webui/web_ui_impl.h"

#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/webui/url_data_manager_backend.h"
#include "content/browser/webui/web_ui_data_source_impl.h"
#include "content/common/features.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/webui/web_ui_util.h"
#include "url/origin.h"

namespace content {
namespace {

class TestWebUIV2EnabledConfig : public DefaultWebUIConfig<WebUIController> {
 public:
  explicit TestWebUIV2EnabledConfig(std::string_view host)
      : DefaultWebUIConfig("chrome", host) {}
  bool SupportsInProcessResourceLoadingV2() const override { return true; }
};

class MockWebUIController : public WebUIController {
 public:
  explicit MockWebUIController(WebUI* web_ui) : WebUIController(web_ui) {}
  ~MockWebUIController() override = default;

  void PopulateLocalResourceLoaderConfig(
      blink::mojom::LocalResourceLoaderConfig* config,
      const url::Origin& current_origin) override {
    if (populate_callback_) {
      populate_callback_.Run(config, current_origin);
    }
  }

  void SetPopulateCallback(
      base::RepeatingCallback<void(blink::mojom::LocalResourceLoaderConfig*,
                                   const url::Origin&)> callback) {
    populate_callback_ = std::move(callback);
  }

 private:
  base::RepeatingCallback<void(blink::mojom::LocalResourceLoaderConfig*,
                               const url::Origin&)>
      populate_callback_;
};

}  // namespace

class WebUIImplTestBase {
 protected:
  WebUIDataSourceImpl* CreateDataSource(const std::string& source_name) {
    return new WebUIDataSourceImpl(source_name);
  }
};

class WebUIImplLocalResourceLoaderConfigTest : public WebUIImplTestBase,
                                               public testing::Test {
 protected:
  BrowserTaskEnvironment task_environment;
  TestBrowserContext browser_context_;
};

// The URLDataManagerBackend starts with two data source, "chrome://resources"
// and "chrome-untrusted://resources". Currently, only "chrome://resources" is
// supported.
TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       LocalResourceLoaderConfigForDefaultDataSource) {
  URLDataManagerBackend data_backend;

  auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend,
      url::Origin::Create(GURL("chrome://resources/")),
      /*controller=*/nullptr);

  url::Origin origin = url::Origin::Create(GURL("chrome://resources/"));
  const auto& config_source = config->sources[origin];
  ASSERT_TRUE(config_source);
  EXPECT_TRUE(config_source->headers.starts_with("HTTP/1.1 200 OK"));
  EXPECT_EQ(config_source->should_replace_i18n_in_js, false);
  EXPECT_TRUE(config_source->allow_static_resource_caching);
  EXPECT_GT(config_source->path_to_resource_map.size(), 0ul);
  EXPECT_GT(config_source->replacement_strings.size(), 0ul);
  EXPECT_TRUE(
      config_source->path_to_resource_map.begin()->second->is_resource_id());
}

// This test adds a data source with extra string replacements and resource
// paths added to it and ensures this metadata is reflected in the resulting
// Mojo struct.
TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       LocalResourceLoaderConfigForCustomDataSource) {
  URLDataManagerBackend data_backend;
  auto* data_source = CreateDataSource("my-data-source");
  data_source->AddString("a", "b");
  data_source->AddResourcePath("path/to/resource", 42);
  data_source->EnableReplaceI18nInJS();
  data_backend.AddDataSource(data_source);

  auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend,
      url::Origin::Create(GURL("chrome://my-data-source")),
      /*controller=*/nullptr);

  url::Origin origin = url::Origin::Create(GURL("chrome://my-data-source"));
  const auto& config_source = config->sources[origin];
  ASSERT_TRUE(config_source);
  EXPECT_TRUE(config_source->headers.starts_with("HTTP/1.1 200 OK"));
  EXPECT_EQ(config_source->should_replace_i18n_in_js, true);
  EXPECT_FALSE(config_source->allow_static_resource_caching);
  EXPECT_EQ(config_source->path_to_resource_map["path/to/resource"]
                ->get_resource_id(),
            42);
  EXPECT_EQ(config_source->replacement_strings["a"], "b");
}

// This test adds a data source with strings.m.js enabled and ensures the
// resulting Mojo struct contains the generated strings JS in the
// `path_to_response_map`.
TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       LocalResourceLoaderConfigForStringsPath) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kWebUIInProcessResourceLoadingV2);

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("my-data-source"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://my-data-source"));
  }));

  URLDataManagerBackend data_backend;
  auto* data_source = CreateDataSource("my-data-source");
  data_source->UseStringsJs();
  data_source->AddString("foo", "bar");
  data_backend.AddDataSource(data_source);

  auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend,
      url::Origin::Create(GURL("chrome://my-data-source")),
      /*controller=*/nullptr);

  url::Origin origin = url::Origin::Create(GURL("chrome://my-data-source"));
  const auto& config_source = config->sources[origin];
  ASSERT_TRUE(config_source);
  EXPECT_TRUE(config_source->path_to_resource_map.contains("strings.m.js"));
  EXPECT_TRUE(config_source->path_to_resource_map.at("strings.m.js")
                  ->is_response_body());
  EXPECT_NE(config_source->path_to_resource_map.at("strings.m.js")
                ->get_response_body()
                .find("foo"),
            std::string::npos);
  EXPECT_NE(config_source->path_to_resource_map.at("strings.m.js")
                ->get_response_body()
                .find("bar"),
            std::string::npos);
  EXPECT_EQ(config_source->replacement_strings["foo"], "bar");
}

// This test adds a data source with a custom resource path mapped to a response
// and ensures the resulting Mojo struct contains the response in the
// `path_to_response_map`.
TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       LocalResourceLoaderConfigWithPreloadedResources) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kWebUIInProcessResourceLoadingV2);

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("my-data-source"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://my-data-source"));
  }));

  URLDataManagerBackend data_backend;
  auto* data_source = CreateDataSource("my-data-source");
  data_source->SetResourcePathToResponse("colors.css", "body { color: red; }");
  data_backend.AddDataSource(data_source);

  auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend,
      url::Origin::Create(GURL("chrome://my-data-source")),
      /*controller=*/nullptr);

  url::Origin origin = url::Origin::Create(GURL("chrome://my-data-source"));
  const auto& config_source = config->sources[origin];
  ASSERT_TRUE(config_source);
  EXPECT_TRUE(config_source->path_to_resource_map.contains("colors.css"));
  EXPECT_TRUE(
      config_source->path_to_resource_map.at("colors.css")->is_response_body());
  EXPECT_EQ(
      config_source->path_to_resource_map.at("colors.css")->get_response_body(),
      "body { color: red; }");
}

// Verifies that `LocalResourceLoaderConfig` includes resources ONLY for the
// current WebUI and shared sources, excluding other WebUIs.
TEST_F(WebUIImplLocalResourceLoaderConfigTest, ResourcesIsolatedPerWebUI) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kWebUIInProcessResourceLoadingV2);

  auto& config_map = WebUIConfigMap::GetInstance();
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("host1"));
  config_map.AddWebUIConfig(
      std::make_unique<TestWebUIV2EnabledConfig>("host2"));
  base::ScopedClosureRunner cleanup_configs(base::BindLambdaForTesting([&]() {
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://host1"));
    WebUIConfigMap::GetInstance().RemoveConfig(GURL("chrome://host2"));
  }));

  URLDataManagerBackend data_backend;

  auto* source1 = CreateDataSource("host1");
  source1->SetResourcePathToResponse("res1", "content1");
  data_backend.AddDataSource(source1);

  auto* source2 = CreateDataSource("host2");
  source2->SetResourcePathToResponse("res2", "content2");
  data_backend.AddDataSource(source2);

  // Test for host1
  {
    auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &data_backend,
        url::Origin::Create(GURL("chrome://host1")),
        /*controller=*/nullptr);

    // Check that config contains source for host1.
    EXPECT_TRUE(
        config->sources.contains(url::Origin::Create(GURL("chrome://host1"))));
    // Check that config DOES NOT contain source for host2.
    EXPECT_FALSE(
        config->sources.contains(url::Origin::Create(GURL("chrome://host2"))));

    // Check that resources are populated for host1.
    const auto& config_source1 =
        config->sources[url::Origin::Create(GURL("chrome://host1"))];
    ASSERT_TRUE(config_source1);
    EXPECT_TRUE(config_source1->path_to_resource_map.contains("res1"));
    EXPECT_EQ(
        config_source1->path_to_resource_map.at("res1")->get_response_body(),
        "content1");
  }

  // Test for host2
  {
    auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &data_backend,
        url::Origin::Create(GURL("chrome://host2")),
        /*controller=*/nullptr);

    // Check that config contains source for host2.
    EXPECT_TRUE(
        config->sources.contains(url::Origin::Create(GURL("chrome://host2"))));
    // Check that config DOES NOT contain source for host1.
    EXPECT_FALSE(
        config->sources.contains(url::Origin::Create(GURL("chrome://host1"))));

    // Check that resources are populated for host2.
    const auto& config_source2 =
        config->sources[url::Origin::Create(GURL("chrome://host2"))];
    ASSERT_TRUE(config_source2);
    EXPECT_TRUE(config_source2->path_to_resource_map.contains("res2"));
    EXPECT_EQ(
        config_source2->path_to_resource_map.at("res2")->get_response_body(),
        "content2");
  }
}

// Verifies that even when V2 in-process resource loading is not enabled for a
// WebUI, `LocalResourceLoaderConfig` isolates data sources per WebUI unless
// the cross-origin data source explicitly grants CORS access.
TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       ResourcesIsolatedPerWebUIForV1AndHonorsCors) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kWebUIOptimizeLocalResourceLoaderConfig);

  URLDataManagerBackend data_backend;

  auto* source1 = CreateDataSource("host1");
  source1->AddResourcePath("res1.js", 101);
  data_backend.AddDataSource(source1);

  auto* source2 = CreateDataSource("host2");
  source2->AddResourcePath("res2.js", 202);
  data_backend.AddDataSource(source2);

  auto* cors_source = CreateDataSource("cors-shared");
  cors_source->AddAccessControlAllowOrigin(
      url::Origin::Create(GURL("chrome://host1")));
  cors_source->AddResourcePath("shared.js", 303);
  data_backend.AddDataSource(cors_source);

  auto* wildcard_cors_source = CreateDataSource("wildcard-shared");
  wildcard_cors_source->SetAllowAllOrigins(true);
  wildcard_cors_source->AddResourcePath("wildcard.js", 404);
  data_backend.AddDataSource(wildcard_cors_source);

  const url::Origin host1_origin = url::Origin::Create(GURL("chrome://host1"));
  const url::Origin host2_origin = url::Origin::Create(GURL("chrome://host2"));
  const url::Origin cors_origin =
      url::Origin::Create(GURL("chrome://cors-shared"));
  const url::Origin wildcard_origin =
      url::Origin::Create(GURL("chrome://wildcard-shared"));

  // `chrome://host1` should include `host1`, `resources`, `cors-shared`, and
  // `wildcard-shared`, but exclude `host2`.
  {
    auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &data_backend, host1_origin,
        /*controller=*/nullptr);
    ASSERT_TRUE(config->sources.contains(host1_origin));
    EXPECT_EQ(config->sources.at(host1_origin)
                  ->path_to_resource_map.at("res1.js")
                  ->get_resource_id(),
              101);
    EXPECT_TRUE(config->sources.contains(
        url::Origin::Create(GURL("chrome://resources"))));
    ASSERT_TRUE(config->sources.contains(cors_origin));
    EXPECT_EQ(config->sources.at(cors_origin)
                  ->path_to_resource_map.at("shared.js")
                  ->get_resource_id(),
              303);
    EXPECT_NE(config->sources.at(cors_origin)
                  ->headers.find("Access-Control-Allow-Origin: chrome://host1"),
              std::string::npos);
    ASSERT_TRUE(config->sources.contains(wildcard_origin));
    EXPECT_NE(config->sources.at(wildcard_origin)
                  ->headers.find("Access-Control-Allow-Origin: *"),
              std::string::npos);
    EXPECT_FALSE(config->sources.contains(host2_origin));
  }

  // `chrome://host2` should include `host2`, `resources`, and
  // `wildcard-shared`, but exclude `host1` and `cors-shared`.
  {
    auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &data_backend, host2_origin,
        /*controller=*/nullptr);
    ASSERT_TRUE(config->sources.contains(host2_origin));
    EXPECT_EQ(config->sources.at(host2_origin)
                  ->path_to_resource_map.at("res2.js")
                  ->get_resource_id(),
              202);
    EXPECT_TRUE(config->sources.contains(
        url::Origin::Create(GURL("chrome://resources"))));
    EXPECT_TRUE(config->sources.contains(wildcard_origin));
    EXPECT_FALSE(config->sources.contains(host1_origin));
    EXPECT_FALSE(config->sources.contains(cors_origin));
  }
}

class WebUIImplRenderViewHostTest : public RenderViewHostTestHarness,
                                    public WebUIImplTestBase {
 public:
  void SetUp() override {
    RenderViewHostTestHarness::SetUp();
    scoped_feature_list_.InitAndEnableFeature(
        features::kWebUIInProcessResourceLoadingV2);

    auto& config_map = WebUIConfigMap::GetInstance();
    config_map.AddWebUIConfig(
        std::make_unique<TestWebUIV2EnabledConfig>("initial-webui"));
    config_map.AddWebUIConfig(
        std::make_unique<TestWebUIV2EnabledConfig>("other"));
    config_map.AddWebUIConfig(
        std::make_unique<TestWebUIV2EnabledConfig>("theme"));
  }

  void TearDown() override {
    auto& config_map = WebUIConfigMap::GetInstance();
    config_map.RemoveConfig(GURL("chrome://initial-webui"));
    config_map.RemoveConfig(GURL("chrome://other"));
    config_map.RemoveConfig(GURL("chrome://theme"));
    RenderViewHostTestHarness::TearDown();
  }

  void AddDataSource(const std::string& source_name) {
    URLDataManagerBackend* data_backend =
        URLDataManagerBackend::GetForBrowserContext(browser_context());
    auto* data_source = CreateDataSource(source_name);
    data_source->SetResourcePathToResponse("test.js", "content");
    data_backend->AddDataSource(data_source);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(WebUIImplRenderViewHostTest,
       GetLocalResourceLoaderConfigMatchingOrigin) {
  std::unique_ptr<WebUIImpl> web_ui =
      std::make_unique<WebUIImpl>(web_contents());
  web_ui->SetRenderFrameHost(main_rfh());
  AddDataSource("initial-webui");
  auto origin = url::Origin::Create(GURL("chrome://initial-webui"));

  auto config = web_ui->GetLocalResourceLoaderConfigForTesting(
      browser_context(),
      URLDataManagerBackend::GetForBrowserContext(browser_context()), origin,
      /*controller=*/nullptr);

  EXPECT_TRUE(config->sources.contains(origin));
}

TEST_F(WebUIImplRenderViewHostTest,
       GetLocalResourceLoaderConfigMismatchingOrigin) {
  std::unique_ptr<WebUIImpl> web_ui =
      std::make_unique<WebUIImpl>(web_contents());
  web_ui->SetRenderFrameHost(main_rfh());
  AddDataSource("other");
  auto origin = url::Origin::Create(GURL("chrome://other"));
  auto initial_origin = url::Origin::Create(GURL("chrome://initial-webui"));

  auto config = web_ui->GetLocalResourceLoaderConfigForTesting(
      browser_context(),
      URLDataManagerBackend::GetForBrowserContext(browser_context()),
      initial_origin, /*controller=*/nullptr);

  EXPECT_FALSE(config->sources.contains(origin));
}

TEST_F(WebUIImplRenderViewHostTest,
       LocalResourceLoaderConfigWithSharedDataSource) {
  std::unique_ptr<WebUIImpl> web_ui =
      std::make_unique<WebUIImpl>(web_contents());
  web_ui->SetRenderFrameHost(main_rfh());

  auto controller = std::make_unique<MockWebUIController>(web_ui.get());
  auto* controller_ptr = controller.get();
  web_ui->SetController(std::move(controller));

  // Add a shared data source via callback.
  controller_ptr->SetPopulateCallback(base::BindLambdaForTesting(
      [&](blink::mojom::LocalResourceLoaderConfig* config,
          const url::Origin& current_origin) {
        EXPECT_EQ(current_origin,
                  url::Origin::Create(GURL("chrome://initial-webui")));
        auto source = blink::mojom::LocalResourceSource::New();
        source->replacement_strings["key"] = "value";
        config->sources[url::Origin::Create(GURL("chrome://theme"))] =
            std::move(source);
      }));

  auto origin = url::Origin::Create(GURL("chrome://theme"));

  // The shared source should be included in the config.
  auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      browser_context(),
      URLDataManagerBackend::GetForBrowserContext(browser_context()),
      url::Origin::Create(GURL("chrome://initial-webui")), controller_ptr);

  EXPECT_TRUE(config->sources.contains(origin));
  const auto& config_source = config->sources[origin];
  ASSERT_TRUE(config_source);
  EXPECT_EQ(config_source->replacement_strings["key"], "value");
}

TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       StaticResourceCachingOptInAllowsIdenticalReplacementAndStringUpdates) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kContentStartupOptimizations);

  URLDataManagerBackend data_backend;
  const url::Origin origin = url::Origin::Create(GURL("chrome://static-ui"));
  auto* first = CreateDataSource("static-ui");
  first->AddResourcePath("app.js", 10);
  first->EnableStaticResourceCaching();
  data_backend.AddDataSource(first);

  auto config1 = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend, origin, /*controller=*/nullptr);
  EXPECT_TRUE(config1->sources[origin]->allow_static_resource_caching);
  // Localized string updates remain allowed after freezing path-to-IDR.
  first->AddString("theme", "dark");

  auto* second = CreateDataSource("static-ui");
  second->AddResourcePath("app.js", 10);
  second->EnableStaticResourceCaching();
  data_backend.AddDataSource(second);
  auto config2 = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
      &browser_context_, &data_backend, origin, /*controller=*/nullptr);
  EXPECT_TRUE(config2->sources[origin]->allow_static_resource_caching);
}

TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       StaticResourceCachingSkippedWhenFeatureDisabled) {
  const url::Origin origin = url::Origin::Create(GURL("chrome://static-ui"));
  for (bool umbrella_enabled : {false, true}) {
    base::test::ScopedFeatureList scoped_feature_list;
    if (umbrella_enabled) {
      scoped_feature_list.InitAndEnableFeatureWithParameters(
          features::kContentStartupOptimizations,
          {{features::kWebUICacheStaticResources.name, "false"}});
    } else {
      scoped_feature_list.InitAndDisableFeature(
          features::kContentStartupOptimizations);
    }

    URLDataManagerBackend backend;
    auto* first = CreateDataSource("static-ui");
    first->AddResourcePath("logo.svg", 10);
    first->EnableStaticResourceCaching();
    backend.AddDataSource(first);
    WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &backend, origin, /*controller=*/nullptr);

    // Neither freezing nor mapping verification runs when disabled.
    first->AddResourcePath("logo.svg", 20);
    auto config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &backend, origin, /*controller=*/nullptr);
    EXPECT_EQ(config->sources[origin]
                  ->path_to_resource_map["logo.svg"]
                  ->get_resource_id(),
              20);

    auto* remapped = CreateDataSource("static-ui");
    remapped->AddResourcePath("logo.svg", 30);
    remapped->EnableStaticResourceCaching();
    backend.AddDataSource(remapped);
    config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &backend, origin, /*controller=*/nullptr);
    EXPECT_EQ(config->sources[origin]
                  ->path_to_resource_map["logo.svg"]
                  ->get_resource_id(),
              30);

    auto* opted_out = CreateDataSource("static-ui");
    opted_out->AddResourcePath("logo.svg", 30);
    backend.AddDataSource(opted_out);
    config = WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &backend, origin, /*controller=*/nullptr);
    EXPECT_FALSE(config->sources[origin]->allow_static_resource_caching);
  }
}

#if defined(GTEST_HAS_DEATH_TEST) && !BUILDFLAG(IS_ANDROID)
TEST_F(WebUIImplLocalResourceLoaderConfigTest, AddStringAfterFreezeCrashes) {
  URLDataManagerBackend data_backend;
  WebUIDataSourceImpl* source = CreateDataSource("test-source");
  data_backend.AddDataSource(source);

  source->UseStringsJs();
  source->AddString("foo", "bar");

  base::flat_map<std::string, std::string> resource_map;
  source->PopulateWebUIResources(resource_map);

  EXPECT_DEATH(source->AddString("baz", "qux"), "");
}

TEST_F(WebUIImplLocalResourceLoaderConfigTest,
       StaticResourceCachingEnforcesImmutablePathMapping) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(
      features::kContentStartupOptimizations);
  const url::Origin origin = url::Origin::Create(GURL("chrome://static-ui"));
  auto setup = [&](URLDataManagerBackend& backend) {
    auto* first = CreateDataSource("static-ui");
    first->AddResourcePath("logo.svg", 10);
    first->EnableStaticResourceCaching();
    backend.AddDataSource(first);
    WebUIImpl::GetLocalResourceLoaderConfigForTesting(
        &browser_context_, &backend, origin, /*controller=*/nullptr);
    return first;
  };

  // Mutating path-to-IDR after building config crashes.
  {
    URLDataManagerBackend backend;
    WebUIDataSourceImpl* source = setup(backend);
    EXPECT_DEATH(source->AddResourcePath("logo.svg", 20), "");
  }

  // Replacing an opted-in source with a different resource ID crashes.
  {
    URLDataManagerBackend backend;
    setup(backend);
    auto* remapped = CreateDataSource("static-ui");
    remapped->AddResourcePath("logo.svg", 20);
    remapped->EnableStaticResourceCaching();
    backend.AddDataSource(remapped);
    EXPECT_DEATH(WebUIImpl::GetLocalResourceLoaderConfigForTesting(
                     &browser_context_, &backend, origin,
                     /*controller=*/nullptr),
                 "");
  }

  // Replacing an opted-in source with an opted-out source crashes.
  {
    URLDataManagerBackend backend;
    setup(backend);
    auto* opted_out = CreateDataSource("static-ui");
    opted_out->AddResourcePath("logo.svg", 10);
    backend.AddDataSource(opted_out);
    EXPECT_DEATH(WebUIImpl::GetLocalResourceLoaderConfigForTesting(
                     &browser_context_, &backend, origin,
                     /*controller=*/nullptr),
                 "");
  }
}
#endif

}  // namespace content
