// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/download_core_service.h"
#include "chrome/browser/download/download_request_limiter.h"
#include "chrome/browser/policy/policy_test_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/usb/usb_chooser_context.h"
#include "chrome/browser/usb/usb_chooser_context_factory.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/permissions/permission_request_manager.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/permission_descriptor_util.h"
#include "content/public/browser/permission_result.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/test/mock_bluetooth_adapter.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/test/fake_usb_device_info.h"
#include "services/network/public/cpp/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/permissions/permission_utils.h"
#include "third_party/blink/public/public_buildflags.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace policy {

namespace {
const char kURL[] = "http://example.com";
const char kCookieValue[] = "converted=true";
// Assigned to Philip J. Fry to fix eventually.
// TODO(maksims): use year 3000 when we get rid off the 32-bit
// versions. https://crbug.com/41258731
const char kCookieOptions[] = ";expires=Wed Jan 01 2038 00:00:00 GMT";
constexpr int kBlockAll = 2;

bool IsJavascriptEnabled(content::WebContents* contents) {
  return content::ExecJs(
      contents->GetPrimaryMainFrame(), "123",
      content::EvalJsOptions::EXECUTE_SCRIPT_HONOR_JS_CONTENT_SETTINGS);
}

}  // namespace

IN_PROC_BROWSER_TEST_F(PolicyTest, PRE_PRE_DefaultCookiesSetting) {
  // Verifies that cookies are deleted on shutdown. This test is split in 3
  // parts because it spans 2 browser restarts.

  Profile* profile = browser()->GetProfile();
  GURL url(kURL);
  // No cookies at startup.
  EXPECT_TRUE(content::GetCookies(profile, url).empty());
  // Set a cookie now.
  std::string value = base::StrCat({kCookieValue, kCookieOptions});
  EXPECT_TRUE(content::SetCookie(profile, url, value));
  // Verify it was set.
  EXPECT_EQ(kCookieValue, GetCookies(profile, url));
}

IN_PROC_BROWSER_TEST_F(PolicyTest, PRE_DefaultCookiesSetting) {
  // Verify that the cookie persists across restarts.
  EXPECT_EQ(kCookieValue, GetCookies(browser()->GetProfile(), GURL(kURL)));
  // Now set the policy and the cookie should be gone after another restart.
  PolicyMap policies;
  policies.Set(key::kDefaultCookiesSetting, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
               base::Value(CONTENT_SETTING_SESSION_ONLY), nullptr);
  UpdateProviderPolicy(policies);
}

IN_PROC_BROWSER_TEST_F(PolicyTest, DefaultCookiesSetting) {
  // Verify that the cookie is gone.
  EXPECT_TRUE(GetCookies(browser()->GetProfile(), GURL(kURL)).empty());
}

IN_PROC_BROWSER_TEST_F(PolicyTest, PRE_PRE_WebsiteCookiesSetting) {
  // Verifies that cookies are deleted on shutdown. This test is split in 3
  // parts because it spans 2 browser restarts.

  Profile* profile = browser()->GetProfile();
  GURL url(kURL);
  // No cookies at startup.
  EXPECT_TRUE(content::GetCookies(profile, url).empty());
  // Set a cookie now.
  std::string value = base::StrCat({kCookieValue, kCookieOptions});
  EXPECT_TRUE(content::SetCookie(profile, url, value));
  // Verify it was set.
  EXPECT_EQ(kCookieValue, GetCookies(profile, url));
}

IN_PROC_BROWSER_TEST_F(PolicyTest, PRE_WebsiteCookiesSetting) {
  // Verify that the cookie persists across restarts.
  EXPECT_EQ(kCookieValue, GetCookies(browser()->GetProfile(), GURL(kURL)));
  // Now set the policy and the cookie should be gone after another restart.
  HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
      ->SetContentSettingDefaultScope(GURL(kURL), GURL(kURL),
                                      ContentSettingsType::COOKIES,
                                      CONTENT_SETTING_SESSION_ONLY);
}

IN_PROC_BROWSER_TEST_F(PolicyTest, WebsiteCookiesSetting) {
  // Verify that the cookie is gone.
  EXPECT_TRUE(GetCookies(browser()->GetProfile(), GURL(kURL)).empty());
}

IN_PROC_BROWSER_TEST_F(PolicyTest, Javascript) {
  // Verifies that Javascript can be disabled.
  content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_TRUE(IsJavascriptEnabled(contents));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS_CONSOLE));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS_DEVICES));

  // Disable Javascript via policy.
  PolicyMap policies;
  policies.Set(key::kJavascriptEnabled, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(false),
               nullptr);
  UpdateProviderPolicy(policies);
  // Reload the page.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  EXPECT_FALSE(IsJavascriptEnabled(contents));
  // Developer tools still work when javascript is disabled.
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS_CONSOLE));
  EXPECT_TRUE(chrome::IsCommandEnabled(browser(), IDC_DEV_TOOLS_DEVICES));
  // Javascript is always enabled for the internal pages.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(chrome::kChromeUIAboutURL)));
  EXPECT_TRUE(IsJavascriptEnabled(contents));

  // The javascript content setting policy overrides the javascript policy.
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  EXPECT_FALSE(IsJavascriptEnabled(contents));
  policies.Set(key::kDefaultJavaScriptSetting, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
               base::Value(CONTENT_SETTING_ALLOW), nullptr);
  UpdateProviderPolicy(policies);
  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));
  EXPECT_TRUE(IsJavascriptEnabled(contents));
}

class WebBluetoothPolicyTest : public PolicyTest {
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // TODO(juncai): Remove this switch once Web Bluetooth is supported on Linux
    // and Windows.
    // https://crbug.com/41229108
    // https://crbug.com/40425585
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    PolicyTest::SetUpCommandLine(command_line);
  }
};

