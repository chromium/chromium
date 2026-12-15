// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/extension_protocols.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_writer.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/test/power_monitor_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_file_util.h"
#include "base/test/values_test_util.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/extensions/chrome_content_verifier_delegate.h"
#include "chrome/browser/extensions/chrome_extensions_browser_client.h"
#include "chrome/browser/extensions/test_extension_system.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/testing_profile.h"
#include "components/crx_file/id_util.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/component_extension_resource_manager.h"
#include "extensions/browser/content_verifier/content_verifier.h"
#include "extensions/browser/content_verifier/test_utils.h"
#include "extensions/browser/extension_config_map.h"
#include "extensions/browser/extension_config_map_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_builder.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_paths.h"
#include "extensions/common/file_util.h"
#include "extensions/test/test_extension_dir.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe_utils.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/test/test_url_loader_client.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/referrer_utils.h"
#include "url/origin.h"

static_assert(BUILDFLAG(ENABLE_EXTENSIONS_CORE));

namespace extensions {
namespace {

using extensions::ExtensionRegistry;
using network::mojom::URLLoader;
using testing::_;
using testing::StrictMock;

constexpr char kValidTrialToken1[] = "valid_token_1";
constexpr char kValidTrialToken2[] = "valid_token_2";
constexpr char kTrialTokensHeaderValue[] = "valid_token_1, valid_token_2";

base::FilePath GetTestPath(const std::string& name) {
  base::FilePath path;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &path));
  return path.AppendASCII("extensions").AppendASCII(name);
}

base::FilePath GetContentVerifierTestPath() {
  base::FilePath path;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &path));
  return path.AppendASCII("extensions")
      .AppendASCII("content_hash_fetcher")
      .AppendASCII("different_sized_files");
}

scoped_refptr<const Extension> CreateTestExtension(const std::string& name,
                                                   bool incognito_split_mode) {
  return ExtensionBuilder(name)
      .SetManifestKey("incognito", incognito_split_mode ? "split" : "spanning")
      .SetPath(GetTestPath("response_headers"))
      .SetLocation(mojom::ManifestLocation::kInternal)
      .Build();
}

scoped_refptr<const Extension> CreateWebStoreExtension() {
  base::FilePath path;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_RESOURCES, &path));
  path = path.AppendASCII("web_store");

  return ExtensionBuilder("WebStore")
      .SetManifestKey("icons",
                      base::DictValue().Set("16", "webstore_icon_16.png"))
      .SetManifestKey(
          "web_accessible_resources",
          base::ListValue().Append(
              base::DictValue()
                  .Set("resources",
                       base::ListValue().Append("webstore_icon_16.png"))
                  .Set("matches", base::ListValue().Append("*://*/*"))))
      .SetPath(path)
      .SetLocation(mojom::ManifestLocation::kComponent)
      .Build();
}

scoped_refptr<const Extension> CreateTestResponseHeaderExtension() {
  return ExtensionBuilder("An extension with web-accessible resources")
      .SetManifestKey(
          "web_accessible_resources",
          base::ListValue().Append(
              base::DictValue()
                  .Set("resources", base::ListValue()
                                        .Append("test.dat")
                                        .Append("mime_type_sniffer_test.gif1"))
                  .Set("matches", base::ListValue().Append("*://*/*"))))
      .SetManifestKey("background",
                      base::DictValue().Set("service_worker", "background.js"))
      .SetManifestKey(
          "trial_tokens",
          base::ListValue().Append(kValidTrialToken1).Append(kValidTrialToken2))
      .SetPath(GetTestPath("response_headers"))
      .Build();
}

scoped_refptr<const Extension> CreateTestModuleResponseHeaderExtension() {
  return ExtensionBuilder("A module extension")
      .SetManifestKey("export", base::DictValue())
      .SetPath(GetTestPath("response_headers"))
      .Build();
}

scoped_refptr<const Extension> CreateTestModuleImporterResponseHeaderExtension(
    const std::string& module_extension_id) {
  return ExtensionBuilder("A module importer extension")
      .SetManifestKey("import", base::ListValue().Append(base::DictValue().Set(
                                    "id", module_extension_id)))
      .SetManifestKey(
          "trial_tokens",
          base::ListValue().Append(kValidTrialToken1).Append(kValidTrialToken2))
      .SetPath(GetTestPath("response_headers"))
      .Build();
}

// Helper function to create a |ResourceRequest| for testing purposes.
network::ResourceRequest CreateResourceRequest(
    const std::string& method,
    network::mojom::RequestDestination destination,
    const GURL& url) {
  network::ResourceRequest request;
  request.method = method;
  request.url = url;
  request.site_for_cookies =
      net::SiteForCookies::FromUrl(url);  // bypass third-party cookie blocking.
  request.request_initiator =
      url::Origin::Create(url);  // ensure initiator set.
  request.referrer_policy = blink::ReferrerUtils::GetDefaultNetReferrerPolicy();
  request.destination = destination;
  request.is_outermost_main_frame =
      destination == network::mojom::RequestDestination::kDocument;
  return request;
}

// The result of either a URLRequest of a URLLoader response (but not both)
// depending on the on test type.
class GetResult {
 public:
  GetResult(network::mojom::URLResponseHeadPtr response,
            int result,
            std::string body = std::string())
      : response_(std::move(response)),
        result_(result),
        body_(std::move(body)) {}
  GetResult(GetResult&& other)
      : response_(std::move(other.response_)),
        result_(other.result_),
        body_(std::move(other.body_)) {}

  GetResult(const GetResult&) = delete;
  GetResult& operator=(const GetResult&) = delete;

  ~GetResult() = default;

  std::string GetResponseHeaderByName(const std::string& name) const {
    if (!response_ || !response_->headers) {
      return std::string();
    }
    return response_->headers->GetNormalizedHeader(name).value_or(
        std::string());
  }

  bool HasContentLengthHeader() {
    std::string content_length =
        GetResponseHeaderByName(net::HttpRequestHeaders::kContentLength);

    int length_value = 0;
    return !content_length.empty() &&
           base::StringToInt(content_length, &length_value) && length_value > 0;
  }

  bool HeaderIsPresent(const std::string& name) {
    return !GetResponseHeaderByName(name).empty();
  }

  int result() const { return result_; }
  const std::string& body() const { return body_; }

 private:
  network::mojom::URLResponseHeadPtr response_;
  int result_;
  std::string body_;
};

}  // namespace

// This test lives in src/chrome instead of src/extensions because it tests
// functionality delegated back to Chrome via ChromeExtensionsBrowserClient.
// See chrome/browser/extensions/chrome_url_request_util.cc.
class ExtensionProtocolsTestBase : public testing::Test {
 public:
  explicit ExtensionProtocolsTestBase(bool force_incognito)
      : task_environment_(content::BrowserTaskEnvironment::IO_MAINLOOP),
        rvh_test_enabler_(
            std::make_unique<content::RenderViewHostTestEnabler>()),
        force_incognito_(force_incognito) {}

