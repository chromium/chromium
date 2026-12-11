// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/thread_annotations.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/chrome_content_browser_client.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/controlled_frame/controlled_frame_media_permission_cache.h"
#include "chrome/browser/controlled_frame/controlled_frame_media_permission_cache_factory.h"
#include "chrome/browser/controlled_frame/controlled_frame_permission_request_test_base.h"
#include "chrome/browser/hid/chrome_hid_delegate.h"
#include "chrome/browser/hid/hid_chooser_context_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/hid/hid_chooser_controller.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/pref_names.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/download/public/common/download_item.h"
#include "components/guest_view/browser/guest_view_manager.h"
#include "components/permissions/mock_chooser_controller_view.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/test/mock_permission_prompt_factory.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_types.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/hid_chooser.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/content_client.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/download_test_observer.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/guest_view/web_view/web_view_permission_helper.h"
#include "extensions/browser/guest_view/web_view/web_view_permission_types.h"
#include "extensions/common/extension_features.h"
#include "media/base/media_switches.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/device/public/cpp/test/fake_hid_manager.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_overrides_test_utils.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/permissions_policy/permissions_policy_feature.mojom-forward.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/views/test/widget_test.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::Contains;
using testing::StartsWith;

namespace controlled_frame {

class ControlledFramePermissionRequestTest
    : public ControlledFramePermissionRequestTestBase,
      public testing::WithParamInterface<PermissionRequestTestParam> {};

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest, Camera) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      const constraints = { video: true };
      try {
        const stream = await navigator.mediaDevices.getUserMedia(constraints);

        if(stream.getVideoTracks().length > 0){
          return 'SUCCESS';
        }
        return 'FAIL: ' + stream.getVideoTracks().length + ' tracks';
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";
  test_case.permission_name = "media";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kCamera});
  test_case.content_settings_type.insert(
      {ContentSettingsType::MEDIASTREAM_CAMERA});

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest, Microphone) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      const constraints = { audio: true };
      try {
        const stream = await navigator.mediaDevices.getUserMedia(constraints);

        if(stream.getAudioTracks().length > 0){
          return 'SUCCESS';
        }
        return 'FAIL: ' + stream.getAudioTracks().length + ' tracks';
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";
  test_case.permission_name = "media";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kMicrophone});
  test_case.content_settings_type.insert(
      {ContentSettingsType::MEDIASTREAM_MIC});

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest, Geolocation) {
  device::ScopedGeolocationOverrider overrider(/*latitude=*/1, /*longitude=*/2);

  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      try {
        return await new Promise((resolve, reject) => {
          navigator.geolocation.getCurrentPosition(
            (position) => {
              resolve('SUCCESS');
            },
            (error) => {
              const errorMessage = 'FAIL: ' + error.code + error.message;
              resolve(errorMessage);
            }
          );
        });
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";
  test_case.permission_name = "geolocation";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kGeolocation});
  test_case.content_settings_type.insert({ContentSettingsType::GEOLOCATION});

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest,
                       RequestFileSystem) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      return new Promise((resolve) => {
        window.requestFileSystem = window.requestFileSystem ||
                                   window.webkitRequestFileSystem;

        if (!window.requestFileSystem) {
          resolve("FAILURE: This browser does not support requestFileSystem.");
          return;
        }

        const storageType = window.PERSISTENT;
        const requestedBytes = 1024 * 1024;

        window.requestFileSystem(storageType, requestedBytes,
          (fileSystem) => {
            resolve("SUCCESS");
          },
          (error) => {
            resolve("FAILURE: " + error.message);
          }
        );
      });
    })();
  )";
  test_case.permission_name = "filesystem";

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

class TestDownloadManagerObserver : public content::DownloadManager::Observer {
 public:
  void OnDownloadCreated(content::DownloadManager* manager,
                         download::DownloadItem* item) override {
    CHECK(item);
    downloads_.push_back(item->GetSuggestedFilename());
  }

  const std::vector<std::string>& Downloads() const { return downloads_; }

 private:
  std::vector<std::string> downloads_;
};

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest, Download) {
  const std::string download_script = R"(
    (function() {
      try {
          const link = document.createElement("a");
          link.download = $1;
          link.href = $1;
          link.click();
          return 'SUCCESS';
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";

  PermissionRequestTestCase test_case;
  test_case.test_script =
      content::JsReplace(download_script, "download_test.zip");
  test_case.permission_name = "download";

  PermissionRequestTestParam test_param = GetParam();

  content::DownloadTestObserverTerminal completion_observer(
      profile()->GetDownloadManager(), test_param.expected_success ? 2 : 1,
      content::DownloadTestObserver::ON_DANGEROUS_DOWNLOAD_FAIL);

  TestDownloadManagerObserver download_observer;
  profile()->GetDownloadManager()->AddObserver(&download_observer);

  VerifyEnabledPermission(
      test_case, test_param,
      base::BindLambdaForTesting(
          [](bool should_success) -> std::string { return "SUCCESS"; }));

  // If |completion_observer| is expecting 0 downloads, then it will not wait
  // for unexpected downloads. To avoid this, We execute another download in a
  // normal tab, so at least one download will be waited on.
  {
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();

    ASSERT_TRUE(content::NavigateToURL(
        web_contents, embedded_https_test_server().base_url()));

    ASSERT_THAT(content::EvalJs(web_contents->GetPrimaryMainFrame(),
                                content::JsReplace(download_script,
                                                   "download_baseline.txt"))
                    .ExtractString(),
                StartsWith("SUCCESS"));
  }

  completion_observer.WaitForFinished();

  EXPECT_EQ(download_observer.Downloads().size(),
            test_param.expected_success ? 2ul : 1ul);

  EXPECT_THAT(download_observer.Downloads(), Contains("download_baseline.txt"));
  if (download_observer.Downloads().size() == 2ul) {
    EXPECT_THAT(download_observer.Downloads(), Contains("download_test.zip"));
  }

  profile()->GetDownloadManager()->RemoveObserver(&download_observer);
}

// TODO(crbug.com/422421852): These tests require document focus,
// and waiting for focus is flaky on mac.
#if BUILDFLAG(IS_MAC) && defined(NDEBUG)
#define MAYBE_ClipboardReadWrite DISABLED_ClipboardReadWrite
#define MAYBE_ClipboardSanitizedWrite DISABLED_ClipboardSanitizedWrite
#else
#define MAYBE_ClipboardReadWrite ClipboardReadWrite
#define MAYBE_ClipboardSanitizedWrite ClipboardSanitizedWrite
#endif
IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest,
                       MAYBE_ClipboardReadWrite) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      try {
        return await new Promise((resolve, reject) => {
          if (!document.hasFocus()) {
            resolve('Document must have focus');
            return;
          }
          if (!navigator.userActivation.isActive) {
            resolve('User activation must be true');
            return;
          }
          navigator.clipboard.readText().then(
            (text) => {
              resolve('SUCCESS');
            },
            (error) => {
              const errorMessage = 'FAIL: ' + error.code + error.message;
              resolve(errorMessage);
            }
          );
        });
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";
  test_case.permission_name = "clipboardReadWrite";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kClipboardRead});
  test_case.content_settings_type.insert(
      {ContentSettingsType::CLIPBOARD_READ_WRITE});
  test_case.must_wait_for_document_focus = true;

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestTest,
                       MAYBE_ClipboardSanitizedWrite) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      try {
        return await new Promise((resolve, reject) => {
          if (!document.hasFocus()) {
            resolve('Document must have focus');
            return;
          }
          if (!navigator.userActivation.isActive) {
            resolve('User activation must be true');
            return;
          }
          navigator.clipboard.writeText('test text').then(
            () => {
              resolve('SUCCESS');
            },
            (error) => {
              const errorMessage = 'FAIL: ' + error.code + error.message;
              resolve(errorMessage);
            }
          );
        });
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";

  // Don't add ContentSettingType because
  // the embedder has hardcoded ContentSetting::CONTENT_SETTING_ALLOW.
  test_case.permission_name = "clipboardSanitizedWrite";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kClipboardWrite});
  test_case.must_wait_for_document_focus = true;

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFramePermissionRequestTest,
                         testing::ValuesIn(
                             GetDefaultPermissionRequestTestParams()),
                         [](const testing::TestParamInfo<
                             PermissionRequestTestParam>& info) {
                           return info.param.name;
                         });

class MockHidDelegate : public ChromeHidDelegate {
 public:
  // Simulates opening the HID device chooser dialog and selecting an item. The
  // chooser automatically selects the device under index 0.
  void OnWebViewHidPermissionRequestCompleted(
      base::WeakPtr<HidChooser> chooser,
      content::GlobalRenderFrameHostId embedder_rfh_id,
      std::vector<blink::mojom::HidDeviceFilterPtr> filters,
      std::vector<blink::mojom::HidDeviceFilterPtr> exclusion_filters,
      content::HidChooser::Callback callback,
      bool allow) override {
    if (!allow) {
      std::move(callback).Run(std::vector<device::mojom::HidDeviceInfoPtr>());
      return;
    }

    auto* render_frame_host = content::RenderFrameHost::FromID(embedder_rfh_id);
    ASSERT_TRUE(render_frame_host);

    chooser_controller_ = std::make_unique<HidChooserController>(
        render_frame_host, std::move(filters), std::move(exclusion_filters),
        std::move(callback));

    mock_chooser_view_ =
        std::make_unique<permissions::MockChooserControllerView>();
    chooser_controller_->set_view(mock_chooser_view_.get());

    EXPECT_CALL(*mock_chooser_view_.get(), OnOptionsInitialized)
        .WillOnce([this] { chooser_controller_->Select({0}); });
  }

 private:
  std::unique_ptr<permissions::MockChooserControllerView> mock_chooser_view_;
  std::unique_ptr<HidChooserController> chooser_controller_;
};

class TestContentBrowserClient : public ChromeContentBrowserClient {
 public:
  // ContentBrowserClient:
  content::HidDelegate* GetHidDelegate() override { return &delegate_; }

 private:
  MockHidDelegate delegate_;
};