// crbug.com/40679403
#if BUILDFLAG(IS_MAC) && defined(ARCH_CPU_ARM64)
#define MAYBE_Block DISABLED_Block
#else
#define MAYBE_Block Block
#endif  // BUILDFLAG(IS_MAC) && defined(ARCH_CPU_ARM64)
IN_PROC_BROWSER_TEST_F(WebBluetoothPolicyTest, MAYBE_Block) {
  // Fake the BluetoothAdapter to say it's present.
  scoped_refptr<device::MockBluetoothAdapter> adapter =
      new testing::NiceMock<device::MockBluetoothAdapter>;
  EXPECT_CALL(*adapter, IsPresent()).WillRepeatedly(testing::Return(true));
  auto bt_global_values =
      device::BluetoothAdapterFactory::Get()->InitGlobalOverrideValues();
  bt_global_values->SetLESupported(true);
  device::BluetoothAdapterFactory::SetAdapterForTesting(adapter);

  // Navigate to a secure context.
  embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("localhost", "/simple_page.html")));
  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_THAT(
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().Serialize(),
      testing::StartsWith("http://localhost:"));

  // Set the policy to block Web Bluetooth.
  PolicyMap policies;
  policies.Set(key::kDefaultWebBluetoothGuardSetting, POLICY_LEVEL_MANDATORY,
               POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(2), nullptr);
  UpdateProviderPolicy(policies);

  std::string rejection =
      content::EvalJs(
          web_contents,
          "navigator.bluetooth.requestDevice({filters: [{name: 'Hello'}]})"
          "  .then(() => 'Success',"
          "        reason => reason.name + ': ' + reason.message"
          "  );")
          .ExtractString();
  EXPECT_THAT(rejection, testing::MatchesRegex("NotFoundError: .*policy.*"));
}

IN_PROC_BROWSER_TEST_F(PolicyTest, WebUsbDefault) {
  const auto kTestOrigin = url::Origin::Create(GURL("https://foo.com:443"));

  // Expect the default permission value to be 'ask'.
  auto* context =
      UsbChooserContextFactory::GetForProfile(browser()->GetProfile());
  EXPECT_TRUE(context->CanRequestObjectPermission(kTestOrigin));

  // Update policy to change the default permission value to 'block'.
  PolicyMap policies;
  SetPolicy(&policies, key::kDefaultWebUsbGuardSetting, base::Value(2));
  UpdateProviderPolicy(policies);
  EXPECT_FALSE(context->CanRequestObjectPermission(kTestOrigin));

  // Update policy to change the default permission value to 'ask'.
  SetPolicy(&policies, key::kDefaultWebUsbGuardSetting, base::Value(3));
  UpdateProviderPolicy(policies);
  EXPECT_TRUE(context->CanRequestObjectPermission(kTestOrigin));
}

IN_PROC_BROWSER_TEST_F(PolicyTest, WebUsbAllowDevicesForUrls) {
  const auto kTestOrigin = url::Origin::Create(GURL("https://foo.com:443"));
  scoped_refptr<device::FakeUsbDeviceInfo> device =
      base::MakeRefCounted<device::FakeUsbDeviceInfo>(0, 0, "Google", "Gizmo",
                                                      "123ABC");
  const auto& device_info = device->GetDeviceInfo();

  // Expect the default permission value to be empty.
  auto* context =
      UsbChooserContextFactory::GetForProfile(browser()->GetProfile());
  EXPECT_FALSE(context->HasDevicePermission(kTestOrigin, device_info));

  // Update policy to add an entry to the permission value to allow
  // |kTestOrigin| to access the device described by |device_info|.
  PolicyMap policies;

  base::DictValue device_value;
  device_value.Set("vendor_id", 0);
  device_value.Set("product_id", 0);

  base::ListValue devices_value;
  devices_value.Append(std::move(device_value));

  base::ListValue urls_value;
  urls_value.Append(base::Value("https://foo.com"));

  base::DictValue entry;
  entry.Set("devices", std::move(devices_value));
  entry.Set("urls", std::move(urls_value));

  base::ListValue policy_value;
  policy_value.Append(std::move(entry));

  SetPolicy(&policies, key::kWebUsbAllowDevicesForUrls,
            base::Value(std::move(policy_value)));
  UpdateProviderPolicy(policies);

  EXPECT_TRUE(context->HasDevicePermission(kTestOrigin, device_info));

  // Remove the policy to ensure that it can be dynamically updated.
  SetPolicy(&policies, key::kWebUsbAllowDevicesForUrls,
            base::Value(base::Value::Type::LIST));
  UpdateProviderPolicy(policies);

  EXPECT_FALSE(context->HasDevicePermission(kTestOrigin, device_info));
}

class ScrollToTextFragmentPolicyTest
    : public PolicyTest,
      public ::testing::WithParamInterface<bool> {
 protected:
  void CreatedBrowserMainParts(
      content::BrowserMainParts* browser_main_parts) override {
    // Set policies before the browser starts up.
    PolicyMap policies;
    policies.Set(key::kScrollToTextFragmentEnabled, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                 base::Value(IsScrollToTextFragmentEnabled()), nullptr);
    UpdateProviderPolicy(policies);
    PolicyTest::CreatedBrowserMainParts(browser_main_parts);
  }

  bool IsScrollToTextFragmentEnabled() { return GetParam(); }
};

IN_PROC_BROWSER_TEST_P(ScrollToTextFragmentPolicyTest, RunPolicyTest) {
  ASSERT_TRUE(embedded_test_server()->Start());
  GURL target_text_url(embedded_test_server()->GetURL(
      "/scroll/scrollable_page_with_content.html#:~:text=text"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), target_text_url));
  content::WebContents* contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_TRUE(content::WaitForLoadStop(contents));
  ASSERT_TRUE(
      content::WaitForRenderFrameReady(contents->GetPrimaryMainFrame()));

  content::RenderFrameSubmissionObserver frame_observer(contents);
  if (IsScrollToTextFragmentEnabled()) {
    frame_observer.WaitForScrollOffsetAtTop(false);
  } else {
    // Force a frame - if it were going to happen, the scroll would complete
    // before this forced frame makes its way through the pipeline.
    content::RunUntilInputProcessed(
        contents->GetPrimaryMainFrame()->GetView()->GetRenderWidgetHost());
  }
  EXPECT_EQ(IsScrollToTextFragmentEnabled(),
            !frame_observer.LastRenderFrameMetadata().is_scroll_offset_at_top);
}