  void SetUp() override {
    testing::Test::SetUp();
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    testing_profile_ =
        TestingProfile::Builder().SetPath(temp_dir_.GetPath()).Build();
    contents_ = CreateTestWebContents();

    // Set up content verification.
    base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
    command_line->AppendSwitchASCII(
        switches::kExtensionContentVerification,
        switches::kExtensionContentVerificationEnforce);
    content_verifier_ = base::MakeRefCounted<ContentVerifier>(
        browser_context(),
        std::make_unique<ChromeContentVerifierDelegate>(browser_context()));
    content_verifier_->Start();
    static_cast<TestExtensionSystem*>(ExtensionSystem::Get(browser_context()))
        ->set_content_verifier(content_verifier_.get());
    loader_factory_.Bind(
        CreateExtensionNavigationURLLoaderFactory(browser_context(), false));
  }

  void TearDown() override {
    contents_.reset();
    loader_factory_.reset();
    content_verifier_->Shutdown();
    content_verifier_.reset();
    testing_profile_.reset();
    // Shut down the PowerMonitor if initialized.
    base::PowerMonitor::GetInstance()->ShutdownForTesting();
  }

  GetResult RequestOrLoad(
      const GURL& url,
      network::mojom::RequestDestination destination,
      const std::optional<url::Origin>& request_initiator = std::nullopt) {
    return LoadURL(url, destination, request_initiator);
  }

  GetResult RequestOrLoad(network::ResourceRequest request) {
    return LoadURLFromFactory(loader_factory_.get(), std::move(request));
  }

  GetResult RequestOrLoadFromSubresourceFactory(
      network::ResourceRequest request,
      content::WebContents* web_contents = nullptr) {
    content::WebContents* target_contents =
        web_contents ? web_contents : contents_.get();
    CHECK(target_contents);
    mojo::Remote<network::mojom::URLLoaderFactory> subresource_factory;
    subresource_factory.Bind(CreateExtensionURLLoaderFactory(
        target_contents->GetPrimaryMainFrame()->GetProcess()->GetID(),
        target_contents->GetPrimaryMainFrame()->GetRoutingID()));
    return LoadURLFromFactory(subresource_factory.get(), std::move(request));
  }

  GetResult RequestOrLoadFromSubresourceFactory(
      const GURL& url,
      network::mojom::RequestDestination destination,
      const std::optional<url::Origin>& request_initiator = std::nullopt) {
    network::ResourceRequest request =
        CreateResourceRequest("GET", destination, url);
    if (request_initiator.has_value()) {
      request.request_initiator = request_initiator;
    }
    return RequestOrLoadFromSubresourceFactory(std::move(request));
  }

  void AddExtension(const scoped_refptr<const Extension>& extension,
                    bool incognito_enabled,
                    bool notifications_disabled) {
    EXPECT_TRUE(extension_registry()->AddEnabled(extension));
    extension_registry()->TriggerOnLoaded(extension.get());
    ExtensionPrefs::Get(browser_context())
        ->SetIsIncognitoEnabled(extension->id(), incognito_enabled);
  }

  void RemoveExtension(const scoped_refptr<const Extension>& extension,
                       const UnloadedExtensionReason reason) {
    EXPECT_TRUE(extension_registry()->RemoveEnabled(extension->id()));
    extension_registry()->TriggerOnUnloaded(extension.get(), reason);
    if (reason == UnloadedExtensionReason::DISABLE)
      EXPECT_TRUE(extension_registry()->AddDisabled(extension));
  }

  // Helper method to create a URL request/loader, call RequestOrLoad on it, and
  // return the result. If |extension| hasn't already been added to
  // extension_registry(), this will add it.
  GetResult DoRequestOrLoad(const scoped_refptr<Extension> extension,
                            const std::string& relative_path) {
    if (!extension_registry()->enabled_extensions().Contains(extension->id())) {
      AddExtension(extension.get(),
                   /*incognito_enabled=*/false,
                   /*notifications_disabled=*/false);
    }
    return RequestOrLoad(extension->ResolveExtensionURL(relative_path),
                         network::mojom::RequestDestination::kDocument);
  }

  ExtensionRegistry* extension_registry() {
    return ExtensionRegistry::Get(browser_context());
  }

  content::BrowserContext* browser_context() {
    return force_incognito_ ? testing_profile_->GetPrimaryOTRProfile(
                                  /*create_if_needed=*/true)
                            : testing_profile_.get();
  }

  void EnableSimulationOfSystemSuspendForRequests() {
    power_monitor_source_.emplace();
  }

 protected:
  std::unique_ptr<content::WebContents> CreateTestWebContents() {
    auto site_instance = content::SiteInstance::Create(browser_context());
    return content::WebContentsTester::CreateTestWebContents(
        browser_context(), std::move(site_instance));
  }

  scoped_refptr<ContentVerifier> content_verifier_;
  std::unique_ptr<content::WebContents> contents_;

 private:
  GetResult LoadURL(
      const GURL& url,
      network::mojom::RequestDestination destination,
      const std::optional<url::Origin>& request_initiator = std::nullopt) {
    return LoadURLFromFactory(loader_factory_.get(), url, destination,
                              request_initiator);
  }

  GetResult LoadURLFromFactory(network::mojom::URLLoaderFactory* factory,
                               network::ResourceRequest request) {
    constexpr int32_t kRequestId = 28;

    mojo::PendingRemote<network::mojom::URLLoader> loader;
    network::TestURLLoaderClient client;
    factory->CreateLoaderAndStart(
        loader.InitWithNewPipeAndPassReceiver(), kRequestId,
        network::mojom::kURLLoadOptionNone, request, client.CreateRemote(),
        net::MutableNetworkTrafficAnnotationTag(TRAFFIC_ANNOTATION_FOR_TESTS));

    // If `power_monitor_source_` is set, simulates power suspend and resume
    // notifications. These notifications are posted tasks that will be executed
    // by `client.RunUntilComplete()`.
    if (power_monitor_source_) {
      power_monitor_source_->Suspend();
      power_monitor_source_->Resume();
    }

    client.RunUntilComplete();
    std::string body;
    if (client.response_body().is_valid()) {
      mojo::BlockingCopyToString(client.response_body_release(), &body);
    }
    return GetResult(client.response_head().Clone(),
                     client.completion_status().error_code, std::move(body));
  }