class ControlledFramePermissionRequestWebHidTest
    : public ControlledFramePermissionRequestTest {
 public:
  void SetUpOnMainThread() override {
    ControlledFramePermissionRequestTest::SetUpOnMainThread();

    original_client_ = content::SetBrowserClientForTesting(&overriden_client_);

    mojo::PendingRemote<device::mojom::HidManager> pending_remote;
    hid_manager_.Bind(pending_remote.InitWithNewPipeAndPassReceiver());
    base::test::TestFuture<std::vector<device::mojom::HidDeviceInfoPtr>>
        devices_future;
    auto* chooser_context = HidChooserContextFactory::GetForProfile(profile());
    chooser_context->SetHidManagerForTesting(std::move(pending_remote),
                                             devices_future.GetCallback());
    ASSERT_TRUE(devices_future.Wait());

    hid_manager_.CreateAndAddDevice("1", 0, 0, "Test HID Device", "",
                                    device::mojom::HidBusType::kHIDBusTypeUSB);
  }

  ~ControlledFramePermissionRequestWebHidTest() override {
    content::SetBrowserClientForTesting(original_client_.get());
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kEnableWebHidInWebView};
  TestContentBrowserClient overriden_client_;
  raw_ptr<content::ContentBrowserClient> original_client_ = nullptr;
  device::FakeHidManager hid_manager_;
};

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestWebHidTest, WebHid) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function () {
      try {
        const device_filters = [{vendorId: 0}];
        const device = await navigator.hid.requestDevice({
          filters: device_filters});
        if (device.length > 0){
          return 'SUCCESS';
        }
        return 'FAIL: device length ' + device.length;
      } catch (error) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";
  test_case.permission_name = "hid";

  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kHid});
  // No embedder content settings for WebHid.

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

INSTANTIATE_TEST_SUITE_P(/*no prefix*/
                         ,
                         ControlledFramePermissionRequestWebHidTest,
                         testing::ValuesIn(
                             GetDefaultPermissionRequestTestParams()),
                         [](const testing::TestParamInfo<
                             PermissionRequestTestParam>& info) {
                           return info.param.name;
                         });

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestWebHidTest,
                       PolicyGrantDoesNotBypassEmbedderForGuest) {
  // 1. Install and open IWA, then create ControlledFrame.
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/std::nullopt, "/empty.html");
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  url::Origin guest_origin = controlled_frame->GetLastCommittedOrigin();

  // 2. Set up policy allowing the guest origin.
  // Note: vendor_id 0 and product_id 0 match the default device added in
  // ControlledFramePermissionRequestWebHidTest::SetUpOnMainThread.
  const char kPolicySetting[] = R"(
      [
        {
          "devices": [{ "vendor_id": 0, "product_id": 0 }],
          "urls": ["%s"]
        }
      ])";
  g_browser_process->local_state()->Set(
      prefs::kManagedWebHidAllowDevicesForUrls,
      base::test::ParseJson(base::StringPrintf(
          kPolicySetting, guest_origin.Serialize().c_str())));

  // 3. Guest calls getDevices() and should NOT see the device because it needs
  // embedder delegation.
  constexpr char kTestScript[] = R"(
    (async function() {
      try {
        const devices = await navigator.hid.getDevices();
        if (devices.length === 0) {
          return 'SUCCESS: NO_DEVICES';
        }
        return 'FAIL: Got ' + devices.length + ' devices';
      } catch (err) {
        return 'FAIL: ' + err.name + ': ' + err.message;
      }
    })();
  )";

  EXPECT_EQ("SUCCESS: NO_DEVICES",
            content::EvalJs(controlled_frame, kTestScript).ExtractString());
}

namespace {

constexpr std::string_view kPermissionAllowedHost = "permission-allowed.com";
constexpr std::string_view kChooserBubbleWidgetName =
    "ChooserBubbleUiViewDelegate";

// Reports content fullscreen so that the chooser dialog's
// ForSecurityDropFullscreen() call reaches the delegate, and runs
// `on_exit_fullscreen` when it does.
class ExitFullscreenInterceptingDelegate : public content::WebContentsDelegate {
 public:
  ExitFullscreenInterceptingDelegate(
      content::WebContentsDelegate* original_delegate,
      base::OnceClosure on_exit_fullscreen)
      : original_delegate_(original_delegate),
        on_exit_fullscreen_(std::move(on_exit_fullscreen)) {}

  void ExitFullscreenModeForTab(content::WebContents* web_contents) override {
    if (on_exit_fullscreen_) {
      std::move(on_exit_fullscreen_).Run();
    }
    if (original_delegate_) {
      original_delegate_->ExitFullscreenModeForTab(web_contents);
    }
  }

  content::FullscreenState GetFullscreenState(
      const content::WebContents* web_contents) const override {
    content::FullscreenState state;
    state.target_mode = content::FullscreenMode::kContent;
    return state;
  }

  content::WebContentsDelegate* original_delegate() const {
    return original_delegate_;
  }

 private:
  raw_ptr<content::WebContentsDelegate> original_delegate_;
  base::OnceClosure on_exit_fullscreen_;
};

}  // namespace

class ControlledFrameHidChooserTest
    : public ControlledFramePermissionRequestTestBase {
 public:
  void SetUpOnMainThread() override {
    ControlledFramePermissionRequestTestBase::SetUpOnMainThread();

    mojo::PendingRemote<device::mojom::HidManager> pending_remote;
    hid_manager_.Bind(pending_remote.InitWithNewPipeAndPassReceiver());
    base::RunLoop run_loop;
    HidChooserContextFactory::GetForProfile(profile())->SetHidManagerForTesting(
        std::move(pending_remote),
        base::BindLambdaForTesting(
            [&run_loop](std::vector<device::mojom::HidDeviceInfoPtr> devices) {
              run_loop.Quit();
            }));
    run_loop.Run();

    hid_manager_.CreateAndAddDevice("physical-device-id", /*vendor_id=*/0x6666,
                                    /*product_id=*/0x1234, "Test HID Device",
                                    /*serial_number=*/"",
                                    device::mojom::HidBusType::kHIDBusTypeUSB);
  }

 protected:
  // ChromeWebViewPermissionHelperDelegate::RequestHidPermission() denies the
  // request outright unless the Controlled Frame embedder's permissions policy
  // delegates kHid to the guest origin.
  std::pair<content::RenderFrameHost*, content::RenderFrameHost*>
  InstallIwaAndCreateControlledFrameWithHidPolicy() {
    web_app::ManifestBuilder manifest_builder;
    manifest_builder.AddPermissionsPolicy(
        network::mojom::PermissionsPolicyFeature::kHid,
        /*self=*/true,
        {embedded_https_test_server().GetOrigin(
            std::string(kPermissionAllowedHost))});
    return InstallAndOpenIwaThenCreateControlledFrame(
        /*controlled_frame_host_name=*/kPermissionAllowedHost,
        /*controlled_frame_src_relative_url=*/"/index.html", manifest_builder);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      extensions_features::kEnableWebHidInWebView};
  device::FakeHidManager hid_manager_;
};

// Regression test for b/555299641. Showing the chooser dialog drops
// fullscreen, which gives the embedder a chance to destroy the guest's
// HidChooser before chrome::ShowDeviceChooserDialog() returns. The orphaned
// dialog must still be dismissed.
IN_PROC_BROWSER_TEST_F(ControlledFrameHidChooserTest,
                       ChooserDialogClosedWhenChooserDestroyedWhileOpening) {
  auto [app_frame, controlled_frame] =
      InstallIwaAndCreateControlledFrameWithHidPolicy();
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  SetUpPermissionRequestEventListener(app_frame, "hid",
                                      /*allow_permission=*/true);

  // The test owns the chooser so that it can be destroyed without tearing down
  // the guest, isolating the ChromeHidDelegate path under test.
  std::unique_ptr<content::HidChooser> chooser;

  auto* embedder_contents =
      content::WebContents::FromRenderFrameHost(app_frame);
  ASSERT_TRUE(embedder_contents);
  ExitFullscreenInterceptingDelegate intercepting_delegate(
      embedder_contents->GetDelegate(),
      base::BindLambdaForTesting([&]() { chooser.reset(); }));
  embedder_contents->SetDelegate(&intercepting_delegate);
  base::ScopedClosureRunner restore_delegate(base::BindOnce(
      &content::WebContents::SetDelegate, base::Unretained(embedder_contents),
      intercepting_delegate.original_delegate()));

  bool chooser_dialog_closing = false;
  views::AnyWidgetObserver widget_observer(views::test::AnyWidgetTestPasskey{});
  widget_observer.set_closing_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        chooser_dialog_closing |= widget->GetName() == kChooserBubbleWidgetName;
      }));
  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{},
      std::string(kChooserBubbleWidgetName));

  ChromeHidDelegate hid_delegate;
  chooser =
      hid_delegate.RunChooser(controlled_frame, /*filters=*/{},
                              /*exclusion_filters=*/{}, base::DoNothing());
  ASSERT_TRUE(chooser);

  widget_waiter.WaitIfNeededAndGet();
  EXPECT_FALSE(chooser);
  EXPECT_TRUE(chooser_dialog_closing);
}

IN_PROC_BROWSER_TEST_F(ControlledFrameHidChooserTest,
                       ChooserDialogClosedWhenChooserDestroyedAfterOpening) {
  auto [app_frame, controlled_frame] =
      InstallIwaAndCreateControlledFrameWithHidPolicy();
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  SetUpPermissionRequestEventListener(app_frame, "hid",
                                      /*allow_permission=*/true);

  views::NamedWidgetShownWaiter widget_waiter(
      views::test::AnyWidgetTestPasskey{},
      std::string(kChooserBubbleWidgetName));

  ChromeHidDelegate hid_delegate;
  std::unique_ptr<content::HidChooser> chooser =
      hid_delegate.RunChooser(controlled_frame, /*filters=*/{},
                              /*exclusion_filters=*/{}, base::DoNothing());
  ASSERT_TRUE(chooser);

  views::Widget* chooser_widget = widget_waiter.WaitIfNeededAndGet();
  ASSERT_TRUE(chooser_widget);
  EXPECT_FALSE(chooser_widget->IsClosed());

  // The close closure was handed to the chooser, so destroying the chooser
  // dismisses the dialog.
  views::test::WidgetDestroyedWaiter destroyed_waiter(chooser_widget);
  chooser.reset();
  destroyed_waiter.Wait();
}

class ControlledFramePermissionStatusLeakTest : public ControlledFrameTestBase {
 protected:
  void SetPermission(const GURL& url,
                     ContentSettingsType type,
                     ContentSetting setting) {
    HostContentSettingsMapFactory::GetForProfile(profile())
        ->SetContentSettingDefaultScope(url, url, type, setting);
  }

  std::string QueryPermission(content::RenderFrameHost* frame,
                              const std::string& name) {
    return content::EvalJs(frame, content::JsReplace(R"(
      navigator.permissions.query({name: $1}).then(r => r.state);
    )",
                                                     name))
        .ExtractString();
  }
};