INSTANTIATE_TEST_SUITE_P(All,
                         ScrollToTextFragmentPolicyTest,
                         ::testing::Bool());

class SensorsPolicyTest : public PolicyTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    // Sensors API is behind Experimental Web Platform Features flag.
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
    PolicyTest::SetUpCommandLine(command_line);
  }

  void VerifyPermission(const char* url,
                        blink::mojom::PermissionStatus status) {
    content::PermissionController* permission_controller =
        browser()->GetProfile()->GetPermissionController();
    EXPECT_EQ(permission_controller
                  ->GetPermissionResultForOriginWithoutContext(
                      content::PermissionDescriptorUtil::
                          CreatePermissionDescriptorForPermissionType(
                              blink::PermissionType::SENSORS),
                      url::Origin::Create(GURL(url)))
                  .status,
              status);
  }

  void AllowUrl(const char* url) {
    base::ListValue policy_value;
    policy_value.Append(url);
    SetPolicy(&policies_, key::kSensorsAllowedForUrls,
              base::Value(std::move(policy_value)));
    UpdateProviderPolicy(policies_);
  }

  void BlockUrl(const char* url) {
    base::ListValue policy_value;
    policy_value.Append(url);
    SetPolicy(&policies_, key::kSensorsBlockedForUrls,
              base::Value(std::move(policy_value)));
    UpdateProviderPolicy(policies_);
  }

  void ClearLists() {
    base::ListValue policy_value_allow;
    base::ListValue policy_value_block;
    SetPolicy(&policies_, key::kSensorsAllowedForUrls,
              base::Value(std::move(policy_value_allow)));
    SetPolicy(&policies_, key::kSensorsBlockedForUrls,
              base::Value(std::move(policy_value_block)));
    UpdateProviderPolicy(policies_);
  }

  void SetDefault(int default_value) {
    SetPolicy(&policies_, key::kDefaultSensorsSetting,
              base::Value(default_value));
    UpdateProviderPolicy(policies_);
  }

 private:
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(SensorsPolicyTest, BlockSensorApi) {
  // Navigate to a secure context.
  embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("localhost", "/simple_page.html")));
  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_THAT(
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().Serialize(),
      testing::StartsWith("http://localhost:"));

  // Set the policy to block Sensors.
  SetDefault(kBlockAll);

  std::string rejection =
      content::EvalJs(
          web_contents,
          "const sensor = new AmbientLightSensor();"
          "new Promise(resolve => {"
          "  sensor.onreading = () => { resolve('Success'); };"
          "  sensor.onerror = (event) => {"
          "    resolve(event.error.name + ': ' +  event.error.message);"
          "  };"
          "  sensor.start();"
          "});")
          .ExtractString();
  EXPECT_THAT(rejection,
              testing::MatchesRegex("NotAllowedError: .*Permissions.*"));
}

IN_PROC_BROWSER_TEST_F(SensorsPolicyTest, DynamicRefresh) {
  constexpr char kFooUrl[] = "https://foo.sensor";
  constexpr char kBarUrl[] = "https://bar.sensor";
  constexpr int kAllowAll = 1;

  // Set the default explicitly, as the initial default depends on features
  // (e.g. `kSensorsAskByDefault` makes it "ask").
  SetDefault(kAllowAll);
  BlockUrl(kFooUrl);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::DENIED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::GRANTED);

  BlockUrl(kBarUrl);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::GRANTED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::DENIED);

  SetDefault(kBlockAll);
  ClearLists();
  AllowUrl(kFooUrl);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::GRANTED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::DENIED);

  AllowUrl(kBarUrl);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::DENIED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::GRANTED);

  SetDefault(kAllowAll);
  ClearLists();
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::GRANTED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::GRANTED);
}

class SensorsAskByDefaultPolicyTest : public SensorsPolicyTest {
 public:
  SensorsAskByDefaultPolicyTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kSensorsAllowAskBlockPermissionModel,
                              features::kSensorsAskByDefault},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Verifies that "ask" is the default when no default policy is set, and that
// the allow/block lists and the default policy still take precedence.
IN_PROC_BROWSER_TEST_F(SensorsAskByDefaultPolicyTest, DynamicRefresh) {
  constexpr char kFooUrl[] = "https://foo.sensor";
  constexpr char kBarUrl[] = "https://bar.sensor";
  constexpr int kAllowAll = 1;

  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::ASK);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::ASK);

  BlockUrl(kFooUrl);
  AllowUrl(kBarUrl);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::DENIED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::GRANTED);

  ClearLists();
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::ASK);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::ASK);

  SetDefault(kAllowAll);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::GRANTED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::GRANTED);

  SetDefault(kBlockAll);
  VerifyPermission(kFooUrl, blink::mojom::PermissionStatus::DENIED);
  VerifyPermission(kBarUrl, blink::mojom::PermissionStatus::DENIED);
}