  GetResult LoadURLFromFactory(
      network::mojom::URLLoaderFactory* factory,
      const GURL& url,
      network::mojom::RequestDestination destination,
      const std::optional<url::Origin>& request_initiator = std::nullopt) {
    network::ResourceRequest request =
        CreateResourceRequest("GET", destination, url);
    if (request_initiator.has_value()) {
      request.request_initiator = request_initiator;
    }
    return LoadURLFromFactory(factory, std::move(request));
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<content::RenderViewHostTestEnabler> rvh_test_enabler_;
  mojo::Remote<network::mojom::URLLoaderFactory> loader_factory_;
  // Must outlive `testing_profile_`, whose files live in this directory.
  base::ScopedTempDir temp_dir_;
  std::unique_ptr<TestingProfile> testing_profile_;
  const bool force_incognito_;
  std::optional<base::test::ScopedPowerMonitorTestSource> power_monitor_source_;
};

class ExtensionProtocolsTest : public ExtensionProtocolsTestBase {
 public:
  ExtensionProtocolsTest()
      : ExtensionProtocolsTestBase(false /*force_incognito*/) {}
};

class ExtensionProtocolsIncognitoTest : public ExtensionProtocolsTestBase {
 public:
  ExtensionProtocolsIncognitoTest()
      : ExtensionProtocolsTestBase(true /*force_incognito*/) {}
};

// Tests that making a chrome-extension request in an incognito context is
// only allowed under the right circumstances (if the extension is allowed
// in incognito, and it's either a non-main-frame request or a split-mode
// extension).
TEST_F(ExtensionProtocolsIncognitoTest, IncognitoRequest) {
  struct TestCase {
    // Inputs.
    std::string name;
    bool incognito_split_mode;
    bool incognito_enabled;

    // Expected result.
    bool should_allow_main_frame_load;
  } test_cases[] = {
      {"spanning disabled", false, false, false},
      {"split disabled", true, false, false},
      {"spanning enabled", false, true, false},
      {"split enabled", true, true, true},
  };

  for (const auto& test_case : test_cases) {
    scoped_refptr<const Extension> extension =
        CreateTestExtension(test_case.name, test_case.incognito_split_mode);
    AddExtension(extension, test_case.incognito_enabled, false);

    // First test a main frame request.
    // It doesn't matter that the resource doesn't exist. If the resource
    // is blocked, we should see BLOCKED_BY_CLIENT. Otherwise, the request
    // should just fail because the file doesn't exist.
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("404.html"),
                      network::mojom::RequestDestination::kDocument);

    if (test_case.should_allow_main_frame_load) {
      EXPECT_EQ(net::ERR_FILE_NOT_FOUND, get_result.result()) << test_case.name;
    } else {
      EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result())
          << test_case.name;
    }
    // Subframe navigation requests are blocked in ExtensionNavigationThrottle
    // which isn't added in this unit test. This is tested in an integration
    // test in ExtensionResourceRequestPolicyTest.IframeNavigateToInaccessible.
    RemoveExtension(extension, UnloadedExtensionReason::UNINSTALL);
  }
}

// Tests getting a resource for a component extension works correctly, both when
// the extension is enabled and when it is disabled.
TEST_F(ExtensionProtocolsTest, ComponentResourceRequest) {
  scoped_refptr<const Extension> extension = CreateWebStoreExtension();
  AddExtension(extension, false, false);

  // First test it with the extension enabled.
  {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("webstore_icon_16.png"),
                      network::mojom::RequestDestination::kVideo);
    EXPECT_EQ(net::OK, get_result.result());
    EXPECT_TRUE(get_result.HasContentLengthHeader());
    EXPECT_EQ("image/png", get_result.GetResponseHeaderByName(
                               net::HttpRequestHeaders::kContentType));
    // TODO(crbug.com/333078381): remove "Content-Security-Policy" header from
    // images.
    EXPECT_TRUE(get_result.HeaderIsPresent("Content-Security-Policy"));
  }

  // And then test it with the extension disabled.
  RemoveExtension(extension, UnloadedExtensionReason::DISABLE);
  {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("webstore_icon_16.png"),
                      network::mojom::RequestDestination::kVideo);
    EXPECT_EQ(net::OK, get_result.result());
    EXPECT_TRUE(get_result.HasContentLengthHeader());
    EXPECT_EQ("image/png", get_result.GetResponseHeaderByName(
                               net::HttpRequestHeaders::kContentType));
  }
}

// Tests getting a dynamic resource (i.e., /strings.m.js) for a component
// extension.
TEST_F(ExtensionProtocolsTest, ComponentDynamicResourceRequest) {
  scoped_refptr<const Extension> extension = CreateWebStoreExtension();
  AddExtension(extension, false, false);

  class TestConfigProvider : public ExtensionConfigProvider {
   public:
    explicit TestConfigProvider(const ExtensionId& extension_id)
        : ExtensionConfigProvider(extension_id) {}
    base::DictValue GetLoadTimeData(content::BrowserContext& context) override {
      base::DictValue dict;
      dict.Set("dynamicTestKey", "dynamicTestValue");
      return dict;
    }
  };

  auto* config_map = ExtensionConfigMapFactory::GetOrCreateForBrowserContext(
      browser_context());
  config_map->RegisterConfigProvider(
      std::make_unique<TestConfigProvider>(extension->id()));

  auto get_result = RequestOrLoad(extension->GetResourceURL("strings.m.js"),
                                  network::mojom::RequestDestination::kScript);
  EXPECT_EQ(net::OK, get_result.result());
  EXPECT_TRUE(get_result.HeaderIsPresent("Content-Type"));
  EXPECT_EQ("text/javascript; charset=utf-8",
            get_result.GetResponseHeaderByName(
                net::HttpRequestHeaders::kContentType));
  EXPECT_EQ("no-cache", get_result.GetResponseHeaderByName("Cache-Control"));

  base::DictValue expected_dict;
  expected_dict.Set("dynamicTestKey", "dynamicTestValue");
  std::string expected_js =
      base::StringPrintf(extensions::kDynamicStringsModuleTemplate,
                         base::WriteJson(expected_dict).value_or("{}").c_str());
  EXPECT_EQ(expected_js, get_result.body());
}