IN_PROC_BROWSER_TEST_F(ControlledFramePermissionStatusLeakTest,
                       PermissionsStatusDoNotLeak) {
  GURL guest_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html");
  url::Origin guest_origin = url::Origin::Create(guest_url);

  // Set profile-wide permissions for the guest origin.
  SetPermission(guest_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_ALLOW);
  SetPermission(guest_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_BLOCK);
  SetPermission(guest_url, ContentSettingsType::GEOLOCATION,
                CONTENT_SETTING_ALLOW);
  SetPermission(guest_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);

  // Install and open IWA, then create ControlledFrame pointing to the guest
  // origin.
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html");
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  ASSERT_EQ(controlled_frame->GetLastCommittedOrigin(), guest_origin);

  // Geolocation (control case, already overridden to ASK, should return
  // "prompt")
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "geolocation"));

  // Camera, Microphone and Clipboard should also be isolated and return
  // "prompt". Before the fix, these will leak.
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "microphone"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "clipboard-read"));
}

class ControlledFramePermissionRequestPEPCTest
    : public ControlledFramePermissionRequestTest {
 public:
  ControlledFramePermissionRequestPEPCTest() {
    feature_list_.InitWithFeatures(
        {blink::features::kUserMediaElement,
         blink::features::kUserMediaElementLegacy,
         blink::features::kBypassPepcSecurityForTesting},
        {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestPEPCTest, Camera) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      const pepc = document.createElement('usermedia');
      pepc.type = 'camera';
      pepc.setConstraints({video: {}});
      document.body.appendChild(pepc);

      const status = await navigator.permissions.query({name: 'camera'});

      if (status.state !== 'prompt') {
        // If the permission state is already 'granted' or 'denied', the PEPC
        // <usermedia> element is not active (either in no-op or disabled state)
        // and clicking it will not trigger a prompt. We bypass the click and
        // verify the aggregate state using standard getUserMedia instead.
        try {
          const stream =
              await navigator.mediaDevices.getUserMedia({video: true});
          return (stream.getVideoTracks().length > 0) ? 'SUCCESS' : 'FAIL';
        } catch (err) {
          return 'FAIL';
        }
      }

      // Wait for two animation frames to ensure the PEPC element is fully laid
      // out and rendered by the browser before we simulate the click.
      // Programmatic clicks on unrendered elements are ignored by Blink's
      // security engine.
      await new Promise((resolve) => {
        window.requestAnimationFrame(() => {
          window.requestAnimationFrame(resolve);
        });
      });

      const promise = new Promise((resolve) => {
        pepc.addEventListener('promptaction', () => {
          resolve(pepc.matches(':granted') ? 'SUCCESS' : 'FAIL');
        });
      });

      pepc.click();
      return await promise;
    })();
  )";
  test_case.permission_name = "media";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kCamera});
  test_case.content_settings_type.insert(
      {ContentSettingsType::MEDIASTREAM_CAMERA});

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

IN_PROC_BROWSER_TEST_P(ControlledFramePermissionRequestPEPCTest, Microphone) {
  PermissionRequestTestCase test_case;
  test_case.test_script = R"(
    (async function() {
      const pepc = document.createElement('usermedia');
      pepc.type = 'microphone';
      pepc.setConstraints({audio: {}});
      document.body.appendChild(pepc);

      const status = await navigator.permissions.query({name: 'microphone'});

      if (status.state !== 'prompt') {
        // If the permission state is already 'granted' or 'denied', the PEPC
        // <usermedia> element is not active (either in no-op or disabled state)
        // and clicking it will not trigger a prompt. We bypass the click and
        // verify the aggregate state using standard getUserMedia instead.
        try {
          const stream =
              await navigator.mediaDevices.getUserMedia({audio: true});
          return (stream.getAudioTracks().length > 0) ? 'SUCCESS' : 'FAIL';
        } catch (err) {
          return 'FAIL';
        }
      }

      // Wait for two animation frames to ensure the PEPC element is fully laid
      // out and rendered by the browser before we simulate the click.
      // Programmatic clicks on unrendered elements are ignored by Blink's
      // security engine.
      await new Promise((resolve) => {
        window.requestAnimationFrame(() => {
          window.requestAnimationFrame(resolve);
        });
      });

      const promise = new Promise((resolve) => {
        pepc.addEventListener('promptaction', () => {
          resolve(pepc.matches(':granted') ? 'SUCCESS' : 'FAIL');
        });
      });

      pepc.click();
      return await promise;
    })();
  )";
  test_case.permission_name = "media";
  test_case.policy_features.insert(
      {network::mojom::PermissionsPolicyFeature::kMicrophone});
  test_case.content_settings_type.insert(
      {ContentSettingsType::MEDIASTREAM_MIC});

  PermissionRequestTestParam test_param = GetParam();
  VerifyEnabledPermission(test_case, test_param);
}

INSTANTIATE_TEST_SUITE_P(
    ControlledFramePEPC,
    ControlledFramePermissionRequestPEPCTest,
    testing::ValuesIn(GetDefaultPermissionRequestTestParams()),
    [](const testing::TestParamInfo<PermissionRequestTestParam>& info) {
      return info.param.name;
    });

class ControlledFrameUnattachedGuestPermissionRequestTest
    : public ControlledFrameTestBase {
 public:
  void SetUpOnMainThread() override {
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        GetChromeTestDataDir().AppendASCII("web_apps/simple_isolated_app"));
    ControlledFrameTestBase::SetUpOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(ControlledFrameUnattachedGuestPermissionRequestTest,
                       UnattachedNewWindowGuestDeniesPolicyGatedPermissions) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/std::nullopt,
          "/controlled_frame.html");

  // Trigger window.open and prevent default in newwindow event.
  // This keeps the guest unattached.
  auto test_script = content::JsReplace(
      R"(
(async function() {
  return new Promise((resolve) => {
    const frame = document.getElementsByTagName('controlledframe')[0];
    frame.addEventListener('newwindow', (e) => {
      e.preventDefault();
      resolve('SUCCESS');
    });
    frame.executeScript({code: 'window.open($1);'});
  });
})();
      )",
      embedded_https_test_server().GetURL("/index.html"));

  ASSERT_EQ("SUCCESS", content::EvalJs(app_frame, test_script));

  // Find the unattached guest in C++.
  content::BrowserContext* browser_context = app_frame->GetBrowserContext();
  guest_view::GuestViewManager* manager =
      guest_view::GuestViewManager::FromBrowserContext(browser_context);
  ASSERT_TRUE(manager);

  content::WebContents* guest_contents = nullptr;
  content::WebContents* owner_contents =
      content::WebContents::FromRenderFrameHost(app_frame);
  manager->ForEachUnattachedGuestContents(
      owner_contents,
      [&guest_contents](content::WebContents* unattached_contents) {
        guest_contents = unattached_contents;
      });
  ASSERT_TRUE(guest_contents);

  auto* permission_helper =
      extensions::WebViewPermissionHelper::FromRenderFrameHost(
          guest_contents->GetPrimaryMainFrame());
  ASSERT_TRUE(permission_helper);

  GURL requesting_frame_url("https://attacker.test");
  url::Origin requesting_origin = url::Origin::Create(requesting_frame_url);

  // Test Geolocation
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestGeolocationPermission(
        requesting_frame_url, /*user_gesture=*/true, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Test HID
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestHidPermission(requesting_frame_url,
                                            future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Test Fullscreen
  {
    base::test::TestFuture<bool, const std::string&> future;
    permission_helper->RequestFullscreenPermission(requesting_origin,
                                                   future.GetCallback());
    auto [allowed, user_input] = future.Get();
    EXPECT_FALSE(allowed);
  }

  // Test Clipboard Read/Write
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestClipboardReadWritePermission(
        requesting_frame_url, /*user_gesture=*/true, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Test Clipboard Sanitized Write
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestClipboardSanitizedWritePermission(
        requesting_frame_url, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Test Media (Camera)
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestMediaPermission(
        ContentSettingsType::MEDIASTREAM_CAMERA, requesting_frame_url,
        /*user_gesture=*/true, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }

  // Test Media (Microphone)
  {
    base::test::TestFuture<bool> future;
    permission_helper->RequestMediaPermission(
        ContentSettingsType::MEDIASTREAM_MIC, requesting_frame_url,
        /*user_gesture=*/true, future.GetCallback());
    EXPECT_FALSE(future.Get());
  }
}

}  // namespace controlled_frame

namespace controlled_frame {

class ControlledFrameMediaPermissionCacheBrowserTest
    : public ControlledFrameTestBase {
 protected:
  void SetPermission(const GURL& url,
                     ContentSettingsType type,
                     ContentSetting setting) {
    HostContentSettingsMapFactory::GetForProfile(profile())
        ->SetContentSettingDefaultScope(url, url, type, setting);
  }

  std::string QueryPermission(content::RenderFrameHost* frame,
                              const std::string& name) {
    return content::EvalJs(frame, content::JsReplace(R"(
      navigator.permissions.query({name: $1}).then(r => r.state);
    )",
                                                     name))
        .ExtractString();
  }

  std::string RunGetVideo(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, R"(
      (async function() {
        try {
          const stream =
              await navigator.mediaDevices.getUserMedia({video: true});
          const success = stream.getVideoTracks().length > 0;
          stream.getTracks().forEach(t => t.stop());
          return success ? 'SUCCESS' : 'FAIL';
        } catch (err) {
          return 'FAIL: ' + err.name;
        }
      })();
    )")
        .ExtractString();
  }
};

IN_PROC_BROWSER_TEST_F(ControlledFrameMediaPermissionCacheBrowserTest,
                       ClearBrowsingDataClearsCache) {
  GURL guest_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html");
  url::Origin guest_origin = url::Origin::Create(guest_url);

  // Set profile-wide permissions for the guest origin.
  SetPermission(guest_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_ALLOW);

  // Install and open IWA, then create ControlledFrame pointing to the guest
  // origin.
  web_app::ManifestBuilder manifest_builder = web_app::ManifestBuilder();
  manifest_builder.AddPermissionsPolicyWildcard(
      network::mojom::PermissionsPolicyFeature::kCamera);

  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          manifest_builder);
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  ASSERT_EQ(controlled_frame->GetLastCommittedOrigin(), guest_origin);

  // Set profile-wide permissions for the embedder IWA origin.
  SetPermission(app_frame->GetLastCommittedOrigin().GetURL(),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);

  // Setup the embedder listener to approve unless should_deny is true.
  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.should_deny = false;
    const cf = document.querySelector('controlledframe');
    cf.addEventListener('permissionrequest', (e) => {
      if (window.should_deny) {
        e.request.deny();
      } else {
        e.request.allow();
      }
    });
  )"));

  // The first request will succeed because the embedder approves it and the
  // content setting is ALLOW.
  EXPECT_EQ("SUCCESS", RunGetVideo(controlled_frame));

  // Clear the content settings for Camera (simulating Clear Browsing Data)
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_CAMERA);

  // Now change the embedder's approval logic to deny requests to verify that
  // the cache was cleared and it falls back to the embedder listener.
  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.should_deny = true;
  )"));

  // This request should now fail because the cache was wiped, and the
  // embedder listener now explicitly denies the request. If the cache was not
  // wiped, this would incorrectly return SUCCESS.
  EXPECT_EQ("FAIL: NotAllowedError", RunGetVideo(controlled_frame));
}