#if BUILDFLAG(IS_CHROMEOS)
class WebPrintingPolicyTest : public PolicyTest {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    feature_list_.InitAndEnableFeature(blink::features::kWebPrinting);
    PolicyTest::SetUpCommandLine(command_line);
  }

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestingUrl()));
  }

 protected:
  static constexpr int32_t kBlockSetting = 2;
  static constexpr int32_t kAskSetting = 3;

  GURL GetTestingUrl() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  ContentSetting GetWebPrintingDefaultContentSetting() {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetDefaultContentSetting(ContentSettingsType::WEB_PRINTING,
                                   /*provider_id=*/nullptr);
  }

  ContentSetting GetWebPrintingContentSetting(const GURL& url) {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url,
                            ContentSettingsType::WEB_PRINTING);
  }

  void SetDefaultWebPrintingSetting(int32_t setting) {
    PolicyMap policies;
    SetPolicy(&policies, key::kDefaultWebPrintingSetting, base::Value(setting));
    UpdateProviderPolicy(policies);
  }

  void SetWebPrintingAllowedFor(const GURL& url) {
    PolicyMap policies;
    SetPolicy(&policies, key::kWebPrintingAllowedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies);
  }

  void SetWebPrintingBlockedFor(const GURL& url) {
    PolicyMap policies;
    SetPolicy(&policies, key::kWebPrintingBlockedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(WebPrintingPolicyTest, DefaultWebPrintingSetting) {
  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingContentSetting(GetTestingUrl()));

  SetDefaultWebPrintingSetting(kBlockSetting);

  EXPECT_EQ(CONTENT_SETTING_BLOCK, GetWebPrintingDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetWebPrintingContentSetting(GetTestingUrl()));

  SetDefaultWebPrintingSetting(kAskSetting);

  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(WebPrintingPolicyTest, WebPrintingAllowedForUrls) {
  SetWebPrintingAllowedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetWebPrintingContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(WebPrintingPolicyTest, WebPrintingBlockedForUrls) {
  SetWebPrintingBlockedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_ASK, GetWebPrintingDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetWebPrintingContentSetting(GetTestingUrl()));
}
#endif

class LocalNetworkAccessPolicyTest : public PolicyTest {
 public:
  ContentSetting GetLocalNetworkAccessDefaultContentSetting(
      ContentSettingsType type) {
    CHECK(type == ContentSettingsType::LOCAL_NETWORK ||
          type == ContentSettingsType::LOOPBACK_NETWORK);
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetDefaultContentSetting(type, /*provider_id=*/nullptr);
  }

  ContentSetting GetLNAContentSetting(ContentSettingsType type,
                                      const GURL& url) {
    CHECK(type == ContentSettingsType::LOCAL_NETWORK ||
          type == ContentSettingsType::LOOPBACK_NETWORK);
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url, type);
  }

  bool CheckAllLNAContentSettingsAre(ContentSetting content_setting,
                                     const GURL& url) {
    bool result = true;
    result &= content_setting ==
              GetLNAContentSetting(ContentSettingsType::LOCAL_NETWORK, url);
    result &= content_setting ==
              GetLNAContentSetting(ContentSettingsType::LOOPBACK_NETWORK, url);
    return result;
  }
};

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, Default) {
  // By default, we should be asking the user
  EXPECT_EQ(CONTENT_SETTING_ASK, GetLocalNetworkAccessDefaultContentSetting(
                                     ContentSettingsType::LOCAL_NETWORK));
  EXPECT_EQ(CONTENT_SETTING_ASK, GetLocalNetworkAccessDefaultContentSetting(
                                     ContentSettingsType::LOOPBACK_NETWORK));

  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("http://bleep.com")));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, AllowByURL) {
  PolicyMap policies;
  base::ListValue allowlist;
  allowlist.Append(base::Value("http://bleep.com"));
  allowlist.Append(base::Value("http://woohoo.com:1234"));
  allowlist.Append(base::Value("http://[*.]meep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessAllowedForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  // Domain is not the in allowlist.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("http://default.com")));

  // Path does not matter, only the origin.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ALLOW,
                                            GURL("http://bleep.com/heyo")));

  // Scheme matters: https is not http.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("https://bleep.com")));

  // Subdomains not allowed for bleep.com
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("http://fez.bleep.com")));

  // Subdomains are allowed for meep.com
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ALLOW,
                                            GURL("http://fez.meep.com")));

  // Port is checked too.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ALLOW, GURL("http://woohoo.com:1234/index.html")));

  // The wrong port does not match (default is 80).
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ASK, GURL("http://woohoo.com/index.html")));

  // Opaque origins never match the allowlist.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ASK, url::Origin::Create(GURL("http://bleep.com"))
                               .DeriveNewOpaqueOrigin()
                               .GetURL()));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, AllowEverythingByURL) {
  PolicyMap policies;
  base::ListValue allowlist;
  allowlist.Append(base::Value("*"));
  SetPolicy(&policies, key::kLocalNetworkAccessAllowedForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  // Everything is allowed!
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ALLOW,
                                            GURL("https://default.com")));

  // Even opaque origins!
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ALLOW, url::Origin::Create(GURL("http://bleep.com"))
                                 .DeriveNewOpaqueOrigin()
                                 .GetURL()));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, BlockByURL) {
  PolicyMap policies;
  base::ListValue blocklist;
  blocklist.Append(base::Value("http://bleep.com"));
  blocklist.Append(base::Value("http://woohoo.com:1234"));
  blocklist.Append(base::Value("http://[*.]meep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessBlockedForUrls,
            base::Value(std::move(blocklist)));
  UpdateProviderPolicy(policies);

  // Domain is not the in allowlist.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("http://default.com")));

  // Path does not matter, only the origin.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_BLOCK,
                                            GURL("http://bleep.com/heyo")));

  // Scheme matters: https is not http.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("https://bleep.com")));

  // Subdomains not allowed for bleep.com
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("http://fez.bleep.com")));

  // Subdomains are allowed for meep.com
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_BLOCK,
                                            GURL("http://fez.meep.com")));

  // Port is checked too.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_BLOCK, GURL("http://woohoo.com:1234/index.html")));

  // The wrong port does not match (default is 80).
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ASK, GURL("http://woohoo.com/index.html")));

  // Opaque origins never match the blocklist.
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ASK, url::Origin::Create(GURL("http://bleep.com"))
                               .DeriveNewOpaqueOrigin()
                               .GetURL()));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, BlockEverythingByUrl) {
  PolicyMap policies;
  base::ListValue allowlist;
  allowlist.Append(base::Value("*"));
  SetPolicy(&policies, key::kLocalNetworkAccessBlockedForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  // Everything is blocked!
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_BLOCK,
                                            GURL("https://default.com")));

  // Even opaque origins!
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_BLOCK, url::Origin::Create(GURL("http://bleep.com"))
                                 .DeriveNewOpaqueOrigin()
                                 .GetURL()));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, BlockOverridesAllow) {
  PolicyMap policies;
  base::ListValue blocklist;
  blocklist.Append(base::Value("http://bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessBlockedForUrls,
            base::Value(std::move(blocklist)));
  base::ListValue allowlist;
  allowlist.Append(base::Value("http://bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessAllowedForUrls,
            base::Value(std::move(allowlist)));

  base::ListValue local_blocklist;
  local_blocklist.Append(base::Value("http://local.bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkBlockedForUrls,
            base::Value(std::move(local_blocklist)));
  base::ListValue local_allowlist;
  local_allowlist.Append(base::Value("http://local.bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAllowedForUrls,
            base::Value(std::move(local_allowlist)));

  base::ListValue loopback_blocklist;
  loopback_blocklist.Append(base::Value("http://loopback.bleep.com"));
  SetPolicy(&policies, key::kLoopbackNetworkBlockedForUrls,
            base::Value(std::move(loopback_blocklist)));
  base::ListValue loopback_allowlist;
  loopback_allowlist.Append(base::Value("http://loopback.bleep.com"));
  SetPolicy(&policies, key::kLoopbackNetworkAllowedForUrls,
            base::Value(std::move(loopback_allowlist)));

  UpdateProviderPolicy(policies);

  // http://bleep.com is blocked for all
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_BLOCK,
                                            GURL("http://bleep.com")));

  // http://local.bleep.com is blocked for only LOCAL_NETWORK
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetLNAContentSetting(ContentSettingsType::LOCAL_NETWORK,
                                 GURL("http://local.bleep.com")));
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetLNAContentSetting(ContentSettingsType::LOOPBACK_NETWORK,
                                 GURL("http://local.bleep.com")));

  // http://loopback.bleep.com is blocked for only LOOPBACK_NETWORK
  EXPECT_EQ(CONTENT_SETTING_ASK,
            GetLNAContentSetting(ContentSettingsType::LOCAL_NETWORK,
                                 GURL("http://loopback.bleep.com")));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetLNAContentSetting(ContentSettingsType::LOOPBACK_NETWORK,
                                 GURL("http://loopback.bleep.com")));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, MixBlockAndAllowPolicies) {
  PolicyMap policies;
  base::ListValue blocklist;
  blocklist.Append(base::Value("http://bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessBlockedForUrls,
            base::Value(std::move(blocklist)));
  base::ListValue allowlist;
  allowlist.Append(base::Value("http://[*.]bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessAllowedForUrls,
            base::Value(std::move(allowlist)));
  UpdateProviderPolicy(policies);

  // http://bleep.com is blocked
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_BLOCK,
                                            GURL("http://bleep.com")));

  // http://reallysafe.bleep.com is allowed
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(
      CONTENT_SETTING_ALLOW, GURL("http://reallysafe.bleep.com")));

  // https://bleep.com isn't on either list
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("https://bleep.com")));
}