// Tests that i18n template replacements ($i18n{...}) are applied when loading
// HTML, CSS, and JS resources from disk for extensions with registered
// template replacements (e.g., component extensions updated via Component
// Updater or sideloaded from disk).
TEST_F(ExtensionProtocolsTest, TemplateReplacementsAppliedForDiskResources) {
  TestExtensionDir test_dir;
  constexpr char kManifest[] = R"(
      {
        "name": "Disk Component Ext",
        "manifest_version": 3,
        "version": "1.0",
        "web_accessible_resources": [{
          "resources": [ "*" ],
          "matches": [ "*://*/*" ]
        }]
      })";
  test_dir.WriteManifest(kManifest);
  test_dir.WriteFile(FILE_PATH_LITERAL("page.html"),
                     "<html dir=\"$i18n{textdirection}\">"
                     "<title>$i18n{pageTitle}</title></html>");
  test_dir.WriteFile(FILE_PATH_LITERAL("style.css"),
                     R"(body { content: "$i18n{pageTitle}"; })");
  test_dir.WriteFile(FILE_PATH_LITERAL("app.js"),
                     "const tmpl = `<!--_html_template_start_-->"
                     "<h1>$i18n{pageTitle}</h1><!--_html_template_end_-->`;");
  test_dir.WriteFile(FILE_PATH_LITERAL("unknown_key.html"),
                     "<div>$i18n{unknownKey}</div>");
  test_dir.WriteFile(FILE_PATH_LITERAL("unknown_key.js"),
                     "const tmpl = `<!--_html_template_start_-->"
                     "<h1>$i18n{unknownKey}</h1><!--_html_template_end_-->`;");

  base::DictValue manifest = base::test::ParseJsonDict(kManifest);
  scoped_refptr<const Extension> extension =
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetPath(test_dir.UnpackedPath())
          .SetLocation(mojom::ManifestLocation::kComponent)
          .Build();
  ASSERT_TRUE(extension);
  AddExtension(extension, /*incognito_enabled=*/false,
               /*notifications_disabled=*/false);

  class TestConfigProvider : public ExtensionConfigProvider {
   public:
    TestConfigProvider(const ExtensionId& extension_id,
                       bool should_replace_i18n_templates)
        : ExtensionConfigProvider(extension_id),
          should_replace_i18n_templates_(should_replace_i18n_templates) {}
    bool ShouldReplaceI18nTemplates() const override {
      return should_replace_i18n_templates_;
    }
    base::DictValue GetLoadTimeData(content::BrowserContext& context) override {
      base::DictValue dict;
      dict.Set("textdirection", "ltr");
      dict.Set("pageTitle", "Localized Title");
      return dict;
    }

   private:
    const bool should_replace_i18n_templates_;
  };

  auto* config_map = ExtensionConfigMapFactory::GetOrCreateForBrowserContext(
      browser_context());

  // When `ShouldReplaceI18nTemplates()` is false (the default), disk resources
  // are served unmodified without template replacement overhead.
  config_map->RegisterConfigProvider(std::make_unique<TestConfigProvider>(
      extension->id(), /*should_replace_i18n_templates=*/false));
  {
    auto html_result =
        RequestOrLoad(extension->GetResourceURL("page.html"),
                      network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, html_result.result());
    EXPECT_EQ(
        "<html dir=\"$i18n{textdirection}\">"
        "<title>$i18n{pageTitle}</title></html>",
        html_result.body());
  }

  // When `ShouldReplaceI18nTemplates()` is true, HTML, CSS, and JS resources
  // served from disk have $i18n{...} placeholders replaced.
  config_map->ClearProvidersForTesting();
  config_map->RegisterConfigProvider(std::make_unique<TestConfigProvider>(
      extension->id(), /*should_replace_i18n_templates=*/true));

  auto html_result =
      RequestOrLoad(extension->GetResourceURL("page.html"),
                    network::mojom::RequestDestination::kDocument);
  EXPECT_EQ(net::OK, html_result.result());
  EXPECT_EQ(R"(<html dir="ltr"><title>Localized Title</title></html>)",
            html_result.body());

  auto css_result = RequestOrLoad(extension->GetResourceURL("style.css"),
                                  network::mojom::RequestDestination::kStyle);
  EXPECT_EQ(net::OK, css_result.result());
  EXPECT_EQ(R"(body { content: "Localized Title"; })", css_result.body());

  auto js_result = RequestOrLoad(extension->GetResourceURL("app.js"),
                                 network::mojom::RequestDestination::kScript);
  EXPECT_EQ(net::OK, js_result.result());
  EXPECT_EQ(
      "const tmpl = `<!--_html_template_start_-->"
      "<h1>Localized Title</h1><!--_html_template_end_-->`;",
      js_result.body());

  // If a disk resource references an unknown `$i18n{...}` key (e.g., when a
  // newer extension version is delivered via Component Updater to an older
  // browser binary), it should soft-fail and serve the file unchanged rather
  // than hitting a CHECK.
  auto unknown_html_result =
      RequestOrLoad(extension->GetResourceURL("unknown_key.html"),
                    network::mojom::RequestDestination::kDocument);
  EXPECT_EQ(net::OK, unknown_html_result.result());
  EXPECT_EQ("<div>$i18n{unknownKey}</div>", unknown_html_result.body());

  auto unknown_js_result =
      RequestOrLoad(extension->GetResourceURL("unknown_key.js"),
                    network::mojom::RequestDestination::kScript);
  EXPECT_EQ(net::OK, unknown_js_result.result());
  EXPECT_EQ(
      "const tmpl = `<!--_html_template_start_-->"
      "<h1>$i18n{unknownKey}</h1><!--_html_template_end_-->`;",
      unknown_js_result.body());
}

// Tests that a URL request for resource from an extension returns a few
// expected response headers.
TEST_F(ExtensionProtocolsTest, ResourceRequestResponseHeaders) {
  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  {
    auto get_result = RequestOrLoad(extension->GetResourceURL("test.dat"),
                                    network::mojom::RequestDestination::kVideo);
    EXPECT_EQ(net::OK, get_result.result());

    // Check that cache-related headers are set.
    std::string etag = get_result.GetResponseHeaderByName("ETag");
    EXPECT_TRUE(base::StartsWith(etag, "\"", base::CompareCase::SENSITIVE));
    EXPECT_TRUE(base::EndsWith(etag, "\"", base::CompareCase::SENSITIVE));

    EXPECT_EQ("no-cache", get_result.GetResponseHeaderByName("Cache-Control"));

    // We set test.dat as web-accessible, so it should have CORS headers.
    EXPECT_EQ(
        "*", get_result.GetResponseHeaderByName("Access-Control-Allow-Origin"));
    EXPECT_EQ("cross-origin", get_result.GetResponseHeaderByName(
                                  "Cross-Origin-Resource-Policy"));

    // Only background service worker script should be allowed to load as a
    // service worker.
    EXPECT_FALSE(get_result.HeaderIsPresent("Service-Worker-Allowed"));

    // COEP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Embedder-Policy"));

    // CSP header does not make sense in non-document responses
    // TODO(crbug.com/333078381): remove "Content-Security-Policy" header from
    // non-document responses and update this check.
    EXPECT_TRUE(get_result.HeaderIsPresent("Content-Security-Policy"));

    // COOP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Opener-Policy"));

    // Origin Trials header does not make sense in video resource responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Origin-Trial"));
  }
}