class ControlledFrameEphemeralMediaPermissionBrowserTest
    : public ControlledFrameMediaPermissionCacheBrowserTest {
 protected:
  web_app::ManifestBuilder GetMediaManifestBuilder() {
    web_app::ManifestBuilder manifest_builder;
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kCamera);
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kMicrophone);
    return manifest_builder;
  }

  // Allows the embedder IWA's camera and microphone in content settings and
  // approves every `permissionrequest` event raised by the Controlled Frame.
  void AllowEmbedderMedia(content::RenderFrameHost* app_frame) {
    const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
    SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                  CONTENT_SETTING_ALLOW);
    SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                  CONTENT_SETTING_ALLOW);
    ASSERT_TRUE(content::ExecJs(app_frame, R"(
      document.querySelector('controlledframe').addEventListener(
          'permissionrequest', (e) => e.request.allow());
    )"));
  }

  // Drives the browser-side permission request flow used by the <usermedia>
  // element: the embedder's `permissionrequest` handler and the embedder
  // frame permission check both run before an ephemeral grant is recorded.
  bool RequestEphemeralMediaPermission(content::RenderFrameHost* frame,
                                       ContentSettingsType type) {
    auto* permission_helper =
        extensions::WebViewPermissionHelper::FromRenderFrameHost(frame);
    if (!permission_helper) {
      return false;
    }
    base::test::TestFuture<bool> future;
    permission_helper->RequestMediaPermission(
        type, frame->GetLastCommittedOrigin().GetURL(), /*user_gesture=*/true,
        future.GetCallback());
    return future.Get();
  }

  content::RenderFrameHost* AppendIframe(content::RenderFrameHost* parent,
                                         const GURL& url,
                                         const std::string& allow) {
    EXPECT_TRUE(content::ExecJs(parent, content::JsReplace(R"(
      new Promise((resolve, reject) => {
        const iframe = document.createElement('iframe');
        iframe.allow = $1;
        iframe.src = $2;
        iframe.onload = () => resolve();
        iframe.onerror = () => reject();
        document.body.appendChild(iframe);
      });
    )",
                                                           allow, url)));
    return content::FrameMatchingPredicate(
        parent->GetPage(),
        base::BindRepeating(&content::FrameHasSourceUrl, url));
  }

  // Starts a video track in `frame` and stores it in `window.videoTrack`.
  // `window.videoEnded` resolves to 'ENDED' once the track ends.
  std::string StartVideoTrack(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, R"(
      (async () => {
        const stream = await navigator.mediaDevices.getUserMedia({video: true});
        window.videoTrack = stream.getVideoTracks()[0];
        window.videoEnded = new Promise((resolve) => {
          window.videoTrack.addEventListener(
              'ended', () => resolve('ENDED'), {once: true});
        });
        return window.videoTrack.readyState === 'live' ? 'LIVE' : 'NOT_LIVE';
      })();
    )")
        .ExtractString();
  }

  // Lets any stream stop triggered by a permission change reach `frame`.
  void FlushPermissionChangeEffects(content::RenderFrameHost* frame) {
    // Stream stops triggered by permission changes are dispatched on the IO
    // thread; wait for already-posted IO tasks before checking the renderer.
    base::RunLoop run_loop;
    content::GetIOThreadTaskRunner({})->PostTaskAndReply(
        FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
    run_loop.Run();
    ASSERT_TRUE(content::ExecJs(frame, "new Promise(r => setTimeout(r, 0));"));
  }

  // Starts an audio track in `frame` and stores it in `window.audioTrack`.
  // `window.audioEnded` resolves to 'ENDED' once the track ends.
  std::string StartAudioTrack(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, R"(
      (async () => {
        const stream = await navigator.mediaDevices.getUserMedia({audio: true});
        window.audioTrack = stream.getAudioTracks()[0];
        window.audioEnded = new Promise((resolve) => {
          window.audioTrack.addEventListener(
              'ended', () => resolve('ENDED'), {once: true});
        });
        return window.audioTrack.readyState === 'live' ? 'LIVE' : 'NOT_LIVE';
      })();
    )")
        .ExtractString();
  }

  // Stores a promise in `window[variable]` that resolves to the new state of
  // permission `name` on its next `change` event.
  void WatchPermissionChange(content::RenderFrameHost* frame,
                             const std::string& name,
                             const std::string& variable) {
    ASSERT_TRUE(content::ExecJs(frame, content::JsReplace(R"(
      (async () => {
        const status = await navigator.permissions.query({name: $1});
        window[$2] = new Promise((resolve) => {
          status.addEventListener(
              'change', () => resolve(status.state), {once: true});
        });
      })();
    )",
                                                          name, variable)));
  }

  bool CacheHasPermission(content::RenderFrameHost* app_frame,
                          content::RenderFrameHost* guest_frame,
                          ContentSettingsType type) {
    auto* cache =
        ControlledFrameMediaPermissionCacheFactory::GetForBrowserContext(
            profile());
    return cache &&
           cache->HasPermission(app_frame->GetLastCommittedOrigin(),
                                guest_frame->GetLastCommittedOrigin(), type);
  }
};

// An ephemeral media grant applies to its origin within the guest, including
// same-origin subframes, and stays scoped to the granted media type.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       GrantIsVisibleToSameOriginSubframe) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);

  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
  ASSERT_TRUE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "camera"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "microphone"));

  content::RenderFrameHost* same_origin_subframe = AppendIframe(
      controlled_frame,
      embedded_https_test_server().GetURL("guest.com", "/empty.html?subframe"),
      "camera; microphone");
  ASSERT_TRUE(same_origin_subframe);
  EXPECT_EQ("granted", QueryPermission(same_origin_subframe, "camera"));
  EXPECT_EQ("prompt", QueryPermission(same_origin_subframe, "microphone"));
}

// Permission changes that do not revoke the embedder's grant for the stream's
// media type must not stop an active guest stream.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       UnrelatedPermissionChangesDoNotStopGuestStream) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);
  ASSERT_EQ("LIVE", StartVideoTrack(controlled_frame));

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  // A different media type on the embedder.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_BLOCK);
  // A non-media permission on the embedder.
  SetPermission(embedder_url, ContentSettingsType::GEOLOCATION,
                CONTENT_SETTING_BLOCK);
  // The guest origin in profile-wide settings (Controlled Frame is isolated).
  SetPermission(embedded_https_test_server().GetURL("guest.com", "/"),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);
  // An unrelated origin.
  SetPermission(embedded_https_test_server().GetURL("unrelated.com", "/"),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  FlushPermissionChangeEffects(controlled_frame);
  EXPECT_EQ("live",
            content::EvalJs(controlled_frame, "window.videoTrack.readyState"));
}

class ControlledFrameSpeechRecognitionPermissionBrowserTest
    : public ControlledFrameEphemeralMediaPermissionBrowserTest {
 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    ControlledFrameEphemeralMediaPermissionBrowserTest::SetUpCommandLine(
        command_line);
    command_line->AppendSwitch(switches::kUseFakeDeviceForMediaStream);
    command_line->AppendSwitch(switches::kDisableAudioInput);
  }

  void SetUpOnMainThread() override {
    ControlledFrameEphemeralMediaPermissionBrowserTest::SetUpOnMainThread();
    // Holds cloud Web Speech streaming requests open without external network
    // access, unbinding `params->client` on the intercepting sequence so
    // teardown is sequence-agnostic.
    speech_interceptor_ = std::make_unique<content::URLLoaderInterceptor>(
        base::BindLambdaForTesting(
            [this](content::URLLoaderInterceptor::RequestParams* params) {
              if (!params->url_request.url.spec().starts_with(
                      kSpeechServiceUrlPrefix)) {
                return false;
              }
              base::AutoLock auto_lock(lock_);
              held_requests_.push_back(
                  {std::move(params->receiver), params->client.Unbind()});
              return true;
            }));
  }

  void TearDownOnMainThread() override {
    speech_interceptor_.reset();
    {
      base::AutoLock auto_lock(lock_);
      held_requests_.clear();
    }
    ControlledFrameEphemeralMediaPermissionBrowserTest::TearDownOnMainThread();
  }

  static constexpr std::string_view kSpeechServiceUrlPrefix =
      "https://www.google.com/speech-api/full-duplex/v1/";

  struct HeldSpeechRequest {
    mojo::PendingReceiver<network::mojom::URLLoader> receiver;
    mojo::PendingRemote<network::mojom::URLLoaderClient> client;
  };

  std::string StartSpeechRecognition(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, R"(
      (() => {
        window.speechEnded = false;
        window.speechError = '';
        const SpeechRecognition =
            window.SpeechRecognition || window.webkitSpeechRecognition;
        window.recognition = new SpeechRecognition();
        window.recognition.continuous = true;
        window.recognition.addEventListener('error', (e) => {
          window.speechError = e.error;
        });
        window.speechEndPromise = new Promise((resolve) => {
          window.recognition.addEventListener('end', () => {
            window.speechEnded = true;
            resolve(window.speechError);
          }, {once: true});
        });
        return new Promise((resolve) => {
          window.recognition.addEventListener(
              'audiostart', () => resolve('AUDIO_STARTED'), {once: true});
          window.recognition.addEventListener(
              'error', (e) => resolve('ERROR:' + e.error), {once: true});
          window.recognition.start();
        });
      })();
    )")
        .ExtractString();
  }

  std::string WaitForSpeechEnded(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, "window.speechEndPromise").ExtractString();
  }

  // Flushes all sequential IO-thread hops in Web Speech's revocation abort FSM
  // (`AbortSessionForPermissionRevocation` -> `SpeechRecognitionManagerImpl`
  // `EVENT_ABORT` -> `SpeechRecognizerImpl` `EVENT_ABORT` -> Mojo `Ended()`)
  // before checking renderer state.
  void FlushSpeechPermissionChangeEffects(content::RenderFrameHost* frame) {
    for (int i = 0; i < 3; ++i) {
      base::RunLoop run_loop;
      content::GetIOThreadTaskRunner({})->PostTaskAndReply(
          FROM_HERE, base::DoNothing(), run_loop.QuitClosure());
      run_loop.Run();
    }
    ASSERT_TRUE(content::ExecJs(frame, "new Promise(r => setTimeout(r, 0));"));
  }

 private:
  base::Lock lock_;
  std::vector<HeldSpeechRequest> held_requests_ GUARDED_BY(lock_);
  // Declared last so it is torn down before `lock_` and `held_requests_`.
  std::unique_ptr<content::URLLoaderInterceptor> speech_interceptor_;
};