IN_PROC_BROWSER_TEST_F(LocalNetworkAccessPolicyTest, SpecificPoliciesOverride) {
  PolicyMap policies;
  base::ListValue blocklist;
  blocklist.Append(base::Value("http://[*.]bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAccessBlockedForUrls,
            base::Value(std::move(blocklist)));
  base::ListValue local_allowlist;
  local_allowlist.Append(base::Value("http://[*.]bleep.com"));
  SetPolicy(&policies, key::kLocalNetworkAllowedForUrls,
            base::Value(std::move(local_allowlist)));
  UpdateProviderPolicy(policies);

  // http://bleep.com is allowed, but only for LOCAL_NETWORK
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetLNAContentSetting(ContentSettingsType::LOCAL_NETWORK,
                                 GURL("http://localonly.bleep.com")));
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetLNAContentSetting(ContentSettingsType::LOOPBACK_NETWORK,
                                 GURL("http://localonly.bleep.com")));

  // https://bleep.com isn't on either list
  EXPECT_TRUE(CheckAllLNAContentSettingsAre(CONTENT_SETTING_ASK,
                                            GURL("https://bleep.com")));
}

#if !BUILDFLAG(IS_ANDROID)
class DirectSocketsPolicyTest : public PolicyTest {
 public:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestingUrl()));
  }

 protected:
  GURL GetTestingUrl() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  ContentSetting GetDirectSocketsDefaultContentSetting() {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetDefaultContentSetting(ContentSettingsType::DIRECT_SOCKETS,
                                   /*provider_id=*/nullptr);
  }

  ContentSetting GetDirectSocketsContentSetting(const GURL& url) {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url,
                            ContentSettingsType::DIRECT_SOCKETS);
  }

  void SetDefaultDirectSocketsSettingToBlocked() {
    SetPolicy(&policies_, key::kDefaultDirectSocketsSetting,
              base::Value(kBlockSetting));
    UpdateProviderPolicy(policies_);
  }

  void SetDirectSocketsAllowedFor(const GURL& url) {
    SetPolicy(&policies_, key::kDirectSocketsAllowedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies_);
  }

  void SetDirectSocketsBlockedFor(const GURL& url) {
    SetPolicy(&policies_, key::kDirectSocketsBlockedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies_);
  }

 private:
  static constexpr int32_t kBlockSetting = 2;
  base::test::ScopedFeatureList feature_list_;
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(DirectSocketsPolicyTest, DefaultDirectSocketsSetting) {
  EXPECT_EQ(CONTENT_SETTING_ALLOW, GetDirectSocketsDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetDirectSocketsContentSetting(GetTestingUrl()));

  SetDefaultDirectSocketsSettingToBlocked();

  EXPECT_EQ(CONTENT_SETTING_BLOCK, GetDirectSocketsDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetDirectSocketsContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(DirectSocketsPolicyTest, DirectSocketsAllowedForUrls) {
  SetDefaultDirectSocketsSettingToBlocked();
  SetDirectSocketsAllowedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_BLOCK, GetDirectSocketsDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetDirectSocketsContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(DirectSocketsPolicyTest, DirectSocketsBlockedForUrls) {
  SetDirectSocketsBlockedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_ALLOW, GetDirectSocketsDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetDirectSocketsContentSetting(GetTestingUrl()));
}
#endif

#if !BUILDFLAG(IS_ANDROID)
class ControlledFramePolicyTest : public PolicyTest {
 public:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestingUrl()));
  }

 protected:
  GURL GetTestingUrl() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  ContentSetting GetControlledFrameDefaultContentSetting() {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetDefaultContentSetting(ContentSettingsType::CONTROLLED_FRAME,
                                   /*provider_id=*/nullptr);
  }

  ContentSetting GetControlledFrameContentSetting(const GURL& url) {
    return HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
        ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url,
                            ContentSettingsType::CONTROLLED_FRAME);
  }

  void SetDefaultControlledFrameSettingToBlocked() {
    SetPolicy(&policies_, key::kDefaultControlledFrameSetting,
              base::Value(kBlockSetting));
    UpdateProviderPolicy(policies_);
  }

  void SetControlledFrameAllowedFor(const GURL& url) {
    SetPolicy(&policies_, key::kControlledFrameAllowedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies_);
  }

  void SetControlledFrameBlockedFor(const GURL& url) {
    SetPolicy(&policies_, key::kControlledFrameBlockedForUrls,
              base::Value(base::ListValue().Append(url.spec())));
    UpdateProviderPolicy(policies_);
  }

 private:
  static constexpr int32_t kBlockSetting = 2;
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(ControlledFramePolicyTest,
                       ControlledFrameSocketsSetting) {
  EXPECT_EQ(CONTENT_SETTING_ALLOW, GetControlledFrameDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetControlledFrameContentSetting(GetTestingUrl()));

  SetDefaultControlledFrameSettingToBlocked();

  EXPECT_EQ(CONTENT_SETTING_BLOCK, GetControlledFrameDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetControlledFrameContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(ControlledFramePolicyTest,
                       ControlledFrameAllowedForUrls) {
  SetDefaultControlledFrameSettingToBlocked();
  SetControlledFrameAllowedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_BLOCK, GetControlledFrameDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_ALLOW,
            GetControlledFrameContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(ControlledFramePolicyTest,
                       ControlledFrameBlockedForUrls) {
  SetControlledFrameBlockedFor(GetTestingUrl());

  EXPECT_EQ(CONTENT_SETTING_ALLOW, GetControlledFrameDefaultContentSetting());
  EXPECT_EQ(CONTENT_SETTING_BLOCK,
            GetControlledFrameContentSetting(GetTestingUrl()));
}
#endif

#if BUILDFLAG(ENABLE_SMART_CARD)
class SmartCardConnectPolicyTest : public PolicyTest {
 public:
  SmartCardConnectPolicyTest() {
    feature_list_.InitAndEnableFeature(blink::features::kSmartCard);
  }

  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestingUrl()));
  }

 protected:
  GURL GetTestingUrl() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  std::pair<ContentSetting, content_settings::SettingSource>
  GetSmartCardConnectContentSetting(const GURL& url) {
    content_settings::SettingInfo settings_info;
    auto content_setting =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
            ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url,
                                ContentSettingsType::SMART_CARD_GUARD,
                                &settings_info);
    return std::make_pair(content_setting, settings_info.source);
  }

  void SetSmartCardConnectAllowedFor(std::string_view url) {
    SetPolicy(&policies_, key::kSmartCardConnectAllowedForUrls,
              base::Value(base::ListValue().Append(url)));
    UpdateProviderPolicy(policies_);
  }

  void SetSmartCardConnectBlockedFor(std::string_view url) {
    SetPolicy(&policies_, key::kSmartCardConnectBlockedForUrls,
              base::Value(base::ListValue().Append(url)));
    UpdateProviderPolicy(policies_);
  }

  void SetSmartCardConnectBlockedByDefault() {
    SetPolicy(&policies_, key::kDefaultSmartCardConnectSetting,
              base::Value(CONTENT_SETTING_BLOCK));
    UpdateProviderPolicy(policies_);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(SmartCardConnectPolicyTest,
                       SmartCardConnectAllowedForUrls) {
  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  SetSmartCardConnectAllowedFor(GetTestingUrl().spec());

  EXPECT_EQ(std::make_pair(CONTENT_SETTING_ALLOW,
                           content_settings::SettingSource::kPolicy),
            GetSmartCardConnectContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(SmartCardConnectPolicyTest,
                       SmartCardConnectBlockedForUrls) {
  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  SetSmartCardConnectBlockedFor(GetTestingUrl().spec());

  EXPECT_EQ(std::make_pair(CONTENT_SETTING_BLOCK,
                           content_settings::SettingSource::kPolicy),
            GetSmartCardConnectContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(SmartCardConnectPolicyTest,
                       SmartCardConnectBlockedByDefault) {
  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  SetSmartCardConnectBlockedByDefault();

  ASSERT_EQ(std::make_pair(CONTENT_SETTING_BLOCK,
                           content_settings::SettingSource::kPolicy),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  // Allow should override block
  SetSmartCardConnectAllowedFor(GetTestingUrl().spec());

  EXPECT_EQ(std::make_pair(CONTENT_SETTING_ALLOW,
                           content_settings::SettingSource::kPolicy),
            GetSmartCardConnectContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(SmartCardConnectPolicyTest,
                       SmartCardConnectCannotBeAllowedForWildcard) {
  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  SetSmartCardConnectAllowedFor("*");

  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));
}

IN_PROC_BROWSER_TEST_F(SmartCardConnectPolicyTest,
                       SmartCardConnectCannotBeBlockedForWildcard) {
  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));

  SetSmartCardConnectBlockedFor("*");

  ASSERT_EQ(std::make_pair(CONTENT_SETTING_ASK,
                           content_settings::SettingSource::kUser),
            GetSmartCardConnectContentSetting(GetTestingUrl()));
}
#endif  // BUILDFLAG(ENABLE_SMART_CARD)

#if BUILDFLAG(IS_CHROMEOS)
class DeviceAttributesPolicyTest : public PolicyTest {
 public:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GetTestingUrl()));
  }

 protected:
  GURL GetTestingUrl() const {
    return embedded_test_server()->GetURL("/empty.html");
  }

  std::pair<ContentSetting, content_settings::SettingSource>
  GetDeviceAttributesContentSetting(const GURL& url) {
    content_settings::SettingInfo settings_info;
    auto content_setting =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
            ->GetContentSetting(/*primary_url=*/url, /*secondary_url=*/url,
                                ContentSettingsType::DEVICE_ATTRIBUTES,
                                &settings_info);
    return std::make_pair(content_setting, settings_info.source);
  }

  void SetDefaultDeviceAttributesSettingToAllowed() {
    SetPolicy(&policies_, key::kDefaultDeviceAttributesSetting,
              base::Value(kAllowSetting));
    UpdateProviderPolicy(policies_);
  }

  void SetDefaultDeviceAttributesSettingToBlocked() {
    SetPolicy(&policies_, key::kDefaultDeviceAttributesSetting,
              base::Value(kBlockSetting));
    UpdateProviderPolicy(policies_);
  }

  void SetDeviceAttributesAllowedFor(std::string_view url) {
    SetPolicy(&policies_, key::kDeviceAttributesAllowedForOrigins,
              base::Value(base::ListValue().Append(url)));
    UpdateProviderPolicy(policies_);
  }

  void SetDeviceAttributesBlockedFor(std::string_view url) {
    SetPolicy(&policies_, key::kDeviceAttributesBlockedForOrigins,
              base::Value(base::ListValue().Append(url)));
    UpdateProviderPolicy(policies_);
  }

  void CheckDeviceAttributesContentSetting(
      std::pair<ContentSetting, content_settings::SettingSource> expected_value,
      GURL expected_source) {
    EXPECT_EQ(expected_value,
              GetDeviceAttributesContentSetting(expected_source));
  }

 private:
  static constexpr int32_t kAllowSetting = 1;
  static constexpr int32_t kBlockSetting = 2;
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesAllowedForOrigins) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDeviceAttributesAllowedFor(GetTestingUrl().spec());

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kPolicy},
      GetTestingUrl());
}

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesBlockedForOrigins) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDeviceAttributesBlockedFor(GetTestingUrl().spec());

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_BLOCK, content_settings::SettingSource::kPolicy},
      GetTestingUrl());
}

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesBlockedByDefault) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDefaultDeviceAttributesSettingToBlocked();

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_BLOCK, content_settings::SettingSource::kPolicy},
      GetTestingUrl());

  // Allow should override block
  SetDeviceAttributesAllowedFor(GetTestingUrl().spec());

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kPolicy},
      GetTestingUrl());
}

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesAllowedByDefault) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDefaultDeviceAttributesSettingToAllowed();

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kPolicy},
      GetTestingUrl());

  // Block should override allow
  SetDeviceAttributesBlockedFor(GetTestingUrl().spec());

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_BLOCK, content_settings::SettingSource::kPolicy},
      GetTestingUrl());
}

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesCannotBeAllowedForWildcard) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDeviceAttributesAllowedFor("*");

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());
}