// Tests that request for background script returns a few expected response
// headers.
TEST_F(ExtensionProtocolsTest, BackgroundScriptRequestResponseHeaders) {
  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("background.js"),
                      network::mojom::RequestDestination::kServiceWorker);
    EXPECT_EQ(net::OK, get_result.result());

    // Check that cache-related headers are set.
    std::string etag = get_result.GetResponseHeaderByName("ETag");
    EXPECT_TRUE(base::StartsWith(etag, "\"", base::CompareCase::SENSITIVE));
    EXPECT_TRUE(base::EndsWith(etag, "\"", base::CompareCase::SENSITIVE));

    EXPECT_EQ("no-cache", get_result.GetResponseHeaderByName("Cache-Control"));

    // Background scripts are not web-accessible, so do not need CORS headers.
    EXPECT_FALSE(get_result.HeaderIsPresent("Access-Control-Allow-Origin"));
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Resource-Policy"));

    // Only background service worker script should be allowed to load as a
    // service worker.
    EXPECT_EQ("/",
              get_result.GetResponseHeaderByName("Service-Worker-Allowed"));

    // COEP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Embedder-Policy"));

    // Even though CSP is currently not respected for service workers, it
    // probably should be. We continue to send a CSP header for service worker
    // scripts for when this changes.
    // See also
    // https://github.com/w3c/webappsec-csp/issues/336#issuecomment-1274730655
    EXPECT_EQ("script-src 'self';",
              get_result.GetResponseHeaderByName("Content-Security-Policy"));

    // COOP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Opener-Policy"));

    // In MV3-style service workers origin trail tokens are served via service
    // worker Origin-Trial header.
    EXPECT_EQ(kTrialTokensHeaderValue,
              get_result.GetResponseHeaderByName("Origin-Trial"));
  }
}

// TODO(crbug.com/333078381): Add a test checking that:
// - when background.page or background.service_worker is specified requesting
//   generated background page fails
// - when no background is specified, requesting generated background page fails

TEST_F(ExtensionProtocolsTest, BackgroundPageRequestResponseHeaders) {
  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  {
    auto get_result = RequestOrLoad(
        extension->GetResourceURL(kGeneratedBackgroundPageFilename),
        network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, get_result.result());

    // Check that cache-related headers are omitted
    // TODO(crbug.com/333078381): consider adding these headers to generated
    // pages.
    EXPECT_FALSE(get_result.HeaderIsPresent("ETag"));
    EXPECT_FALSE(get_result.HeaderIsPresent("Cache-Control"));

    // Background pages are not web-accessible, so do not need CORS headers.
    EXPECT_FALSE(get_result.HeaderIsPresent("Access-Control-Allow-Origin"));
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Resource-Policy"));

    // Background page does not need to be loaded as a service worker.
    EXPECT_FALSE(get_result.HeaderIsPresent("Service-Worker-Allowed"));

    // Background page does not load cross-origin content so does not need COEP
    // header.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Embedder-Policy"));

    EXPECT_EQ("script-src 'self';",
              get_result.GetResponseHeaderByName("Content-Security-Policy"));

    // COOP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Opener-Policy"));
  }
}

// Tests that the generated background page is not served to a cross-origin
// request initiator.
TEST_F(ExtensionProtocolsTest, BackgroundPageCrossOriginRequestBlocked) {
  base::test::ScopedFeatureList feature_list(
      extensions_features::kRestrictGeneratedPathsInWebAccessibleResources);

  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  const GURL url = extension->GetResourceURL(kGeneratedBackgroundPageFilename);

  // Same-origin initiator succeeds.
  EXPECT_EQ(net::OK,
            RequestOrLoad(url, network::mojom::RequestDestination::kDocument,
                          extension->origin())
                .result());

  // Cross-origin initiator is blocked.
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT,
            RequestOrLoad(url, network::mojom::RequestDestination::kDocument,
                          url::Origin::Create(GURL("https://example.com")))
                .result());
}

// Tests that the generated background page is served to a cross-origin
// request initiator when the feature flag is disabled.
TEST_F(ExtensionProtocolsTest,
       BackgroundPageCrossOriginRequestAllowedFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      extensions_features::kRestrictGeneratedPathsInWebAccessibleResources);

  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  const GURL url = extension->GetResourceURL(kGeneratedBackgroundPageFilename);
  EXPECT_EQ(net::OK,
            RequestOrLoad(url, network::mojom::RequestDestination::kDocument,
                          url::Origin::Create(GURL("https://example.com")))
                .result());
}

// Tests that resources from imported module extensions get appropriately
// loaded with proper headers or rejected
TEST_F(ExtensionProtocolsTest, ModuleRequestResponseHeaders) {
  scoped_refptr<const Extension> module_extension =
      CreateTestModuleResponseHeaderExtension();
  scoped_refptr<const Extension> importer_extension =
      CreateTestModuleImporterResponseHeaderExtension(module_extension->id());
  AddExtension(module_extension, false, false);
  AddExtension(importer_extension, false, false);

  // Not imported id will fail.
  {
    auto get_result =
        RequestOrLoad(importer_extension->GetResourceURL(
                          "_modules/modaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/test.dat"),
                      network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }
  {
    auto get_result =
        RequestOrLoad(importer_extension->GetResourceURL(
                          "_modules/modaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/test.dat"),
                      network::mojom::RequestDestination::kServiceWorker);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // Imported resources get loaded with proper headers (inherited from
  // importer).
  {
    auto get_result =
        RequestOrLoad(importer_extension->GetResourceURL(
                          "_modules/" + module_extension->id() + "/test.dat"),
                      network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, get_result.result());

    // Check that cache-related headers are set.
    std::string etag = get_result.GetResponseHeaderByName("ETag");
    EXPECT_TRUE(base::StartsWith(etag, "\"", base::CompareCase::SENSITIVE));
    EXPECT_TRUE(base::EndsWith(etag, "\"", base::CompareCase::SENSITIVE));

    // Background pages are not web-accessible, so do not need CORS headers.
    EXPECT_FALSE(get_result.HeaderIsPresent("Access-Control-Allow-Origin"));
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Resource-Policy"));

    // Background page does not need to be loaded as a service worker.
    EXPECT_FALSE(get_result.HeaderIsPresent("Service-Worker-Allowed"));

    // Background page does not load cross-origin content so does not need COEP
    // header.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Embedder-Policy"));

    EXPECT_EQ("script-src 'self';",
              get_result.GetResponseHeaderByName("Content-Security-Policy"));

    // COOP header does not make sense in non-document responses.
    EXPECT_FALSE(get_result.HeaderIsPresent("Cross-Origin-Opener-Policy"));

    // Origin-Trial header should contain trials inherited from importer.
    EXPECT_EQ(kTrialTokensHeaderValue,
              get_result.GetResponseHeaderByName("Origin-Trial"));
  }
}

TEST_F(ExtensionProtocolsTest, InvalidBackgroundScriptRequest) {
  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  // Requesting script from background key with invalid destination is
  // forbidden.
  std::vector<network::mojom::RequestDestination> destinations = {
      // TODO(crbug.com/333078381): carefully consider which other
      // request destinations should be allowed or blocked and update
      // this test
      network::mojom::RequestDestination::kJson,
      network::mojom::RequestDestination::kStyle,
      network::mojom::RequestDestination::kVideo,
  };
  for (network::mojom::RequestDestination destination : destinations) {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("background.js"), destination);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result()) << destination;
  }
}