IN_PROC_BROWSER_TEST_F(ControlledFrameSpeechRecognitionPermissionBrowserTest,
                       EmbedderMicrophoneRevocationStopsActiveSession) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);

  content::RenderFrameHost* cross_origin_subframe = AppendIframe(
      controlled_frame,
      embedded_https_test_server().GetURL("subframe.com", "/empty.html"),
      "microphone");
  ASSERT_TRUE(cross_origin_subframe);

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();

  // Blocking the embedder IWA's microphone permission stops an active guest
  // main-frame speech recognition session with "not-allowed".
  ASSERT_EQ("AUDIO_STARTED", StartSpeechRecognition(controlled_frame));
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_BLOCK);
  EXPECT_EQ("not-allowed", WaitForSpeechEnded(controlled_frame));
  EXPECT_EQ(true, content::EvalJs(controlled_frame, "window.speechEnded"));

  // Resetting the embedder IWA's microphone permission back to default (ASK)
  // also stops an active session started by a subframe inside the guest.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_ALLOW);
  ASSERT_EQ("AUDIO_STARTED", StartSpeechRecognition(cross_origin_subframe));
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_DEFAULT);
  EXPECT_EQ("not-allowed", WaitForSpeechEnded(cross_origin_subframe));
  EXPECT_EQ(true, content::EvalJs(cross_origin_subframe, "window.speechEnded"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameSpeechRecognitionPermissionBrowserTest,
                       PromptGrantedMicrophoneRevocationStopsActiveSession) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    document.querySelector('controlledframe').addEventListener(
        'permissionrequest', (e) => e.request.allow());
  )"));

  content::WebContents* embedder_web_contents =
      content::WebContents::FromRenderFrameHost(app_frame);
  ASSERT_TRUE(embedder_web_contents);
  auto* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(
          embedder_web_contents);
  ASSERT_TRUE(permission_request_manager);
  permissions::MockPermissionPromptFactory prompt_factory(
      permission_request_manager);
  prompt_factory.set_response_type(
      permissions::PermissionRequestManager::ACCEPT_ONCE);

  // Embedder microphone permission begins at ASK when the session is created,
  // transitions to GRANTED via the user prompt, and is subsequently revoked.
  ASSERT_EQ("AUDIO_STARTED", StartSpeechRecognition(controlled_frame));
  EXPECT_EQ(1, prompt_factory.TotalRequestCount());

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_BLOCK);
  EXPECT_EQ("not-allowed", WaitForSpeechEnded(controlled_frame));
  EXPECT_EQ(true, content::EvalJs(controlled_frame, "window.speechEnded"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameSpeechRecognitionPermissionBrowserTest,
                       UnrelatedPermissionChangesDoNotStopActiveSession) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);

  ASSERT_EQ("AUDIO_STARTED", StartSpeechRecognition(controlled_frame));

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  // A different media type on the embedder.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_BLOCK);
  // A non-media permission on the embedder.
  SetPermission(embedder_url, ContentSettingsType::GEOLOCATION,
                CONTENT_SETTING_BLOCK);
  // The guest origin in profile-wide settings (Controlled Frame is isolated).
  SetPermission(embedded_https_test_server().GetURL("guest.com", "/"),
                ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  // An unrelated origin.
  SetPermission(embedded_https_test_server().GetURL("unrelated.com", "/"),
                ContentSettingsType::MEDIASTREAM_MIC, CONTENT_SETTING_BLOCK);
  // Blocking the global default must not override the embedder's explicit
  // ALLOW.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->SetDefaultContentSetting(ContentSettingsType::MEDIASTREAM_MIC,
                                 CONTENT_SETTING_BLOCK);

  FlushSpeechPermissionChangeEffects(controlled_frame);
  EXPECT_EQ(false, content::EvalJs(controlled_frame, "window.speechEnded"));
  EXPECT_EQ("", content::EvalJs(controlled_frame, "window.speechError"));

  // Revoking the embedder's microphone grant stops the still-active session.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_BLOCK);
  EXPECT_EQ("not-allowed", WaitForSpeechEnded(controlled_frame));
}

class ControlledFramePermissionIsolationBrowserTest
    : public ControlledFrameEphemeralMediaPermissionBrowserTest {
 protected:
  struct PermissionCase {
    const char* name;
    ContentSettingsType type;
    // Whether the type is a content setting that can be set to ALLOW for the
    // guest origins (CLIPBOARD_SANITIZED_WRITE is not; it is allowed by
    // default).
    bool has_content_setting;
    // Expected Permissions API state in every Controlled Frame document when
    // the profile allows the permission for the guest origins but nothing was
    // requested through the Controlled Frame.
    const char* isolated_state;
  };

  // Permissions whose guest status is decided by, or passes through,
  // GuestViewBase::OverridePermissionResult(). `notifications` stands in for
  // permissions without a guest override.
  static constexpr PermissionCase kPermissionCases[] = {
      {"camera", ContentSettingsType::MEDIASTREAM_CAMERA, true, "prompt"},
      {"microphone", ContentSettingsType::MEDIASTREAM_MIC, true, "prompt"},
      {"geolocation", ContentSettingsType::GEOLOCATION, true, "prompt"},
      {"clipboard-read", ContentSettingsType::CLIPBOARD_READ_WRITE, true,
       "prompt"},
      {"clipboard-write", ContentSettingsType::CLIPBOARD_SANITIZED_WRITE, false,
       "prompt"},
      {"local-network", ContentSettingsType::LOCAL_NETWORK, true, "denied"},
      {"loopback-network", ContentSettingsType::LOOPBACK_NETWORK, true,
       "denied"},
      {"local-network-access", ContentSettingsType::LOCAL_NETWORK_ACCESS, false,
       "denied"},
      {"notifications", ContentSettingsType::NOTIFICATIONS, true, "denied"},
  };

  web_app::ManifestBuilder GetIsolationManifestBuilder() {
    web_app::ManifestBuilder manifest_builder = GetMediaManifestBuilder();
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kGeolocation);
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kClipboardRead);
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kClipboardWrite);
    return manifest_builder;
  }

  static constexpr char kAllowAll[] =
      "camera; microphone; geolocation; clipboard-read; clipboard-write; "
      "local-network; loopback-network; local-network-access";

  std::map<std::string, std::string> QueryAll(content::RenderFrameHost* frame) {
    std::map<std::string, std::string> states;
    for (const PermissionCase& permission : kPermissionCases) {
      states[permission.name] = QueryPermission(frame, permission.name);
    }
    return states;
  }
};

// Profile-wide grants for the guest's origins and the embedder's own grants
// must not leak into any Controlled Frame document, whether it is the guest
// main frame or a same- or cross-origin subframe.
IN_PROC_BROWSER_TEST_F(ControlledFramePermissionIsolationBrowserTest,
                       PermissionStatusIsIsolatedInAllFrames) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetIsolationManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  const GURL same_origin_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html?subframe");
  const GURL cross_origin_url =
      embedded_https_test_server().GetURL("subframe.com", "/empty.html");
  for (const PermissionCase& permission : kPermissionCases) {
    if (!permission.has_content_setting) {
      continue;
    }
    SetPermission(same_origin_url, permission.type, CONTENT_SETTING_ALLOW);
    SetPermission(cross_origin_url, permission.type, CONTENT_SETTING_ALLOW);
    SetPermission(app_frame->GetLastCommittedOrigin().GetURL(), permission.type,
                  CONTENT_SETTING_ALLOW);
  }

  content::RenderFrameHost* same_origin_subframe =
      AppendIframe(controlled_frame, same_origin_url, kAllowAll);
  ASSERT_TRUE(same_origin_subframe);
  content::RenderFrameHost* cross_origin_subframe =
      AppendIframe(controlled_frame, cross_origin_url, kAllowAll);
  ASSERT_TRUE(cross_origin_subframe);

  const std::pair<const char*, content::RenderFrameHost*> frames[] = {
      {"main frame", controlled_frame},
      {"same-origin subframe", same_origin_subframe},
      {"cross-origin subframe", cross_origin_subframe},
  };
  for (const auto& [frame_name, frame] : frames) {
    for (const PermissionCase& permission : kPermissionCases) {
      SCOPED_TRACE(base::StringPrintf("%s: %s", frame_name, permission.name));
      EXPECT_EQ(permission.isolated_state,
                QueryPermission(frame, permission.name));
    }
  }
}

// Revoking the embedder's camera permission must leave the guest's other
// permissions (including a different media type and an ephemeral clipboard
// grant) unchanged.
IN_PROC_BROWSER_TEST_F(ControlledFramePermissionIsolationBrowserTest,
                       EmbedderCameraRevocationLeavesOtherPermissions) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetIsolationManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);
  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  SetPermission(embedder_url, ContentSettingsType::CLIPBOARD_READ_WRITE,
                CONTENT_SETTING_ALLOW);

  ASSERT_TRUE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_MIC));
  auto* permission_helper =
      extensions::WebViewPermissionHelper::FromRenderFrameHost(
          controlled_frame);
  ASSERT_TRUE(permission_helper);
  permission_helper->GrantClipboardPermission(
      WEB_VIEW_PERMISSION_TYPE_CLIPBOARD_READ_WRITE,
      controlled_frame->GetLastCommittedOrigin());

  const url::Origin guest_origin = controlled_frame->GetLastCommittedOrigin();
  ASSERT_TRUE(permission_helper->HasClipboardPermission(
      WEB_VIEW_PERMISSION_TYPE_CLIPBOARD_READ_WRITE, guest_origin));
  std::map<std::string, std::string> before = QueryAll(controlled_frame);
  EXPECT_EQ("granted", before["microphone"]);
  before.erase("camera");

  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_BLOCK);
  FlushPermissionChangeEffects(controlled_frame);

  std::map<std::string, std::string> after = QueryAll(controlled_frame);
  after.erase("camera");
  EXPECT_EQ(before, after);
  EXPECT_TRUE(permission_helper->HasClipboardPermission(
      WEB_VIEW_PERMISSION_TYPE_CLIPBOARD_READ_WRITE, guest_origin));
}