IN_PROC_BROWSER_TEST_F(DeviceAttributesPolicyTest,
                       DeviceAttributesCannotBeBlockedForWildcard) {
  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());

  SetDeviceAttributesBlockedFor("*");

  CheckDeviceAttributesContentSetting(
      {CONTENT_SETTING_ALLOW, content_settings::SettingSource::kUser},
      GetTestingUrl());
}

#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
class IdleDetectionPolicyTest : public PolicyTest {
 public:
  void VerifyPermission(const char* url, ContentSetting status) {
    content_settings::SettingInfo settings_info;
    auto content_setting =
        HostContentSettingsMapFactory::GetForProfile(browser()->GetProfile())
            ->GetContentSetting(
                /*primary_url=*/GURL(url), /*secondary_url=*/GURL(url),
                ContentSettingsType::IDLE_DETECTION, &settings_info);
    EXPECT_EQ(content_setting, status);
  }

  void AllowUrl(const char* url) {
    base::ListValue policy_value;
    policy_value.Append(url);
    SetPolicy(&policies_, key::kIdleDetectionAllowedForUrls,
              base::Value(std::move(policy_value)));
    UpdateProviderPolicy(policies_);
  }

  void BlockUrl(const char* url) {
    base::ListValue policy_value;
    policy_value.Append(url);
    SetPolicy(&policies_, key::kIdleDetectionBlockedForUrls,
              base::Value(std::move(policy_value)));
    UpdateProviderPolicy(policies_);
  }