// Tests that a URL request for main frame or subframe from an extension
// succeeds, but subresources fail. See http://crbug.com/40338742.
TEST_F(ExtensionProtocolsTest, AllowFrameRequests) {
  scoped_refptr<const Extension> extension = CreateTestExtension("foo", false);
  AddExtension(extension, false, false);

  // All MAIN_FRAME requests should succeed. SUB_FRAME requests that are not
  // explicitly listed in web_accessible_resources or same-origin to the parent
  // should not succeed.
  {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("test.dat"),
                      network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, get_result.result());
  }

  // Subframe navigation requests are blocked in ExtensionNavigationThrottle
  // which isn't added in this unit test. This is tested in an integration test
  // in ExtensionResourceRequestPolicyTest.IframeNavigateToInaccessible.

  // And subresource types, such as media, should fail.
  {
    auto get_result = RequestOrLoad(extension->GetResourceURL("test.dat"),
                                    network::mojom::RequestDestination::kVideo);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }
}

// Tests that subresource requests from a non-extension renderer process
// respect web accessible resource policies even when requesting with a
// document destination.
TEST_F(ExtensionProtocolsTest, SubresourceRequestsDocumentDestination) {
  scoped_refptr<const Extension> extension = CreateTestExtension("foo", false);
  AddExtension(extension, false, false);

  // Non-web-accessible subresource requests specifying kDocument destination
  // from a non-extension process should be blocked.
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // Subresource requests specifying other destinations should also be blocked.
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kVideo);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // Subresource requests with empty destination should also be blocked.
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kEmpty);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // Non-web-accessible subresource requests with custom web initiator should
  // also be blocked.
  url::Origin web_origin = url::Origin::Create(GURL("http://example.com"));
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kDocument, web_origin);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // A resource that is listed in web_accessible_resources should succeed.
  scoped_refptr<const Extension> extension_with_war =
      CreateTestResponseHeaderExtension();
  AddExtension(extension_with_war, false, false);
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension_with_war->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kEmpty);
    EXPECT_EQ(net::OK, get_result.result());
  }

  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension_with_war->GetResourceURL("test.dat"),
        network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, get_result.result());
  }

  // Unlisted resources in an extension that has web_accessible_resources
  // should still be blocked.
  {
    auto get_result = RequestOrLoadFromSubresourceFactory(
        extension_with_war->GetResourceURL("background.js"),
        network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT, get_result.result());
  }

  // Navigation requests through the navigation factory remain allowed for
  // document destinations.
  {
    auto get_result =
        RequestOrLoad(extension->GetResourceURL("test.dat"),
                      network::mojom::RequestDestination::kDocument);
    EXPECT_EQ(net::OK, get_result.result());
  }
}

// A renderer hosting an ordinary web page must not be able to fetch resources
// from an extension that declares a `devtools_page`, regardless of what
// `request_initiator` it supplies. The exemption that lets DevTools load such
// resources should only apply to processes that actually host a DevTools page.
TEST_F(ExtensionProtocolsTest,
       DevToolsExtensionResourcesBlockedForWebRenderer) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("DevTools Extension")
          .SetManifestVersion(3)
          .SetManifestKey("devtools_page", "devtools.html")
          .SetPath(GetTestPath("response_headers"))
          .Build();
  AddExtension(extension, /*incognito_enabled=*/false,
               /*notifications_disabled=*/false);

  // Commit a web page so the test renderer process is associated with a web
  // origin rather than a DevTools origin.
  content::WebContentsTester::For(contents_.get())
      ->NavigateAndCommit(GURL("http://example.com/"));

  const GURL target = extension->GetResourceURL("test.dat");
  const struct {
    std::string_view description;
    std::optional<url::Origin> initiator;
  } cases[] = {
      {"no initiator", std::nullopt},
      {"devtools initiator", url::Origin::Create(GURL("devtools://devtools"))},
  };

  for (const auto& test_case : cases) {
    SCOPED_TRACE(test_case.description);
    network::ResourceRequest request;
    request.method = "GET";
    request.url = target;
    request.request_initiator = test_case.initiator;
    request.destination = network::mojom::RequestDestination::kImage;
    EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT,
              RequestOrLoadFromSubresourceFactory(std::move(request)).result());
  }

  // A renderer process that actually hosts a DevTools page must be allowed to
  // load the resource.
  std::unique_ptr<content::WebContents> devtools_contents =
      CreateTestWebContents();
  content::WebContentsTester::For(devtools_contents.get())
      ->NavigateAndCommit(
          GURL("devtools://devtools/bundled/devtools_app.html"));
  {
    network::ResourceRequest request;
    request.method = "GET";
    request.url = target;
    request.request_initiator =
        url::Origin::Create(GURL("devtools://devtools"));
    request.destination = network::mojom::RequestDestination::kImage;
    EXPECT_EQ(net::OK, RequestOrLoadFromSubresourceFactory(
                           std::move(request), devtools_contents.get())
                           .result());
  }

  // Browser-initiated requests (null child_id) with no initiator or with a
  // devtools initiator must continue to be allowed.
  {
    network::ResourceRequest request;
    request.method = "GET";
    request.url = target;
    request.request_initiator = std::nullopt;
    request.destination = network::mojom::RequestDestination::kImage;
    EXPECT_EQ(net::OK, RequestOrLoad(std::move(request)).result());
  }
  {
    network::ResourceRequest request;
    request.method = "GET";
    request.url = target;
    request.request_initiator =
        url::Origin::Create(GURL("devtools://devtools"));
    request.destination = network::mojom::RequestDestination::kImage;
    EXPECT_EQ(net::OK, RequestOrLoad(std::move(request)).result());
  }
}

// A renderer hosting an ordinary web page must not be able to bypass
// web-accessible resource checks by spoofing an opaque initiator whose
// precursor is the extension's origin. The allowed renderer path (a sandboxed
// extension page) is covered by SandboxedPagesTest.WebAccessibleResourcesTest.
TEST_F(ExtensionProtocolsTest, OpaqueInitiatorPrecursorBlockedForWebRenderer) {
  scoped_refptr<const Extension> extension =
      ExtensionBuilder("Test Extension")
          .SetManifestVersion(3)
          .SetPath(GetTestPath("response_headers"))
          .Build();
  AddExtension(extension, /*incognito_enabled=*/false,
               /*notifications_disabled=*/false);

  content::WebContentsTester::For(contents_.get())
      ->NavigateAndCommit(GURL("http://example.com/"));

  const GURL target = extension->GetResourceURL("test.dat");
  network::ResourceRequest request;
  request.method = "GET";
  request.url = target;
  request.request_initiator = extension->origin().DeriveNewOpaqueOrigin();
  request.destination = network::mojom::RequestDestination::kImage;
  EXPECT_EQ(net::ERR_BLOCKED_BY_CLIENT,
            RequestOrLoadFromSubresourceFactory(std::move(request)).result());

  // Browser-initiated requests (null child_id) with an opaque precursor
  // matching the extension remain allowed.
  {
    network::ResourceRequest browser_request;
    browser_request.method = "GET";
    browser_request.url = target;
    browser_request.request_initiator =
        extension->origin().DeriveNewOpaqueOrigin();
    browser_request.destination = network::mojom::RequestDestination::kImage;
    EXPECT_EQ(net::OK, RequestOrLoad(std::move(browser_request)).result());
  }
}