// A successful getUserMedia() records an ephemeral grant per media type, and
// revoking the embedder's permission for a type stops only that type's guest
// stream, fires a `change` event and evicts the grant, so re-allowing the
// embedder does not restore it without a new request.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       EmbedderRevocationStopsActiveStream) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);
  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();

  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "microphone"));
  WatchPermissionChange(controlled_frame, "camera", "cameraGranted");
  ASSERT_EQ("LIVE", StartVideoTrack(controlled_frame));
  EXPECT_EQ("granted",
            content::EvalJs(controlled_frame, "window.cameraGranted"));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "microphone"));
  ASSERT_EQ("LIVE", StartAudioTrack(controlled_frame));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "microphone"));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_MIC));

  // Blocking the embedder's camera stops only the guest video track.
  WatchPermissionChange(controlled_frame, "camera", "cameraRevoked");
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_BLOCK);
  EXPECT_EQ("ENDED", content::EvalJs(controlled_frame, "window.videoEnded"));
  EXPECT_EQ("prompt",
            content::EvalJs(controlled_frame, "window.cameraRevoked"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ("live",
            content::EvalJs(controlled_frame, "window.audioTrack.readyState"));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "microphone"));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_MIC));

  // Resetting the embedder's microphone to ASK also counts as a revocation.
  WatchPermissionChange(controlled_frame, "microphone", "micRevoked");
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_DEFAULT);
  EXPECT_EQ("ENDED", content::EvalJs(controlled_frame, "window.audioEnded"));
  EXPECT_EQ("prompt", content::EvalJs(controlled_frame, "window.micRevoked"));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_MIC));

  // Re-allowing the embedder does not resurrect the evicted guest grant.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_ALLOW);
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));

  // A new request records a new grant.
  ASSERT_EQ("LIVE", StartVideoTrack(controlled_frame));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "camera"));
}

IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       ClearBrowsingDataStopsActiveStream) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);
  ASSERT_EQ("LIVE", StartVideoTrack(controlled_frame));

  HostContentSettingsMapFactory::GetForProfile(profile())
      ->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_CAMERA);

  EXPECT_EQ("ENDED", content::EvalJs(controlled_frame, "window.videoEnded"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
}

// Ephemeral grants are keyed by the requesting frame's own origin: a
// cross-origin subframe gets its own grant (and its stream stops on embedder
// revocation) without that grant applying to the guest main frame.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       EmbedderRevocationStopsCrossOriginSubframeStream) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);

  content::RenderFrameHost* subframe = AppendIframe(
      controlled_frame,
      embedded_https_test_server().GetURL("subframe.com", "/empty.html"),
      "camera");
  ASSERT_TRUE(subframe);
  ASSERT_EQ("LIVE", StartVideoTrack(subframe));
  EXPECT_EQ("granted", QueryPermission(subframe, "camera"));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));

  SetPermission(app_frame->GetLastCommittedOrigin().GetURL(),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  EXPECT_EQ("ENDED", content::EvalJs(subframe, "window.videoEnded"));
  EXPECT_EQ("prompt", QueryPermission(subframe, "camera"));
}

// The embedder approves media for a specific origin (the `permissionrequest`
// event reports it), so a grant for the guest main frame must not apply to a
// cross-origin subframe.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       MainFrameGrantDoesNotApplyToCrossOriginSubframe) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);

  ASSERT_TRUE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "camera"));

  content::RenderFrameHost* subframe = AppendIframe(
      controlled_frame,
      embedded_https_test_server().GetURL("subframe.com", "/empty.html"),
      "camera");
  ASSERT_TRUE(subframe);
  EXPECT_EQ("prompt", QueryPermission(subframe, "camera"));
}

// A getUserMedia() request that the embedder's own permission rejects records
// neither an ephemeral grant nor a media permission cache entry.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       EmbedderDenialRecordsNoGrant) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  AllowEmbedderMedia(app_frame);
  SetPermission(app_frame->GetLastCommittedOrigin().GetURL(),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_BLOCK);

  EXPECT_EQ("FAIL: NotAllowedError", RunGetVideo(controlled_frame));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));

  SetPermission(app_frame->GetLastCommittedOrigin().GetURL(),
                ContentSettingsType::MEDIASTREAM_CAMERA, CONTENT_SETTING_ALLOW);
  EXPECT_EQ("SUCCESS", RunGetVideo(controlled_frame));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "camera"));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_MIC));
}

// Enterprise media capture policies (not yet backed by HostContentSettingsMap)
// must both preserve cached grants when ALWAYS_ALLOW and evict them when
// revoked or overridden by ALWAYS_DENY.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       DevicePolicyAllowlistPreservesAndRevokesCache) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    document.querySelector('controlledframe').addEventListener(
        'permissionrequest', (e) => e.request.allow());
  )"));

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();

  // Allow camera for the embedder via enterprise URL allowlist only (HCSM
  // stays at default ASK).
  profile()->GetPrefs()->SetList(prefs::kVideoCaptureAllowedUrls,
                                 base::ListValue().Append(embedder_url.spec()));
  EXPECT_EQ("SUCCESS", RunGetVideo(controlled_frame));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));

  // Clearing HCSM must not evict an entry still allowed by enterprise policy.
  HostContentSettingsMapFactory::GetForProfile(profile())
      ->ClearSettingsForOneType(ContentSettingsType::MEDIASTREAM_CAMERA);
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));

  // Removing the embedder from the allowlist while HCSM is ASK evicts the
  // cache entry.
  profile()->GetPrefs()->SetList(prefs::kVideoCaptureAllowedUrls,
                                 base::ListValue());
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));

  // Now grant both camera and mic via HCSM, then disable video capture via
  // enterprise policy: only camera is evicted and subsequent requests fail.
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_ALLOW);
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_MIC,
                CONTENT_SETTING_ALLOW);
  EXPECT_EQ("SUCCESS", RunGetVideo(controlled_frame));
  ASSERT_TRUE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_MIC));

  profile()->GetPrefs()->SetBoolean(prefs::kVideoCaptureAllowed, false);
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_MIC));
  EXPECT_EQ("FAIL: NotAllowedError", RunGetVideo(controlled_frame));
}

// RequestMediaPermission() (used by PEPC <usermedia>) keeps
// ControlledFrameMediaPermissionCache in sync on both grant and denial.
IN_PROC_BROWSER_TEST_F(ControlledFrameEphemeralMediaPermissionBrowserTest,
                       RequestMediaPermissionUpdatesCacheOnGrantAndDeny) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          GetMediaManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  SetPermission(embedder_url, ContentSettingsType::MEDIASTREAM_CAMERA,
                CONTENT_SETTING_ALLOW);
  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    window.shouldDeny = false;
    document.querySelector('controlledframe').addEventListener(
        'permissionrequest', (e) => {
          if (window.shouldDeny) {
            e.request.deny();
          } else {
            e.request.allow();
          }
        });
  )"));

  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));
  ASSERT_TRUE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_TRUE(CacheHasPermission(app_frame, controlled_frame,
                                 ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ("granted", QueryPermission(controlled_frame, "camera"));

  ASSERT_TRUE(content::ExecJs(app_frame, "window.shouldDeny = true;"));
  EXPECT_FALSE(RequestEphemeralMediaPermission(
      controlled_frame, ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_FALSE(CacheHasPermission(app_frame, controlled_frame,
                                  ContentSettingsType::MEDIASTREAM_CAMERA));
  EXPECT_EQ("prompt", QueryPermission(controlled_frame, "camera"));
}

// TODO(crbug.com/422421852): These tests require document focus,
// and waiting for focus is flaky on mac.
#if BUILDFLAG(IS_MAC) && defined(NDEBUG)
#define MAYBE_ControlledFrameClipboardPermissionBrowserTest \
  DISABLED_ControlledFrameClipboardPermissionBrowserTest
#else
#define MAYBE_ControlledFrameClipboardPermissionBrowserTest \
  ControlledFrameClipboardPermissionBrowserTest
#endif

class MAYBE_ControlledFrameClipboardPermissionBrowserTest
    : public ControlledFramePermissionRequestTestBase {
 protected:
  void SetEmbedderPermission(content::RenderFrameHost* app_frame,
                             ContentSettingsType type,
                             ContentSetting setting) {
    HostContentSettingsMapFactory::GetForProfile(profile())
        ->SetContentSettingDefaultScope(
            app_frame->GetLastCommittedOrigin().GetURL(),
            app_frame->GetLastCommittedOrigin().GetURL(), type, setting);
  }

  std::string RunReadText(content::RenderFrameHost* frame) {
    return content::EvalJs(frame, R"(
      (async function() {
        try {
          return await new Promise((resolve) => {
            if (!document.hasFocus()) {
              resolve('FAIL: Document must have focus');
              return;
            }
            if (!navigator.userActivation.isActive) {
              resolve('FAIL: User activation must be true');
              return;
            }
            navigator.clipboard.readText().then(
              (text) => {
                resolve('SUCCESS');
              },
              (error) => {
                resolve('FAIL: ' + error.name);
              }
            );
          });
        } catch (err) {
          return 'FAIL: ' + err.name;
        }
      })();
    )")
        .ExtractString();
  }

  std::string RunWriteText(content::RenderFrameHost* frame,
                           const std::string& text) {
    return content::EvalJs(frame, content::JsReplace(R"(
      (async function() {
        try {
          return await new Promise((resolve) => {
            if (!document.hasFocus()) {
              resolve('FAIL: Document must have focus');
              return;
            }
            if (!navigator.userActivation.isActive) {
              resolve('FAIL: User activation must be true');
              return;
            }
            navigator.clipboard.writeText($1).then(
              () => {
                resolve('SUCCESS');
              },
              (error) => {
                resolve('FAIL: ' + error.name);
              }
            );
          });
        } catch (err) {
          return 'FAIL: ' + err.name;
        }
      })();
    )",
                                                     text))
        .ExtractString();
  }

  web_app::ManifestBuilder GetClipboardManifestBuilder() {
    web_app::ManifestBuilder manifest_builder;
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kClipboardRead);
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kClipboardWrite);
    return manifest_builder;
  }
};

IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       SameGuestRepeatedClipboardReadDoesNotRePrompt) {
  GURL guest_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html");
  url::Origin guest_origin = url::Origin::Create(guest_url);

  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame("guest.com", "/empty.html",
                                                 GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  ASSERT_EQ(controlled_frame->GetLastCommittedOrigin(), guest_origin);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.permissionRequestCount = 0;
    const cf = document.querySelector('controlledframe');
    cf.addEventListener('permissionrequest', (e) => {
      window.permissionRequestCount++;
      e.request.allow();
    });
  )"));

  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("SUCCESS", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.permissionRequestCount"));

  // Second read on the same guest should be served from the guest's cache
  // and NOT fire another permissionrequest on the embedder.
  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("SUCCESS", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.permissionRequestCount"));
}

IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       PostDestructionIsolation) {
  GURL guest_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html");
  url::Origin guest_origin = url::Origin::Create(guest_url);

  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame("guest.com", "/empty.html",
                                                 GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);
  ASSERT_EQ(controlled_frame->GetLastCommittedOrigin(), guest_origin);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  // Setup Guest 1 to allow clipboard permission.
  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.guest1RequestCount = 0;
    const cf1 = document.querySelector('controlledframe');
    cf1.id = 'guest1';
    cf1.addEventListener('permissionrequest', (e) => {
      window.guest1RequestCount++;
      e.request.allow();
    });
  )"));

  FocusControlledFrame(app_frame, controlled_frame,
                       /*must_wait_document_focus=*/true, "#guest1");
  EXPECT_EQ("SUCCESS", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guest1RequestCount"));

  // Destroy Guest 1.
  content::RenderFrameHostWrapper guest1_rfh(controlled_frame);
  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    document.getElementById('guest1').remove();
  )"));
  ASSERT_TRUE(guest1_rfh.WaitUntilRenderFrameDeleted());

  // Create Guest 2 with the exact same origin, but with embedder listener
  // denying requests.
  EXPECT_TRUE(content::ExecJs(app_frame, content::JsReplace(R"(
    new Promise((resolve, reject) => {
      const cf2 = document.createElement('controlledframe');
      cf2.id = 'guest2';
      cf2.setAttribute('src', $1);
      cf2.addEventListener('loadstop', resolve);
      cf2.addEventListener('loadabort', reject);
      window.guest2RequestCount = 0;
      cf2.addEventListener('permissionrequest', (e) => {
        window.guest2RequestCount++;
        e.request.deny();
      });
      document.body.appendChild(cf2);
    });
  )",
                                                            guest_url)));

  // Retrieve Guest 2 RenderFrameHost.
  extensions::WebViewGuest* guest2_view = GetWebViewGuest(app_frame);
  ASSERT_TRUE(guest2_view);
  content::RenderFrameHost* guest2_frame = guest2_view->GetGuestMainFrame();
  ASSERT_TRUE(guest2_frame);
  ASSERT_NE(guest2_frame, controlled_frame);
  ASSERT_EQ(guest2_frame->GetLastCommittedOrigin(), guest_origin);

  FocusControlledFrame(app_frame, guest2_frame,
                       /*must_wait_document_focus=*/true, "#guest2");

  // Guest 2 should NOT inherit Guest 1's permission. A new permissionrequest
  // must be dispatched to the embedder, which denies it.
  EXPECT_EQ("FAIL: NotAllowedError", RunReadText(guest2_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guest2RequestCount"));
}

// TODO(crbug.com/584160399): Flaky waiting for document focus.
IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       DISABLED_ConcurrentSameOriginGuestsAreIsolated) {
  GURL guest_url =
      embedded_https_test_server().GetURL("guest.com", "/empty.html");
  url::Origin guest_origin = url::Origin::Create(guest_url);

  auto [app_frame, guest_frame_a] = InstallAndOpenIwaThenCreateControlledFrame(
      "guest.com", "/empty.html", GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(guest_frame_a);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  // Create second controlled frame pointing to the same guest origin.
  ASSERT_TRUE(CreateControlledFrame(app_frame, guest_url));

  // Style both frames side-by-side with explicit positioning so both have
  // clear, non-overlapping hit test regions within the viewport,
  // and attach permissionrequest listeners.
  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    const frames = document.querySelectorAll('controlledframe');
    frames[0].style.position = 'absolute';
    frames[0].style.top = '0px';
    frames[0].style.left = '0px';
    frames[0].style.width = '200px';
    frames[0].style.height = '200px';

    frames[1].style.position = 'absolute';
    frames[1].style.top = '0px';
    frames[1].style.left = '220px';
    frames[1].style.width = '200px';
    frames[1].style.height = '200px';

    window.guestARequestCount = 0;
    frames[0].addEventListener('permissionrequest', (e) => {
      window.guestARequestCount++;
      e.request.allow();
    });

    window.guestBRequestCount = 0;
    frames[1].addEventListener('permissionrequest', (e) => {
      window.guestBRequestCount++;
      e.request.deny();
    });
  )"));

  // Identify guest B.
  content::RenderFrameHost* guest_frame_b = nullptr;
  app_frame->ForEachRenderFrameHostWithAction(
      [&](content::RenderFrameHost* rfh) {
        if (auto* web_view =
                extensions::WebViewGuest::FromRenderFrameHost(rfh)) {
          if (web_view->GetGuestMainFrame() != guest_frame_a) {
            guest_frame_b = web_view->GetGuestMainFrame();
            return content::RenderFrameHost::FrameIterationAction::kStop;
          }
        }
        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });

  ASSERT_TRUE(guest_frame_b);
  ASSERT_NE(guest_frame_a, guest_frame_b);
  ASSERT_EQ(guest_frame_a->GetLastCommittedOrigin(), guest_origin);
  ASSERT_EQ(guest_frame_b->GetLastCommittedOrigin(), guest_origin);

  // Request and grant permission in Guest A.
  FocusControlledFrame(app_frame, guest_frame_a,
                       /*must_wait_document_focus=*/true,
                       "controlledframe:nth-of-type(1)");
  EXPECT_EQ("SUCCESS", RunReadText(guest_frame_a));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guestARequestCount"));
  EXPECT_EQ(0, content::EvalJs(app_frame, "window.guestBRequestCount"));

  // Guest B attempts to read clipboard. It must not inherit Guest A's grant.
  FocusControlledFrame(app_frame, guest_frame_b,
                       /*must_wait_document_focus=*/true,
                       "controlledframe:nth-of-type(2)");
  EXPECT_EQ("FAIL: NotAllowedError", RunReadText(guest_frame_b));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guestARequestCount"));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guestBRequestCount"));

  // Guest A's cached permission is still valid.
  FocusControlledFrame(app_frame, guest_frame_a,
                       /*must_wait_document_focus=*/true,
                       "controlledframe:nth-of-type(1)");
  EXPECT_EQ("SUCCESS", RunReadText(guest_frame_a));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.guestARequestCount"));
}

IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       SanitizedWriteAndReadWriteSeparation) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame("guest.com", "/empty.html",
                                                 GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.writeRequestCount = 0;
    window.readRequestCount = 0;
    const cf = document.querySelector('controlledframe');
    cf.addEventListener('permissionrequest', (e) => {
      if (e.permission === 'clipboardSanitizedWrite') {
        window.writeRequestCount++;
        e.request.allow();
      } else if (e.permission === 'clipboardReadWrite') {
        window.readRequestCount++;
        e.request.deny();
      }
    });
  )"));

  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("SUCCESS", RunWriteText(controlled_frame, "hello"));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.writeRequestCount"));
  EXPECT_EQ(0, content::EvalJs(app_frame, "window.readRequestCount"));

  // Sanitized write permission should NOT grant read-write permission.
  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("FAIL: NotAllowedError", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.writeRequestCount"));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.readRequestCount"));
}

IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       EmbedderRevocationImmediatelyBlocksGuest) {
  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame("guest.com", "/empty.html",
                                                 GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.requestCount = 0;
    const cf = document.querySelector('controlledframe');
    cf.addEventListener('permissionrequest', (e) => {
      window.requestCount++;
      e.request.allow();
    });
  )"));

  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("SUCCESS", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.requestCount"));

  // Revoke embedder permission.
  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_BLOCK);

  // Even though guest cached the permission, embedder revocation must
  // immediately block it.
  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("FAIL: NotAllowedError", RunReadText(controlled_frame));
  // Permission was blocked at embedder level without prompting again.
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.requestCount"));
}

IN_PROC_BROWSER_TEST_F(MAYBE_ControlledFrameClipboardPermissionBrowserTest,
                       DifferentOriginInSameGuestRequiresNewPermission) {
  GURL other_url =
      embedded_https_test_server().GetURL("other.com", "/empty.html");

  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame("guest.com", "/empty.html",
                                                 GetClipboardManifestBuilder());
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  SetEmbedderPermission(app_frame, ContentSettingsType::CLIPBOARD_READ_WRITE,
                        CONTENT_SETTING_ALLOW);

  EXPECT_TRUE(content::ExecJs(app_frame, R"(
    window.requestCount = 0;
    window.shouldDeny = false;
    const cf = document.querySelector('controlledframe');
    cf.addEventListener('permissionrequest', (e) => {
      window.requestCount++;
      if (window.shouldDeny) {
        e.request.deny();
      } else {
        e.request.allow();
      }
    });
  )"));

  FocusControlledFrame(app_frame, controlled_frame);
  EXPECT_EQ("SUCCESS", RunReadText(controlled_frame));
  EXPECT_EQ(1, content::EvalJs(app_frame, "window.requestCount"));

  // Now change policy to deny and navigate the guest to a different origin.
  EXPECT_TRUE(content::ExecJs(app_frame, content::JsReplace(R"(
    window.shouldDeny = true;
    new Promise((resolve, reject) => {
      const cf = document.querySelector('controlledframe');
      cf.addEventListener('loadstop', resolve, {once: true});
      cf.addEventListener('loadabort', reject, {once: true});
      cf.setAttribute('src', $1);
    });
  )",
                                                            other_url)));

  extensions::WebViewGuest* guest_view = GetWebViewGuest(app_frame);
  ASSERT_TRUE(guest_view);
  content::RenderFrameHost* navigated_frame = guest_view->GetGuestMainFrame();
  ASSERT_TRUE(navigated_frame);
  ASSERT_EQ(navigated_frame->GetLastCommittedOrigin(),
            url::Origin::Create(other_url));

  FocusControlledFrame(app_frame, navigated_frame);
  EXPECT_EQ("FAIL: NotAllowedError", RunReadText(navigated_frame));
  EXPECT_EQ(2, content::EvalJs(app_frame, "window.requestCount"));
}