  void ClearLists() {
    base::ListValue policy_value_allow;
    base::ListValue policy_value_block;
    SetPolicy(&policies_, key::kIdleDetectionAllowedForUrls,
              base::Value(std::move(policy_value_allow)));
    SetPolicy(&policies_, key::kIdleDetectionBlockedForUrls,
              base::Value(std::move(policy_value_block)));
    UpdateProviderPolicy(policies_);
  }

  void SetDefault(int default_value) {
    SetPolicy(&policies_, key::kDefaultIdleDetectionSetting,
              base::Value(default_value));
    UpdateProviderPolicy(policies_);
  }

 private:
  PolicyMap policies_;
};

IN_PROC_BROWSER_TEST_F(IdleDetectionPolicyTest, BlockIdleDetectionApi) {
  // Navigate to a secure context.
  embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("localhost", "/simple_page.html")));
  content::WebContents* const web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  EXPECT_THAT(
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().Serialize(),
      testing::StartsWith("http://localhost:"));

  // Set the policy to block IdleDetection.
  SetDefault(kBlockAll);

  std::string rejection =
      content::EvalJs(web_contents,
                      "new Promise(async resolve => {"
                      "  const state = await navigator.permissions.query("
                      "      {name: 'idle-detection'});"
                      "  resolve(state.state);"
                      "});")
          .ExtractString();
  EXPECT_EQ(rejection, "denied");
}

IN_PROC_BROWSER_TEST_F(IdleDetectionPolicyTest, DynamicRefresh) {
  constexpr char kFooUrl[] = "https://foo.idle";
  constexpr char kBarUrl[] = "https://bar.idle";
  constexpr int kAllowAll = 1;

  BlockUrl(kFooUrl);
  VerifyPermission(kFooUrl, CONTENT_SETTING_BLOCK);
  VerifyPermission(kBarUrl, CONTENT_SETTING_ASK);

  BlockUrl(kBarUrl);
  VerifyPermission(kFooUrl, CONTENT_SETTING_ASK);
  VerifyPermission(kBarUrl, CONTENT_SETTING_BLOCK);

  SetDefault(kBlockAll);
  ClearLists();
  AllowUrl(kFooUrl);
  VerifyPermission(kFooUrl, CONTENT_SETTING_ALLOW);
  VerifyPermission(kBarUrl, CONTENT_SETTING_BLOCK);

  AllowUrl(kBarUrl);
  VerifyPermission(kFooUrl, CONTENT_SETTING_BLOCK);
  VerifyPermission(kBarUrl, CONTENT_SETTING_ALLOW);

  SetDefault(kAllowAll);
  ClearLists();
  VerifyPermission(kFooUrl, CONTENT_SETTING_ALLOW);
  VerifyPermission(kBarUrl, CONTENT_SETTING_ALLOW);
}
#endif