// Make sure requests for paths ending with a separator aren't allowed. See
// https://crbug.com/356878412.
TEST_F(ExtensionProtocolsTest, PathsWithTrailingSeparatorsAreNotAllowed) {
  base::FilePath extension_dir = GetTestPath("simple_with_file");
  std::u16string error;
  scoped_refptr<Extension> extension = file_util::LoadExtension(
      extension_dir, mojom::ManifestLocation::kInternal, Extension::NO_FLAGS,
      &error);
  ASSERT_NE(extension.get(), nullptr) << "error: " << error;

  // Loading "/file.html" should succeed.
  EXPECT_EQ(net::OK, DoRequestOrLoad(extension, "file.html").result());

  // Loading "/file.html/" should fail.
  base::FilePath relative_path =
      base::FilePath(FILE_PATH_LITERAL("file.html")).AsEndingWithSeparator();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());
}

// Make sure requests for paths ending with a dot or a space aren't resolved to
// the corresponding file without the ending dot or space, as it normally would
// on Windows. See https://crbug.com/400119351.
TEST_F(ExtensionProtocolsTest, PathsWithTrailingDotSpaceAreNotAllowed) {
  base::FilePath extension_dir = GetTestPath("simple_with_file");
  std::u16string error;
  scoped_refptr<Extension> extension = file_util::LoadExtension(
      extension_dir, mojom::ManifestLocation::kInternal, Extension::NO_FLAGS,
      &error);
  ASSERT_NE(extension.get(), nullptr) << "error: " << error;

  // Loading "/file.html" should succeed.
  EXPECT_EQ(net::OK, DoRequestOrLoad(extension, "file.html").result());

  // Loading "/file.html." and "/file.html " should fail.
  for (const std::string suffix : {".", "%20"}) {
    // Add the suffix manually, as `ResolveExtensionURL` strips trailing spaces.
    GURL url =
        GURL(extension->ResolveExtensionURL("file.html").spec() + suffix);
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
              RequestOrLoad(url, network::mojom::RequestDestination::kDocument)
                  .result());
  }
}

// Make sure directories with an index.html file aren't serving the file, i.e.
// index.html doesn't get any special treatment.
TEST_F(ExtensionProtocolsTest, DirectoryWithIndexHtml) {
  base::FilePath extension_dir = GetTestPath("simple_with_index_html");
  std::u16string error;
  scoped_refptr<Extension> extension = file_util::LoadExtension(
      extension_dir, mojom::ManifestLocation::kInternal, Extension::NO_FLAGS,
      &error);
  ASSERT_NE(extension.get(), nullptr) << "error: " << error;

  // Loading "/test_dir" should fail.
  base::FilePath relative_path(FILE_PATH_LITERAL("test_dir"));
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());

  // Loading "/test_dir/" should fail.
  relative_path = relative_path.AsEndingWithSeparator();
  EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());

  // Loading "/test_dir/index.html" explicitly should succeed.
  relative_path = relative_path.AppendASCII("index.html");
  EXPECT_EQ(net::OK,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());
}

TEST_F(ExtensionProtocolsTest, MetadataFolder) {
  base::FilePath extension_dir = GetTestPath("metadata_folder");
  std::u16string error;
  scoped_refptr<Extension> extension = file_util::LoadExtension(
      extension_dir, mojom::ManifestLocation::kInternal, Extension::NO_FLAGS,
      &error);
  ASSERT_NE(extension.get(), nullptr) << "error: " << error;

  // Loading "/test.html" should succeed.
  EXPECT_EQ(net::OK, DoRequestOrLoad(extension, "test.html").result());

  // Loading "/_metadata/verified_contents.json" should fail.
  base::FilePath relative_path =
      base::FilePath(kMetadataFolder).Append(kVerifiedContentsFilename);
  EXPECT_TRUE(base::PathExists(extension_dir.Append(relative_path)));
  EXPECT_NE(net::OK,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());

  // Loading "/_metadata/a.txt" should also fail.
  relative_path = base::FilePath(kMetadataFolder).AppendASCII("a.txt");
  EXPECT_TRUE(base::PathExists(extension_dir.Append(relative_path)));
  EXPECT_NE(net::OK,
            DoRequestOrLoad(extension, relative_path.AsUTF8Unsafe()).result());
}

// Tests that unreadable files and deleted files correctly go through
// ContentVerifyJob.
TEST_F(ExtensionProtocolsTest, VerificationSeenForFileAccessErrors) {
  // Unzip extension containing verification hashes to a temporary directory.
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath unzipped_path = temp_dir.GetPath();
  scoped_refptr<Extension> extension =
      content_verifier_test_utils::UnzipToDirAndLoadExtension(
          GetContentVerifierTestPath().AppendASCII("source.zip"),
          unzipped_path);
  ASSERT_TRUE(extension.get());
  ExtensionId extension_id = extension->id();

  const std::string kJs("1024.js");
  base::FilePath kRelativePath(FILE_PATH_LITERAL("1024.js"));

  // Valid and readable 1024.js.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    EXPECT_EQ(net::OK, DoRequestOrLoad(extension, kJs).result());
    EXPECT_EQ(ContentVerifyJob::NONE, observer.WaitForJobFinished());
  }

  // chmod -r 1024.js.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    base::FilePath file_path = unzipped_path.AppendASCII(kJs);
    ASSERT_TRUE(base::MakeFileUnreadable(file_path));
    EXPECT_EQ(net::ERR_ACCESS_DENIED, DoRequestOrLoad(extension, kJs).result());
    EXPECT_EQ(ContentVerifyJob::HASH_MISMATCH, observer.WaitForJobFinished());
    // NOTE: In production, hash mismatch would have disabled |extension|, but
    // since UnzipToDirAndLoadExtension() doesn't add the extension to
    // ExtensionRegistry, ChromeContentVerifierDelegate won't disable it.
    // TODO(lazyboy): We may want to update this to more closely reflect the
    // real flow.
  }

  // Delete 1024.js.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    base::FilePath file_path = unzipped_path.AppendASCII(kJs);
    ASSERT_TRUE(base::DieFileDie(file_path, false));
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
              DoRequestOrLoad(extension, kJs).result());
    EXPECT_EQ(ContentVerifyJob::HASH_MISMATCH, observer.WaitForJobFinished());
  }
}