class ControlledFrameLocalNetworkAccessBrowserTest
    : public ControlledFrameTestBase {
 public:
  ControlledFrameLocalNetworkAccessBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        network::features::kLocalNetworkAccessChecks,
        {{"LocalNetworkAccessChecksWarn", "false"}});
  }

 protected:
  static constexpr char kNoFaviconPath[] =
      "/local_network_access/no-favicon.html";
  static constexpr char kLnaPath[] =
      "/set-header?Access-Control-Allow-Origin: *";

  void SetUpInProcessBrowserTestFixture() override {
    ControlledFrameTestBase::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    ControlledFrameTestBase::SetUpCommandLine(command_line);

    https_loopback_server_.AddDefaultHandlers(GetChromeTestDataDir());
    https_loopback_server_.SetCertHostnames({"target.com"});
    https_local_server_.AddDefaultHandlers(GetChromeTestDataDir());
    https_local_server_.SetCertHostnames({"target.com"});
    https_public_server_.AddDefaultHandlers(GetChromeTestDataDir());
    https_public_server_.SetCertHostnames({"guest.com"});
    ASSERT_TRUE(https_loopback_server_.Start());
    ASSERT_TRUE(https_local_server_.Start());
    ASSERT_TRUE(https_public_server_.Start());

    network::AddIpAddressSpaceOverridesToCommandLine(
        {network::GenerateIpAddressSpaceOverride(
             https_local_server_, network::mojom::IPAddressSpace::kLocal),
         network::GenerateIpAddressSpaceOverride(
             https_public_server_, network::mojom::IPAddressSpace::kPublic)},
        *command_line);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ControlledFrameTestBase::SetUpOnMainThread();
  }

  void UpdatePolicies(const policy::PolicyMap& policies) {
    policy::PolicyMap policies_with_defaults = policies.Clone();
#if BUILDFLAG(IS_CHROMEOS)
    policy::SetEnterpriseUsersDefaults(&policies_with_defaults);
#endif
    policy_provider_.UpdateChromePolicy(policies_with_defaults);
  }

  static void SetPolicy(policy::PolicyMap* policies,
                        const char* key,
                        base::Value value) {
    policies->Set(key, policy::POLICY_LEVEL_MANDATORY,
                  policy::POLICY_SCOPE_USER, policy::POLICY_SOURCE_CLOUD,
                  std::move(value), nullptr);
  }

  static base::Value MakeUrlList(
      std::initializer_list<std::string_view> patterns) {
    base::ListValue list;
    for (std::string_view pattern : patterns) {
      list.Append(pattern);
    }
    return base::Value(std::move(list));
  }

  static web_app::ManifestBuilder GetLnaManifestBuilder() {
    web_app::ManifestBuilder manifest_builder;
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kLocalNetwork);
    manifest_builder.AddPermissionsPolicyWildcard(
        network::mojom::PermissionsPolicyFeature::kLoopbackNetwork);
    return manifest_builder;
  }

  std::pair<content::RenderFrameHost*, content::RenderFrameHost*>
  OpenIwaAndCreateControlledFrameForPublicUrl(
      const GURL& guest_url,
      const web_app::ManifestBuilder& manifest_builder =
          GetLnaManifestBuilder()) {
    web_app::IsolatedWebAppUrlInfo url_info =
        CreateAndInstallEmptyApp(manifest_builder);
    content::RenderFrameHost* app_frame = OpenApp(url_info.app_id());
    CHECK(app_frame);
    CHECK(CreateControlledFrame(app_frame, guest_url));
    extensions::WebViewGuest* guest = GetWebViewGuest(app_frame);
    CHECK(guest);
    return {app_frame, guest->GetGuestMainFrame()};
  }

  std::string QueryPermission(content::RenderFrameHost* frame,
                              std::string_view name) {
    return content::EvalJs(
               frame, content::JsReplace(
                          "navigator.permissions.query({name: $1}).then(r => "
                          "r.state)",
                          name))
        .ExtractString();
  }

  net::EmbeddedTestServer& https_loopback_server() {
    return https_loopback_server_;
  }
  net::EmbeddedTestServer& https_local_server() { return https_local_server_; }
  net::EmbeddedTestServer& https_public_server() {
    return https_public_server_;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
  net::EmbeddedTestServer https_loopback_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
  net::EmbeddedTestServer https_local_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
  net::EmbeddedTestServer https_public_server_{
      net::EmbeddedTestServer::TYPE_HTTPS};
};

IN_PROC_BROWSER_TEST_F(ControlledFrameLocalNetworkAccessBrowserTest,
                       DeniedEvenWithUserGrantsAndEnterprisePolicies) {
  GURL guest_url = https_public_server().GetURL("guest.com", kNoFaviconPath);
  std::string guest_origin = url::Origin::Create(guest_url).Serialize();
  auto [app_frame, controlled_frame] =
      OpenIwaAndCreateControlledFrameForPublicUrl(guest_url);
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    window.permissionRequestFired = false;
    document.querySelector('controlledframe').addEventListener(
        'permissionrequest', () => { window.permissionRequestFired = true; });
  )"));

  GURL loopback_url = https_loopback_server().GetURL("target.com", kLnaPath);
  GURL local_url = https_local_server().GetURL("target.com", kLnaPath);

  auto expect_all_denied = [&]() {
    EXPECT_FALSE(content::ExecJs(
        controlled_frame,
        content::JsReplace("fetch($1).then(r => r.ok)", loopback_url)));
    EXPECT_FALSE(content::ExecJs(
        controlled_frame,
        content::JsReplace("fetch($1).then(r => r.ok)", local_url)));
    EXPECT_EQ("denied", QueryPermission(controlled_frame, "local-network"));
    EXPECT_EQ("denied", QueryPermission(controlled_frame, "loopback-network"));
    EXPECT_EQ("denied",
              QueryPermission(controlled_frame, "local-network-access"));
    EXPECT_EQ(false,
              content::EvalJs(app_frame, "window.permissionRequestFired"));
  };

  // Profile-wide user grants for both the guest origin and the embedding IWA
  // must not leak into Controlled Frame.
  auto* settings_map = HostContentSettingsMapFactory::GetForProfile(profile());
  for (const GURL& url :
       {guest_url, app_frame->GetLastCommittedOrigin().GetURL()}) {
    settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::LOCAL_NETWORK, CONTENT_SETTING_ALLOW);
    settings_map->SetContentSettingDefaultScope(
        url, url, ContentSettingsType::LOOPBACK_NETWORK, CONTENT_SETTING_ALLOW);
  }
  expect_all_denied();

  // Wildcard LNA enterprise policies must not grant LNA in Controlled Frame,
  // even when the IWA manifest declares LNA permissions policies.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({"*"}));
    UpdatePolicies(policies);
    expect_all_denied();
  }

  // Origin-specific and split LNA enterprise policies must not grant LNA in
  // Controlled Frame.
  {
    policy::PolicyMap policies;
    SetPolicy(&policies, policy::key::kLocalNetworkAccessAllowedForUrls,
              MakeUrlList({guest_origin,
                           app_frame->GetLastCommittedOrigin().Serialize()}));
    SetPolicy(&policies, policy::key::kLocalNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    SetPolicy(&policies, policy::key::kLoopbackNetworkAllowedForUrls,
              MakeUrlList({guest_origin}));
    UpdatePolicies(policies);
    expect_all_denied();
  }
}

class ControlledFrameGeolocationRevocationBrowserTest
    : public ControlledFrameTestBase,
      public testing::WithParamInterface<ContentSetting> {};

IN_PROC_BROWSER_TEST_P(ControlledFrameGeolocationRevocationBrowserTest,
                       EmbedderRevocationStopsGuestWatchPosition) {
  device::ScopedGeolocationOverrider overrider(/*latitude=*/1.0,
                                               /*longitude=*/2.0);
  web_app::ManifestBuilder manifest_builder;
  manifest_builder.AddPermissionsPolicyWildcard(
      network::mojom::PermissionsPolicyFeature::kGeolocation);

  auto [app_frame, controlled_frame] =
      InstallAndOpenIwaThenCreateControlledFrame(
          /*controlled_frame_host_name=*/"guest.com", "/empty.html",
          manifest_builder);
  ASSERT_TRUE(app_frame);
  ASSERT_TRUE(controlled_frame);

  const GURL embedder_url = app_frame->GetLastCommittedOrigin().GetURL();
  auto* settings_map = HostContentSettingsMapFactory::GetForProfile(profile());
  settings_map->SetContentSettingDefaultScope(embedder_url, embedder_url,
                                              ContentSettingsType::GEOLOCATION,
                                              CONTENT_SETTING_ALLOW);
  ASSERT_TRUE(content::ExecJs(app_frame, R"(
    document.querySelector('controlledframe').addEventListener(
        'permissionrequest', (e) => {
          if (e.permission === 'geolocation') {
            e.request.allow();
          } else {
            e.request.deny();
          }
        });
  )"));

  ASSERT_EQ("1,2", content::EvalJs(controlled_frame, R"(
    new Promise((resolve, reject) => {
      let receivedInitial = false;
      window.watchErrorPromise = new Promise((resolveError) => {
        window.resolveWatchError = resolveError;
      });
      navigator.geolocation.watchPosition(
        (pos) => {
          if (!receivedInitial) {
            receivedInitial = true;
            resolve(`${pos.coords.latitude},${pos.coords.longitude}`);
          }
        },
        (err) => {
          window.resolveWatchError(err.code);
          if (!receivedInitial) {
            reject(`ERROR:${err.code}:${err.message}`);
          }
        });
    });
  )"));
  EXPECT_EQ(1u, overrider.GetGeolocationInstanceCount());

  // Revoking or resetting embedder geolocation permission must immediately stop
  // the guest's active watchPosition with PERMISSION_DENIED (1) and close the
  // connection.
  settings_map->SetContentSettingDefaultScope(
      embedder_url, embedder_url, ContentSettingsType::GEOLOCATION, GetParam());
  EXPECT_EQ(1, content::EvalJs(controlled_frame, "window.watchErrorPromise"));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return overrider.GetGeolocationInstanceCount() == 0u; }));
}

INSTANTIATE_TEST_SUITE_P(
    /* no prefix */,
    ControlledFrameGeolocationRevocationBrowserTest,
    testing::Values(CONTENT_SETTING_BLOCK, CONTENT_SETTING_DEFAULT),
    [](const testing::TestParamInfo<ContentSetting>& info) {
      return info.param == CONTENT_SETTING_BLOCK ? "Block" : "ResetToDefault";
    });

}  // namespace controlled_frame