class OnCanDownloadDecidedObserver {
 public:
  OnCanDownloadDecidedObserver() = default;

  OnCanDownloadDecidedObserver(const OnCanDownloadDecidedObserver&) = delete;
  OnCanDownloadDecidedObserver& operator=(const OnCanDownloadDecidedObserver&) =
      delete;

  void WaitForNumberOfDecisions(size_t expected_num_of_decisions) {
    if (expected_num_of_decisions <= decisions_.size()) {
      return;
    }

    expected_num_of_decisions_ = expected_num_of_decisions;
    base::RunLoop run_loop;
    completion_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void OnCanDownloadDecided(bool allow) {
    decisions_.push_back(allow);
    if (decisions_.size() == expected_num_of_decisions_) {
      DCHECK(!completion_closure_.is_null());
      std::move(completion_closure_).Run();
    }
  }

  const std::vector<bool>& GetDecisions() const { return decisions_; }

 private:
  std::vector<bool> decisions_;
  size_t expected_num_of_decisions_ = 0;
  base::OnceClosure completion_closure_;
};

class AutomaticDownloadsPolicyTest : public PolicyTest {
 public:
  void SetUpOnMainThread() override {
    PolicyTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

 protected:
  void SetPolicy(int setting) {
    PolicyMap policies;
    policies.Set(key::kDefaultAutomaticDownloadsSetting, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD, base::Value(setting),
                 nullptr);
    UpdateProviderPolicy(policies);
  }

  void SetAllowedUrls(const base::ListValue& urls) {
    PolicyMap policies;
    policies.Set(key::kAutomaticDownloadsAllowedForUrls, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                 base::Value(urls.Clone()), nullptr);
    UpdateProviderPolicy(policies);
  }

  void SetBlockedUrls(const base::ListValue& urls) {
    PolicyMap policies;
    policies.Set(key::kAutomaticDownloadsBlockedForUrls, POLICY_LEVEL_MANDATORY,
                 POLICY_SCOPE_USER, POLICY_SOURCE_CLOUD,
                 base::Value(urls.Clone()), nullptr);
    UpdateProviderPolicy(policies);
  }

  // Navigates to a page that triggers 2 downloads.
  // Returns the vector of booleans indicating whether each download was
  // allowed.
  std::vector<bool> GetDownloadDecisions(size_t expected_downloads) {
    permissions::PermissionRequestManager* permission_request_manager =
        permissions::PermissionRequestManager::FromWebContents(
            browser()->tab_strip_model()->GetActiveWebContents());
    permission_request_manager->set_auto_response_for_test(
        permissions::PermissionRequestManager::DENY_ALL);

    content::DownloadManager* download_manager =
        browser()->GetProfile()->GetDownloadManager();
    std::unique_ptr<content::DownloadTestObserver> downloads_observer =
        std::make_unique<content::DownloadTestObserverTerminal>(
            download_manager, expected_downloads,
            content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);

    OnCanDownloadDecidedObserver can_download_observer;
    g_browser_process->download_request_limiter()
        ->SetOnCanDownloadDecidedCallbackForTesting(base::BindRepeating(
            &OnCanDownloadDecidedObserver::OnCanDownloadDecided,
            base::Unretained(&can_download_observer)));

    GURL url =
        embedded_test_server()->GetURL("/downloads/download-a_zip_file.html");

    ui_test_utils::NavigateToURLBlockUntilNavigationsComplete(browser(), url,
                                                              1);

    // This test page attempts 2 downloads.
    can_download_observer.WaitForNumberOfDecisions(2);

    // Waits for the allowed downloads to complete.
    downloads_observer->WaitForFinished();

    // Clear callback
    g_browser_process->download_request_limiter()
        ->SetOnCanDownloadDecidedCallbackForTesting(base::NullCallback());

    return can_download_observer.GetDecisions();
  }
};

IN_PROC_BROWSER_TEST_F(AutomaticDownloadsPolicyTest, DefaultSettingAsk) {
  // Not setting the policy should default to ASK, which means the popup is
  // pending and subsequent downloads are blocked while asking.
  std::vector<bool> expected_decisions{true, false};
  EXPECT_EQ(GetDownloadDecisions(1), expected_decisions);
}

IN_PROC_BROWSER_TEST_F(AutomaticDownloadsPolicyTest, DefaultSettingAllow) {
  SetPolicy(CONTENT_SETTING_ALLOW);
  // Setting the policy to ALLOW means all downloads succeed silently.
  std::vector<bool> expected_decisions{true, true};
  EXPECT_EQ(GetDownloadDecisions(2), expected_decisions);
}

IN_PROC_BROWSER_TEST_F(AutomaticDownloadsPolicyTest, DefaultSettingBlock) {
  SetPolicy(CONTENT_SETTING_BLOCK);
  // Setting the policy to BLOCK means the first download works (user gesture on
  // load isn't strictly required to block the first, but multiple downloads are
  // blocked).
  std::vector<bool> expected_decisions{true, false};
  EXPECT_EQ(GetDownloadDecisions(1), expected_decisions);
}

IN_PROC_BROWSER_TEST_F(AutomaticDownloadsPolicyTest, AllowedForUrls) {
  base::ListValue urls;
  urls.Append(base::Value(embedded_test_server()->base_url().spec()));
  SetAllowedUrls(urls);
  std::vector<bool> expected_decisions{true, true};
  EXPECT_EQ(GetDownloadDecisions(2), expected_decisions);
}

IN_PROC_BROWSER_TEST_F(AutomaticDownloadsPolicyTest, BlockedForUrls) {
  base::ListValue urls;
  urls.Append(base::Value(embedded_test_server()->base_url().spec()));
  SetBlockedUrls(urls);
  std::vector<bool> expected_decisions{true, false};
  EXPECT_EQ(GetDownloadDecisions(1), expected_decisions);
}

}  // namespace policy