// Tests that zero byte files correctly go through ContentVerifyJob.
TEST_F(ExtensionProtocolsTest, VerificationSeenForZeroByteFile) {
  const std::string kEmptyJs("empty.js");
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath unzipped_path = temp_dir.GetPath();

  scoped_refptr<Extension> extension =
      content_verifier_test_utils::UnzipToDirAndLoadExtension(
          GetContentVerifierTestPath().AppendASCII("source.zip"),
          unzipped_path);
  ASSERT_TRUE(extension.get());

  base::FilePath kRelativePath(FILE_PATH_LITERAL("empty.js"));
  ExtensionId extension_id = extension->id();

  // Sanity check empty.js.
  base::FilePath file_path = unzipped_path.AppendASCII(kEmptyJs);
  std::optional<int64_t> foo_file_size = base::GetFileSize(file_path);
  ASSERT_TRUE(foo_file_size.has_value());
  ASSERT_EQ(0, foo_file_size.value());

  // Request empty.js.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    EXPECT_EQ(net::OK, DoRequestOrLoad(extension, kEmptyJs).result());
    EXPECT_EQ(ContentVerifyJob::NONE, observer.WaitForJobFinished());
  }

  // chmod -r empty.js.
  // Unreadable empty file results in hash mismatch.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    ASSERT_TRUE(base::MakeFileUnreadable(file_path));
    EXPECT_EQ(net::ERR_ACCESS_DENIED,
              DoRequestOrLoad(extension, kEmptyJs).result());
    EXPECT_EQ(ContentVerifyJob::HASH_MISMATCH, observer.WaitForJobFinished());
  }

  // rm empty.js.
  // Deleted empty file results in hash mismatch.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    ASSERT_TRUE(base::DieFileDie(file_path, false));
    EXPECT_EQ(net::ERR_FILE_NOT_FOUND,
              DoRequestOrLoad(extension, kEmptyJs).result());
    EXPECT_EQ(ContentVerifyJob::HASH_MISMATCH, observer.WaitForJobFinished());
  }
}

TEST_F(ExtensionProtocolsTest, VerifyScriptListedAsIcon) {
  const std::string kBackgroundJs("background.js");
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath unzipped_path = temp_dir.GetPath();

  base::FilePath path;
  EXPECT_TRUE(base::PathService::Get(chrome::DIR_TEST_DATA, &path));

  scoped_refptr<Extension> extension =
      content_verifier_test_utils::UnzipToDirAndLoadExtension(
          path.AppendASCII("extensions")
              .AppendASCII("content_hash_fetcher")
              .AppendASCII("manifest_mislabeled_script")
              .AppendASCII("source.zip"),
          unzipped_path);
  ASSERT_TRUE(extension.get());

  base::FilePath kRelativePath(FILE_PATH_LITERAL("background.js"));
  ExtensionId extension_id = extension->id();

  // Request background.js.
  {
    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    EXPECT_EQ(net::OK, DoRequestOrLoad(extension, kBackgroundJs).result());
    EXPECT_EQ(ContentVerifyJob::NONE, observer.WaitForJobFinished());
  }

  // Modify background.js and request it.
  {
    base::FilePath file_path = unzipped_path.AppendASCII("background.js");
    const std::string content = "new content";
    EXPECT_TRUE(base::WriteFile(file_path, content));

    TestContentVerifySingleJobObserver observer(extension_id, kRelativePath);
    EXPECT_EQ(net::OK, DoRequestOrLoad(extension, kBackgroundJs).result());
    EXPECT_EQ(ContentVerifyJob::HASH_MISMATCH, observer.WaitForJobFinished());
  }
}

// Tests that mime types are properly set for returned extension resources.
TEST_F(ExtensionProtocolsTest, MimeTypesForKnownFiles) {
  TestExtensionDir test_dir;
  constexpr char kManifestV3[] = R"(
      {
        "name": "Test Ext",
        "manifest_version": 3,
        "version": "1",
        "web_accessible_resources": [{
          "resources": [ "*" ],
          "matches": [ "*://*/*" ]
        }]
      })";
  test_dir.WriteManifest(kManifestV3);
  base::DictValue manifest = base::test::ParseJsonDict(kManifestV3);
  ASSERT_FALSE(manifest.empty());

  test_dir.WriteFile(FILE_PATH_LITERAL("json_file.json"), "{}");
  test_dir.WriteFile(FILE_PATH_LITERAL("js_file.js"), "function() {}");

  base::FilePath unpacked_path = test_dir.UnpackedPath();
  ASSERT_TRUE(base::PathExists(unpacked_path.AppendASCII("json_file.json")));
  scoped_refptr<const Extension> extension =
      ExtensionBuilder()
          .SetManifest(std::move(manifest))
          .SetPath(unpacked_path)
          .SetLocation(mojom::ManifestLocation::kInternal)
          .Build();
  ASSERT_TRUE(extension);

  AddExtension(extension.get(), false, false);

  struct {
    const char* file_name;
    const char* expected_mime_type;
  } test_cases[] = {
      {"json_file.json", "application/json"},
      {"js_file.js", "text/javascript"},
      {"mem_file.mem", ""},
  };

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.file_name);
    EXPECT_EQ(
        test_case.expected_mime_type,
        RequestOrLoad(extension->GetResourceURL(test_case.file_name),
                      network::mojom::RequestDestination::kEmpty)
            .GetResponseHeaderByName(net::HttpRequestHeaders::kContentType));
  }
}

// Tests that requests for extension resources (including the generated
// background page) are not aborted on system suspend.
TEST_F(ExtensionProtocolsTest, ExtensionRequestsNotAborted) {
  base::FilePath extension_dir =
      GetTestPath("common").AppendASCII("background_script");
  std::u16string error;
  scoped_refptr<Extension> extension = file_util::LoadExtension(
      extension_dir, mojom::ManifestLocation::kInternal, Extension::NO_FLAGS,
      &error);
  ASSERT_TRUE(extension.get()) << error;

  EnableSimulationOfSystemSuspendForRequests();

  // Request the generated background page. Ensure the request completes
  // successfully.
  EXPECT_EQ(net::OK,
            DoRequestOrLoad(extension.get(), kGeneratedBackgroundPageFilename)
                .result());

  // Request the background.js file. Ensure the request completes successfully.
  EXPECT_EQ(net::OK,
            DoRequestOrLoad(extension.get(), "background.js").result());
}

// Tests that mime type sniffing is not performed for extension resources.
TEST_F(ExtensionProtocolsTest, MimeTypeSniffingNotPerformed) {
  scoped_refptr<const Extension> extension =
      CreateTestResponseHeaderExtension();
  AddExtension(extension, false, false);

  auto get_result =
      RequestOrLoad(extension->GetResourceURL("mime_type_sniffer_test.gif1"),
                    network::mojom::RequestDestination::kDocument);
  EXPECT_EQ(net::OK, get_result.result());

  // With mime sniffing, the content type would be image/gif.
  EXPECT_EQ("application/octet-stream",
            get_result.GetResponseHeaderByName("Content-Type"));
}

}  // namespace extensions
