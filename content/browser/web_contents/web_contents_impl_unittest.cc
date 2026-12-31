// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <limits>
#include <memory>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/gtest_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "cc/base/features.h"
#include "cc/input/browser_controls_animation_params.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/browser/media/audio_stream_monitor.h"
#include "content/browser/media/media_web_contents_observer.h"
#include "content/browser/permissions/permission_controller_impl.h"
#include "content/browser/renderer_host/navigation_entry_impl.h"
#include "content/browser/renderer_host/navigator.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_frame_proxy_host.h"
#include "content/browser/renderer_host/render_view_host_impl.h"
#include "content/browser/renderer_host/render_widget_host_factory.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/storage_partition_impl.h"
#include "content/common/content_navigation_policy.h"
#include "content/common/features.h"
#include "content/common/frame.mojom.h"
#include "content/public/browser/browser_plugin_guest_manager.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_agent_host_client.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/navigation_details.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/renderer_preferences_util.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/ssl_host_state_delegate.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/bindings_policy.h"
#include "content/public/common/content_constants.h"
#include "content/public/common/content_features.h"
#include "content/public/common/drop_data.h"
#include "content/public/common/page_visibility_state.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/fake_local_frame.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_content_browser_client.h"
#include "content/public/test/test_content_client.h"
#include "content/public/test/test_utils.h"
#include "content/test/mock_widget_input_handler.h"
#include "content/test/navigation_simulator_impl.h"
#include "content/test/test_page_broadcast.h"
#include "content/test/test_render_frame_host.h"
#include "content/test/test_render_view_host.h"
#include "content/test/test_render_widget_host.h"
#include "content/test/test_web_contents.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/net_errors.h"
#include "net/base/network_handle.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/web_sandbox_flags.h"
#include "services/network/test/test_network_context.h"
#include "skia/ext/skia_utils_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/chrome_debug_urls.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/input/synthetic_web_input_event_builders.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/scheme_registry.h"
#include "third_party/blink/public/common/security/protocol_handler_security_level.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "third_party/blink/public/mojom/frame/fullscreen.mojom.h"
#include "third_party/blink/public/mojom/frame/sudden_termination_disabler_type.mojom-shared.h"
#include "third_party/blink/public/mojom/frame/user_activation_notification_type.mojom-shared.h"
#include "third_party/blink/public/mojom/image_downloader/image_downloader.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/messaging/delegated_capability.mojom.h"
#include "third_party/blink/public/mojom/page/page_visibility_state.mojom.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/screen.h"
#include "ui/display/types/display_constants.h"
#include "ui/gfx/font_render_params.h"
#include "ui/gfx/geometry/cubic_bezier.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/native_theme/native_theme.h"
#include "url/gurl.h"
#include "url/url_constants.h"
#include "url/url_util.h"

#if BUILDFLAG(IS_ANDROID)
#include "ui/android/view_android.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "ui/display/display.h"
#include "ui/display/screen_base.h"
#include "ui/gfx/native_ui_types.h"
#endif

namespace content {
namespace {

class WebContentsImplTest : public RenderViewHostImplTestHarness {
 public:
  void SetUp() override {
    RenderViewHostImplTestHarness::SetUp();

    if (IsIsolatedOriginRequiredToGuaranteeDedicatedProcess()) {
      // Isolate |isolated_cross_site_url()| so it cannot share a process
      // with another site.
      ChildProcessSecurityPolicyImpl::GetInstance()->AddFutureIsolatedOrigins(
          {url::Origin::Create(isolated_cross_site_url())},
          ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
          browser_context());

      // Reset the WebContents so the isolated origin will be honored by
      // all BrowsingInstances used in the test.
      SetContents(CreateTestWebContents());
    }
  }

  bool has_audio_wake_lock() {
    return contents()
        ->media_web_contents_observer()
        ->has_audio_wake_lock_for_testing();
  }

  GURL isolated_cross_site_url() const {
    return GURL("http://isolated-cross-site.com");
  }
};

class TestWebContentsObserver : public WebContentsObserver {
 public:
  explicit TestWebContentsObserver(WebContents* contents)
      : WebContentsObserver(contents) {}

  TestWebContentsObserver(const TestWebContentsObserver&) = delete;
  TestWebContentsObserver& operator=(const TestWebContentsObserver&) = delete;

  ~TestWebContentsObserver() override {
    EXPECT_FALSE(expected_capture_handle_config_) << "Unfulfilled expectation.";
  }

  void DidFinishLoad(RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override {
    last_url_ = validated_url;
  }
  void DidFailLoad(RenderFrameHost* render_frame_host,
                   const GURL& validated_url,
                   int error_code) override {
    last_url_ = validated_url;
  }

  void DidFirstVisuallyNonEmptyPaint() override {
    observed_did_first_visually_non_empty_paint_ = true;
    EXPECT_TRUE(web_contents()->CompletedFirstVisuallyNonEmptyPaint());
  }

  void DidChangeThemeColor() override { ++theme_color_change_calls_; }

  void DidChangeVerticalScrollDirection(
      viz::VerticalScrollDirection scroll_direction) override {
    last_vertical_scroll_direction_ = scroll_direction;
  }

  MOCK_METHOD(void,
              OnCapabilityTypesChanged,
              (WebContentsCapabilityType capability_type, bool used),
              (override));

  void OnCaptureHandleConfigUpdate(
      const blink::mojom::CaptureHandleConfig& config) override {
    ASSERT_TRUE(expected_capture_handle_config_) << "Unexpected call.";
    EXPECT_EQ(config, *expected_capture_handle_config_);
    expected_capture_handle_config_ = nullptr;
  }

  void OnTextCopiedToClipboard(RenderFrameHost* render_frame_host,
                               const std::u16string& copied_text) override {
    text_copied_to_clipboard_ = copied_text;
  }

  void OnKeepAliveRequestCreated(
      const network::ResourceRequest& resource_request,
      RenderFrameHost* initiator_rfh) override {
    fetch_keepalive_request_ = resource_request;
  }

  void ExpectOnCaptureHandleConfigUpdate(
      blink::mojom::CaptureHandleConfigPtr config) {
    CHECK(config) << "Malformed test.";
    ASSERT_FALSE(expected_capture_handle_config_) << "Unfulfilled expectation.";
    expected_capture_handle_config_ = std::move(config);
  }

  const GURL& last_url() const { return last_url_; }
  int theme_color_change_calls() const { return theme_color_change_calls_; }
  std::optional<viz::VerticalScrollDirection> last_vertical_scroll_direction()
      const {
    return last_vertical_scroll_direction_;
  }
  bool observed_did_first_visually_non_empty_paint() const {
    return observed_did_first_visually_non_empty_paint_;
  }

  const std::u16string text_copied_to_clipboard() const {
    return text_copied_to_clipboard_;
  }

  const network::ResourceRequest& fetch_keepalive_request() const {
    return fetch_keepalive_request_;
  }

 private:
  GURL last_url_;
  int theme_color_change_calls_ = 0;
  std::optional<viz::VerticalScrollDirection> last_vertical_scroll_direction_;
  bool observed_did_first_visually_non_empty_paint_ = false;
  blink::mojom::CaptureHandleConfigPtr expected_capture_handle_config_;
  std::u16string text_copied_to_clipboard_;
  network::ResourceRequest fetch_keepalive_request_;
};

class MockWebContentsDelegate : public WebContentsDelegate {
 public:
  explicit MockWebContentsDelegate(
      blink::ProtocolHandlerSecurityLevel security_level =
          blink::ProtocolHandlerSecurityLevel::kStrict)
      : security_level_(security_level) {}
  MOCK_METHOD2(HandleContextMenu,
               bool(RenderFrameHost&, const ContextMenuParams&));
  MOCK_METHOD4(RegisterProtocolHandler,
               void(RenderFrameHost*, const std::string&, const GURL&, bool));
  MOCK_METHOD(void, NavigationStateChanged, (WebContents*, InvalidateTypes));
  MOCK_METHOD(bool,
              PreHandleGestureEvent,
              (WebContents*, const blink::WebGestureEvent&));
  MOCK_METHOD(bool,
              HandleKeyboardEvent,
              (WebContents*, const input::NativeWebKeyboardEvent&));
  blink::ProtocolHandlerSecurityLevel GetProtocolHandlerSecurityLevel(
      RenderFrameHost*) override {
    return security_level_;
  }

 private:
  blink::ProtocolHandlerSecurityLevel security_level_;
};

// Pretends to be a normal browser that receives toggles and transitions to/from
// a fullscreened state.
class FakeFullscreenDelegate : public WebContentsDelegate {
 public:
  FakeFullscreenDelegate() : fullscreened_contents_(nullptr) {}

  FakeFullscreenDelegate(const FakeFullscreenDelegate&) = delete;
  FakeFullscreenDelegate& operator=(const FakeFullscreenDelegate&) = delete;

  ~FakeFullscreenDelegate() override = default;

  void EnterFullscreenModeForTab(
      RenderFrameHost* requesting_frame,
      const blink::mojom::FullscreenOptions& options) override {
    fullscreened_contents_ = WebContents::FromRenderFrameHost(requesting_frame);
  }

  void ExitFullscreenModeForTab(WebContents* web_contents) override {
    fullscreened_contents_ = nullptr;
  }

  bool IsFullscreenForTabOrPending(const WebContents* web_contents) override {
    return fullscreened_contents_ && web_contents == fullscreened_contents_;
  }

 private:
  raw_ptr<WebContents> fullscreened_contents_;
};

class FakeWebContentsDelegate : public WebContentsDelegate {
 public:
  FakeWebContentsDelegate() = default;

  FakeWebContentsDelegate(const FakeWebContentsDelegate&) = delete;
  FakeWebContentsDelegate& operator=(const FakeWebContentsDelegate&) = delete;

  ~FakeWebContentsDelegate() override = default;

  void LoadingStateChanged(WebContents* source,
                           bool should_show_loading_ui) override {
    loading_state_changed_was_called_ = true;
  }

  bool loading_state_changed_was_called() const {
    return loading_state_changed_was_called_;
  }

 private:
  bool loading_state_changed_was_called_ = false;
};

class FakeImageDownloader : public blink::mojom::ImageDownloader {
 public:
  FakeImageDownloader() = default;
  ~FakeImageDownloader() override = default;

  void Init(service_manager::InterfaceProvider* interface_provider) {
    service_manager::InterfaceProvider::TestApi test_api(interface_provider);
    test_api.SetBinderForName(blink::mojom::ImageDownloader::Name_,
                              base::BindRepeating(&FakeImageDownloader::Bind,
                                                  base::Unretained(this)));
  }

  void DownloadImage(const GURL& url,
                     bool is_favicon,
                     const gfx::Size& preferred_size,
                     uint32_t max_bitmap_size,
                     bool bypass_cache,
                     DownloadImageCallback callback) override {
    if (!fake_response_data_per_url_.contains(url)) {
      // This could return a 404, but there is no test that currently relies on
      // it.
      return;
    }

    const FakeResponseData& response_data = fake_response_data_per_url_[url];
    std::move(callback).Run(/*http_status_code=*/200, response_data.bitmaps,
                            response_data.original_bitmap_sizes);
  }

  void DownloadImageFromAxNode(
      int32_t ax_node_id,
      const ::gfx::Size& preferred_size,
      uint32_t max_bitmap_size,
      bool bypass_cache,
      DownloadImageFromAxNodeCallback callback) override {
    if (!fake_response_data_per_ax_node_id_.contains(ax_node_id)) {
      // This could return a 404, but there is no test that currently relies on
      // it.
      return;
    }

    const FakeResponseData& response_data =
        fake_response_data_per_ax_node_id_[ax_node_id];
    std::move(callback).Run(/*http_status_code=*/0, response_data.bitmaps,
                            response_data.original_bitmap_sizes);
  }

  void SetFakeResponseData(
      const GURL& url,
      const std::vector<SkBitmap>& bitmaps,
      const std::vector<gfx::Size>& original_bitmap_sizes) {
    fake_response_data_per_url_[url] =
        FakeResponseData{bitmaps, original_bitmap_sizes};
  }

  void SetFakeResponseData(
      const int ax_node_id,
      const std::vector<SkBitmap>& bitmaps,
      const std::vector<gfx::Size>& original_bitmap_sizes) {
    fake_response_data_per_ax_node_id_[ax_node_id] =
        FakeResponseData{bitmaps, original_bitmap_sizes};
  }

 private:
  struct FakeResponseData {
    std::vector<SkBitmap> bitmaps;
    std::vector<gfx::Size> original_bitmap_sizes;
  };

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(mojo::PendingReceiver<blink::mojom::ImageDownloader>(
        std::move(handle)));
  }

  mojo::Receiver<blink::mojom::ImageDownloader> receiver_{this};
  std::map<GURL, FakeResponseData> fake_response_data_per_url_;
  std::map<int, FakeResponseData> fake_response_data_per_ax_node_id_;
};

class MockPageBroadcast : public TestPageBroadcast {
 public:
  using TestPageBroadcast::TestPageBroadcast;
  MOCK_METHOD(void,
              UpdateColorProviders,
              (const blink::ColorProviderColorMaps& color_provider_colors),
              (override));
};

class TestColorProviderSource : public ui::ColorProviderSource {
 public:
  TestColorProviderSource() = default;

  // ui::ColorProviderSource:
  const ui::ColorProvider* GetColorProvider() const override;
  ui::RendererColorMap GetRendererColorMap(
      ui::ColorProviderKey::ColorMode color_mode,
      ui::ColorProviderKey::ForcedColors forced_colors) const override;
  ui::ColorProviderKey GetColorProviderKey() const override;

  // Swaps the light and dark maps.
  void SwapMaps();

  void SetColorMode(ui::ColorProviderKey::ColorMode color_mode) {
    key_.color_mode = color_mode;
  }

 private:
  ui::ColorProvider provider_;
  ui::ColorProviderKey key_;
  ui::RendererColorMap light_colors_{
      {color::mojom::RendererColorId::kColorMenuBackground, SK_ColorWHITE}};
  ui::RendererColorMap dark_colors_{
      {color::mojom::RendererColorId::kColorMenuBackground, SK_ColorBLACK}};
  const ui::RendererColorMap system_colors_{
      {color::mojom::RendererColorId::kColorMenuBackground, SK_ColorCYAN}};
};

const ui::ColorProvider* TestColorProviderSource::GetColorProvider() const {
  return &provider_;
}

ui::RendererColorMap TestColorProviderSource::GetRendererColorMap(
    ui::ColorProviderKey::ColorMode color_mode,
    ui::ColorProviderKey::ForcedColors forced_colors) const {
  if (forced_colors == ui::ColorProviderKey::ForcedColors::kSystem) {
    return system_colors_;
  }
  return color_mode == ui::ColorProviderKey::ColorMode::kLight ? light_colors_
                                                               : dark_colors_;
}

ui::ColorProviderKey TestColorProviderSource::GetColorProviderKey() const {
  return key_;
}

void TestColorProviderSource::SwapMaps() {
  light_colors_.swap(dark_colors_);
}

class MockNetworkContext : public network::TestNetworkContext {
 public:
  explicit MockNetworkContext(
      mojo::PendingReceiver<network::mojom::NetworkContext> receiver)
      : receiver_(this, std::move(receiver)) {}
  MOCK_METHOD(
      void,
      NotifyExternalCacheHit,
      (const GURL&, const std::string&, const net::NetworkIsolationKey&, bool),
      (override));

 private:
  mojo::Receiver<network::mojom::NetworkContext> receiver_;
};

}  // namespace

namespace {

// Returns an off-the-record BrowserContext as the user BrowserContext of any
// frame.
class LearningTestUserContentBrowserClient : public TestContentBrowserClient {
 public:
  LearningTestUserContentBrowserClient() {
    browser_context_.set_is_off_the_record(true);
  }

  // ContentBrowserClient:
  BrowserContext* GetUserBrowserContext(WebContents& web_contents) override {
    return &browser_context_;
  }

 private:
  TestBrowserContext browser_context_;
};

}  // namespace

// Tests that IME learning uses the off-the-record state of the user
// BrowserContext, instead of that of the WebContents.
TEST_F(WebContentsImplTest, ShouldDoLearningUsesUserBrowserContext) {
  EXPECT_TRUE(contents()->ShouldDoLearning());

  LearningTestUserContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting browser_client_setting(&browser_client);
  EXPECT_FALSE(contents()->ShouldDoLearning());
}

TEST_F(WebContentsImplTest, SetMainFrameMimeType) {
  ASSERT_TRUE(controller().IsInitialNavigation());
  std::string mime = "text/html";
  main_test_rfh()->GetPage().SetContentsMimeType(mime);
  EXPECT_EQ(mime, contents()->GetContentsMimeType());
}

TEST_F(WebContentsImplTest, UpdateTitle) {
  FakeWebContentsDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);

  NavigationControllerImpl& cont =
      static_cast<NavigationControllerImpl&>(controller());
  cont.LoadURL(GURL(url::kAboutBlankURL), Referrer(), ui::PAGE_TRANSITION_TYPED,
               std::string());

  auto params = mojom::DidCommitProvisionalLoadParams::New();
  params->url = GURL(url::kAboutBlankURL);
  params->origin = url::Origin::Create(params->url);
  params->referrer = blink::mojom::Referrer::New();
  params->transition = ui::PAGE_TRANSITION_TYPED;
  params->should_update_history = false;
  params->did_create_new_entry = true;
  params->method = "GET";
  params->page_state = blink::PageState::CreateFromURL(params->url);
  params->document_sequence_number = 1;

  main_test_rfh()->SendNavigateWithParams(std::move(params),
                                          false /* was_within_same_document */);

  contents()->UpdateTitle(main_test_rfh(), u"    Lots O' Whitespace\n");
  // Make sure that title updates get stripped of whitespace.
  EXPECT_EQ(u"Lots O' Whitespace", contents()->GetTitle());
  EXPECT_FALSE(contents()->IsWaitingForResponse());
  EXPECT_TRUE(fake_delegate.loading_state_changed_was_called());

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, UpdateTitleBeforeFirstNavigation) {
  ASSERT_TRUE(controller().IsInitialNavigation());
  const std::u16string title = u"Initial Entry Title";
  contents()->UpdateTitle(main_test_rfh(), title);
  EXPECT_EQ(title, contents()->GetTitle());
}

TEST_F(WebContentsImplTest, UpdateTitleWhileFirstNavigationIsPending) {
  const GURL kGURL(GetWebUIURL("blah"));
  controller().LoadURL(kGURL, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  ASSERT_TRUE(!!controller().GetPendingEntry());
  const std::u16string title = u"Initial Entry Title";
  contents()->UpdateTitle(main_test_rfh(), title);
  EXPECT_EQ(title, contents()->GetTitle());
}

TEST_F(WebContentsImplTest, DontUsePendingEntryUrlAsTitle) {
  const GURL kGURL(GetWebUIURL("blah"));
  controller().LoadURL(kGURL, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  EXPECT_EQ(std::u16string(), contents()->GetTitle());
}

TEST_F(WebContentsImplTest, UpdateAndUseTitleFromFirstNavigationPendingEntry) {
  const GURL kGURL(GetWebUIURL("blah"));
  controller().LoadURL(kGURL, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);
  EXPECT_CALL(delegate,
              NavigationStateChanged(contents(), INVALIDATE_TYPE_TITLE));

  const std::u16string title = u"Initial Entry Title";
  contents()->UpdateTitleForEntry(controller().GetPendingEntry(), title);
  EXPECT_EQ(title, contents()->GetTitle());
}

TEST_F(WebContentsImplTest,
       UpdateAndDontUseTitleFromPendingEntryForSecondNavigation) {
  const GURL first_gurl("http://www.foo.com");
  const GURL second_gurl("http://www.bar.com");

  // Complete first navigation.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), first_gurl);
  std::u16string first_title = contents()->GetTitle();

  // Start second navigation.
  controller().LoadURL(second_gurl, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  // We shouldn't use the title of the second navigation's pending entry, even
  // after explicitly setting it - we only use the pending entry's title if it's
  // for the first navigation.
  contents()->UpdateTitleForEntry(controller().GetPendingEntry(), u"bar");
  EXPECT_EQ(contents()->GetTitle(), first_title);
}

// Stub out local frame mojo binding. Intercepts calls to EnableViewSourceMode
// and marks the message as received. This class attaches to the first
// RenderFrameHostImpl created.
class EnableViewSourceLocalFrame : public content::FakeLocalFrame,
                                   public WebContentsObserver {
 public:
  explicit EnableViewSourceLocalFrame(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void ReadyToCommitNavigation(NavigationHandle* navigation_handle) override {
    if (!initialized_) {
      initialized_ = true;
      Init(navigation_handle->GetRenderFrameHost()
               ->GetRemoteAssociatedInterfaces());
    }
  }

  void EnableViewSourceMode() final { enabled_view_source_ = true; }

  bool IsViewSourceModeEnabled() const { return enabled_view_source_; }

 private:
  bool enabled_view_source_ = false;
  bool initialized_ = false;
};

// Browser initiated navigations to view-source URLs of WebUI pages should work.
TEST_F(WebContentsImplTest, DirectNavigationToViewSourceWebUI) {
  const GURL kGURL("view-source:" + GetWebUIURLString("blah/"));
  // NavigationControllerImpl rewrites view-source URLs, simulating that here.
  const GURL kRewrittenURL(GetWebUIURL("blah"));

  EnableViewSourceLocalFrame local_frame(contents());
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), kGURL);

  // Did we get the expected message?
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(local_frame.IsViewSourceModeEnabled());

  // This is the virtual URL.
  EXPECT_EQ(
      kGURL,
      contents()->GetController().GetLastCommittedEntry()->GetVirtualURL());

  // The actual URL navigated to.
  EXPECT_EQ(kRewrittenURL,
            contents()->GetController().GetLastCommittedEntry()->GetURL());
}

// Test simple same-SiteInstance navigation.
TEST_F(WebContentsImplTest, SimpleNavigation) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  SiteInstance* instance1 = contents()->GetSiteInstance();
  EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());

  // Navigate until ready to commit.
  const GURL url("http://www.google.com");
  auto navigation =
      NavigationSimulator::CreateBrowserInitiated(url, contents());
  navigation->ReadyToCommit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(instance1, orig_rfh->GetSiteInstance());
  // Controller's pending entry will have a null site instance until we assign
  // it in Commit.
  EXPECT_EQ(nullptr, NavigationEntryImpl::FromNavigationEntry(
                         controller().GetVisibleEntry())
                         ->site_instance());

  navigation->Commit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());
  EXPECT_EQ(instance1, orig_rfh->GetSiteInstance());
  // Controller's entry should now have the SiteInstance, or else we won't be
  // able to find it later.
  EXPECT_EQ(instance1, NavigationEntryImpl::FromNavigationEntry(
                           controller().GetVisibleEntry())
                           ->site_instance());
}

// Test that we reject NavigateToEntry if the url is over kMaxURLChars.
TEST_F(WebContentsImplTest, NavigateToExcessivelyLongURL) {
  // Construct a URL that's kMaxURLChars + 1 long of all 'a's.
  const GURL url(
      std::string("http://example.org/").append(url::kMaxURLChars + 1, 'a'));

  controller().LoadURL(url, Referrer(), ui::PAGE_TRANSITION_GENERATED,
                       std::string());
  EXPECT_EQ(nullptr, controller().GetPendingEntry());
}

// Test that we reject NavigateToEntry if the url is invalid.
TEST_F(WebContentsImplTest, NavigateToInvalidURL) {
  // Invalid URLs should not trigger a navigation.
  const GURL invalid_url("view-source:http://example%00.com/");
  controller().LoadURL(invalid_url, Referrer(), ui::PAGE_TRANSITION_GENERATED,
                       std::string());
  EXPECT_EQ(nullptr, controller().GetPendingEntry());

  // Empty URLs are supported and should start a navigation.
  controller().LoadURL(GURL(), Referrer(), ui::PAGE_TRANSITION_GENERATED,
                       std::string());
  EXPECT_NE(nullptr, controller().GetPendingEntry());
}

// Test that we reject NavigateToEntry if the url is a renderer debug URL
// inside a view-source: URL. This verifies that the navigation is not allowed
// to proceed after the view-source: URL rewriting logic has run.
TEST_F(WebContentsImplTest, NavigateToViewSourceRendererDebugURL) {
  const GURL renderer_debug_url(blink::kChromeUIKillURL);
  const GURL view_source_debug_url("view-source:" + renderer_debug_url.spec());
  EXPECT_TRUE(blink::IsRendererDebugURL(renderer_debug_url));
  EXPECT_FALSE(blink::IsRendererDebugURL(view_source_debug_url));
  controller().LoadURL(view_source_debug_url, Referrer(),
                       ui::PAGE_TRANSITION_GENERATED, std::string());
  EXPECT_EQ(nullptr, controller().GetPendingEntry());
}

// Test that navigating across a site boundary creates a new RenderViewHost
// with a new SiteInstance.  Going back should do the same.
TEST_F(WebContentsImplTest, CrossSiteBoundaries) {
  // This test assumes no interaction with the back forward cache.
  // Similar coverage when BFCache is on can be found in
  // BackForwardCacheBrowserTest.NavigateBackForwardRepeatedly.
  contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  TestRenderFrameHost* orig_rfh = main_test_rfh();
  int orig_rvh_delete_count = 0;
  orig_rfh->GetRenderViewHost()->set_delete_counter(&orig_rvh_delete_count);
  SiteInstanceImpl* instance1 = contents()->GetSiteInstance();

  // Navigate to URL.  First URL should use first RenderViewHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Keep the number of active frames in orig_rfh's SiteInstanceGroup non-zero
  // so that orig_rfh doesn't get deleted when it gets swapped out.
  orig_rfh->GetSiteInstance()->group()->IncrementActiveFrameCount();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh->GetRenderViewHost(), contents()->GetRenderViewHost());
  EXPECT_EQ(url, contents()->GetLastCommittedURL());
  EXPECT_EQ(url, contents()->GetVisibleURL());

  // Navigate to new site
  const GURL url2("http://www.yahoo.com");
  auto new_site_navigation =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  new_site_navigation->ReadyToCommit();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(url, contents()->GetLastCommittedURL());
  EXPECT_EQ(url2, contents()->GetVisibleURL());
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  EXPECT_TRUE(pending_rfh->GetLastCommittedURL().is_empty());
  int pending_rvh_delete_count = 0;
  pending_rfh->GetRenderViewHost()->set_delete_counter(
      &pending_rvh_delete_count);

  // DidNavigate from the pending page.
  new_site_navigation->Commit();
  SiteInstanceImpl* instance2 = contents()->GetSiteInstance();

  // Keep the number of active frames in pending_rfh's SiteInstanceGroup
  // non-zero so that orig_rfh doesn't get deleted when it gets
  // swapped out.
  pending_rfh->GetSiteInstance()->group()->IncrementActiveFrameCount();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(pending_rfh, main_test_rfh());
  EXPECT_EQ(url2, contents()->GetLastCommittedURL());
  EXPECT_EQ(url2, contents()->GetVisibleURL());
  EXPECT_NE(instance1, instance2);
  EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());
  // We keep a proxy for the original RFH's SiteInstanceGroup.
  EXPECT_TRUE(contents()
                  ->GetPrimaryMainFrame()
                  ->browsing_context_state()
                  ->GetRenderFrameProxyHost(instance1->group()));
  EXPECT_EQ(orig_rvh_delete_count, 0);

  // Going back should switch SiteInstances again.  The first SiteInstance is
  // stored in the NavigationEntry, so it should be the same as at the start.
  // We should use the same RFH as before, swapping it back in.
  auto back_navigation = NavigationSimulator::CreateHistoryNavigation(
      -1, contents(), false /* is_renderer_initiated */);
  back_navigation->ReadyToCommit();
  TestRenderFrameHost* goback_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());

  // DidNavigate from the back action.
  back_navigation->Commit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(goback_rfh, main_test_rfh());
  EXPECT_EQ(url, contents()->GetLastCommittedURL());
  EXPECT_EQ(url, contents()->GetVisibleURL());
  EXPECT_EQ(instance1, contents()->GetSiteInstance());
  // There should be a proxy for the pending RFH SiteInstance.
  EXPECT_TRUE(contents()
                  ->GetPrimaryMainFrame()
                  ->browsing_context_state()
                  ->GetRenderFrameProxyHost(instance2->group()));
  EXPECT_EQ(pending_rvh_delete_count, 0);

  // Close contents and ensure RVHs are deleted.
  DeleteContents();
  EXPECT_EQ(orig_rvh_delete_count, 1);
  EXPECT_EQ(pending_rvh_delete_count, 1);
}

// Test that navigating across a site boundary after a crash creates a new
// RFH without requiring a cross-site transition (i.e., PENDING state).
// TODO(crbug.com/375057184): Determine why this test crashes on Android and
// re-enable it.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_CrossSiteBoundariesAfterCrash \
  DISABLED_CrossSiteBoundariesAfterCrash
#else
#define MAYBE_CrossSiteBoundariesAfterCrash CrossSiteBoundariesAfterCrash
#endif
TEST_F(WebContentsImplTest, MAYBE_CrossSiteBoundariesAfterCrash) {
  // Ensure that the cross-site transition will also be cross-process on
  // Android.
  IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());

  TestRenderFrameHost* orig_rfh = main_test_rfh();

  int orig_rvh_delete_count = 0;
  orig_rfh->GetRenderViewHost()->set_delete_counter(&orig_rvh_delete_count);
  SiteInstance* instance1 = contents()->GetSiteInstance();

  // Navigate to URL.  First URL should use first RenderViewHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh->GetRenderViewHost(), contents()->GetRenderViewHost());

  // Simulate a renderer crash.
  EXPECT_TRUE(orig_rfh->IsRenderFrameLive());
  orig_rfh->GetProcess()->SimulateCrash();
  EXPECT_FALSE(orig_rfh->IsRenderFrameLive());

  // Start navigating to a new site. We should not go into PENDING.
  const GURL url2("http://www.yahoo.com");
  auto navigation_to_url2 =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  navigation_to_url2->ReadyToCommit();

  TestRenderFrameHost* new_rfh = main_test_rfh();
  if (ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    EXPECT_TRUE(contents()->CrossProcessNavigationPending());
    EXPECT_NE(nullptr, contents()->GetSpeculativePrimaryMainFrame());
    EXPECT_EQ(orig_rfh, new_rfh);
    EXPECT_EQ(orig_rvh_delete_count, 0);
  } else {
    EXPECT_FALSE(contents()->CrossProcessNavigationPending());
    EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());
    EXPECT_NE(orig_rfh, new_rfh);
    EXPECT_EQ(orig_rvh_delete_count, 1);
  }

  navigation_to_url2->Commit();
  SiteInstance* instance2 = contents()->GetSiteInstance();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  if (ShouldSkipEarlyCommitPendingForCrashedFrame()) {
    EXPECT_NE(new_rfh, main_rfh());
  } else {
    EXPECT_EQ(new_rfh, main_rfh());
  }
  EXPECT_NE(instance1, instance2);
  EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());

  // Close contents and ensure RVHs are deleted.
  DeleteContents();
  EXPECT_EQ(orig_rvh_delete_count, 1);
}

// Test that opening a new contents in the same SiteInstance and then navigating
// both contentses to a new site will place both contentses in a single
// SiteInstance.
TEST_F(WebContentsImplTest, NavigateTwoTabsCrossSite) {
  SiteInstance* instance1 = contents()->GetSiteInstance();

  // Navigate to URL.  First URL should use first RenderViewHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Open a new contents with the same SiteInstance, navigated to the same site.
  std::unique_ptr<TestWebContents> contents2(
      TestWebContents::Create(browser_context(), instance1));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents2.get(), url);
  EXPECT_EQ(instance1, contents2->GetSiteInstance());

  // Navigate first contents to a new site.
  const GURL url2a = isolated_cross_site_url();
  auto navigation1 =
      NavigationSimulator::CreateBrowserInitiated(url2a, contents());
  navigation1->SetTransition(ui::PAGE_TRANSITION_LINK);
  navigation1->ReadyToCommit();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  navigation1->Commit();
  SiteInstance* instance2a = contents()->GetSiteInstance();
  EXPECT_NE(instance1, instance2a);

  // Navigate second contents to the same site as the first tab.
  const GURL url2b = isolated_cross_site_url().Resolve("/foo");
  auto navigation2 =
      NavigationSimulator::CreateBrowserInitiated(url2b, contents2.get());
  navigation2->SetTransition(ui::PAGE_TRANSITION_LINK);
  navigation2->ReadyToCommit();
  EXPECT_TRUE(contents2->CrossProcessNavigationPending());

  // NOTE(creis): We used to be in danger of showing a crash page here if the
  // second contents hadn't navigated somewhere first (bug 1145430).  That case
  // is now covered by the CrossSiteBoundariesAfterCrash test.
  navigation2->Commit();
  SiteInstance* instance2b = contents2->GetSiteInstance();
  EXPECT_NE(instance1, instance2b);

  // Both contentses should now be in the same SiteInstance.
  EXPECT_EQ(instance2a, instance2b);
}

// The embedder can request sites for certain urls not be be assigned to the
// SiteInstance by adding their schemes as empty document schemes,
// allowing to reuse the renderer backing certain chrome urls for subsequent
// navigation. The test verifies that the override is honored.
TEST_F(WebContentsImplTest, NavigateFromSitelessUrl) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  SiteInstanceImpl* orig_instance = contents()->GetSiteInstance();

  // Navigate to an URL that will not assign a new SiteInstance.
  // The url also needs to be defined with an empty scheme.
  url::ScopedSchemeRegistryForTests scheme_registry;
  url::AddEmptyDocumentScheme("non-site-url");
  const GURL native_url("non-site-url://stuffandthings");
  EXPECT_FALSE(SiteInstance::ShouldAssignSiteForURL(native_url));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), native_url);

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());
  EXPECT_EQ(native_url, contents()->GetLastCommittedURL());
  EXPECT_EQ(native_url, contents()->GetVisibleURL());
  EXPECT_EQ(orig_instance, contents()->GetSiteInstance());
  EXPECT_EQ(GURL(), contents()
                        ->GetSiteInstance()
                        ->GetSecurityPrincipal()
                        .GetDeprecatedSiteURL());
  EXPECT_FALSE(orig_instance->HasSite());

  // Navigate to new site (should keep same site instance, but might change
  // RenderFrameHosts).
  const GURL url("http://www.google.com");
  auto navigation1 =
      NavigationSimulator::CreateBrowserInitiated(url, contents());
  navigation1->ReadyToCommit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(native_url, contents()->GetLastCommittedURL());
  EXPECT_EQ(url, contents()->GetVisibleURL());
  EXPECT_EQ(ShouldCreateNewHostForAllFrames(),
            !!contents()->GetSpeculativePrimaryMainFrame());
  navigation1->Commit();

  // The first entry's SiteInstance should be reset to a new, related one. This
  // prevents wrongly detecting a SiteInstance mismatch when returning to it
  // later.
  SiteInstanceImpl* prev_entry_instance = contents()
                                              ->GetController()
                                              .GetEntryAtIndex(0)
                                              ->root_node()
                                              ->frame_entry->site_instance();
  EXPECT_NE(prev_entry_instance, orig_instance);
  EXPECT_TRUE(orig_instance->IsRelatedSiteInstance(prev_entry_instance));
  EXPECT_FALSE(prev_entry_instance->HasSite());

  SiteInstanceImpl* curr_entry_instance = contents()
                                              ->GetController()
                                              .GetEntryAtIndex(1)
                                              ->root_node()
                                              ->frame_entry->site_instance();
  EXPECT_EQ(curr_entry_instance, orig_instance);
  // Keep the number of active frames in the current RFH's SiteInstanceGroup
  // non-zero so that the RFH doesn't get deleted when it gets
  // swapped out.
  main_test_rfh()->GetSiteInstance()->group()->IncrementActiveFrameCount();

  EXPECT_EQ(orig_instance, contents()->GetSiteInstance());
  if (AreStrictSiteInstancesEnabled()) {
    EXPECT_EQ("google.com",
              contents()->GetSiteInstance()->GetSecurityPrincipal().GetHost());
  } else {
    // Verify that the empty SiteInstance gets converted into a default
    // SiteInstance because |url| does not require a dedicated process.
    EXPECT_TRUE(contents()->GetSiteInstance()->IsDefaultSiteInstance());
  }
  EXPECT_EQ(url, contents()->GetLastCommittedURL());

  // Navigate to another new site (should create a new site instance).
  const GURL url2 = isolated_cross_site_url();
  auto navigation2 =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  navigation2->ReadyToCommit();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(url, contents()->GetLastCommittedURL());
  EXPECT_EQ(url2, contents()->GetVisibleURL());
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  // DidNavigate from the pending page.
  navigation2->Commit();
  SiteInstance* new_instance = contents()->GetSiteInstance();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(pending_rfh, main_test_rfh());
  EXPECT_EQ(url2, contents()->GetLastCommittedURL());
  EXPECT_EQ(url2, contents()->GetVisibleURL());
  EXPECT_NE(new_instance, orig_instance);
  EXPECT_FALSE(contents()->GetSpeculativePrimaryMainFrame());
}

// Regression test for http://crbug.com/386542 - variation of
// NavigateFromSitelessUrl in which the original navigation is a session
// restore.
TEST_F(WebContentsImplTest, NavigateFromRestoredSitelessUrl) {
  SiteInstanceImpl* orig_instance = contents()->GetSiteInstance();

  // Restore a navigation entry for URL that should not assign site to the
  // SiteInstance. The url also needs to be defined with an empty scheme.
  url::ScopedSchemeRegistryForTests scheme_registry;
  url::AddEmptyDocumentScheme("non-site-url");
  const GURL native_url("non-site-url://stuffandthings");
  EXPECT_FALSE(SiteInstance::ShouldAssignSiteForURL(native_url));
  std::vector<std::unique_ptr<NavigationEntry>> entries;
  std::unique_ptr<NavigationEntry> new_entry =
      NavigationController::CreateNavigationEntry(
          native_url, Referrer(), /* initiator_origin= */ std::nullopt,
          /* initiator_base_url= */ std::nullopt, ui::PAGE_TRANSITION_LINK,
          false, std::string(), browser_context(),
          nullptr /* blob_url_loader_factory */);
  entries.push_back(std::move(new_entry));
  controller().Restore(0, RestoreType::kRestored, &entries);
  ASSERT_EQ(0u, entries.size());
  ASSERT_EQ(1, controller().GetEntryCount());

  EXPECT_TRUE(controller().NeedsReload());
  controller().LoadIfNecessary();
  auto navigation = NavigationSimulator::CreateFromPending(controller());
  navigation->Commit();

  EXPECT_EQ(orig_instance, contents()->GetSiteInstance());
  EXPECT_EQ(GURL(), contents()
                        ->GetSiteInstance()
                        ->GetSecurityPrincipal()
                        .GetDeprecatedSiteURL());
  EXPECT_FALSE(orig_instance->HasSite());

  // Navigate to a regular site and verify that the SiteInstance was kept.
  const GURL url("http://www.google.com");
  EXPECT_TRUE(SiteInstance::ShouldAssignSiteForURL(url));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_EQ(orig_instance, contents()->GetSiteInstance());

  // Cleanup.
  DeleteContents();
}

// Complement for NavigateFromRestoredSitelessUrl, verifying that when a regular
// tab is restored, the SiteInstance will change upon navigation.
TEST_F(WebContentsImplTest, NavigateFromRestoredRegularUrl) {
  SiteInstanceImpl* orig_instance = contents()->GetSiteInstance();

  // Restore a navigation entry for a regular URL with non-empty scheme, where
  // ShouldAssignSiteForUrl returns true.
  const GURL regular_url("http://www.yahoo.com");
  EXPECT_TRUE(SiteInstance::ShouldAssignSiteForURL(regular_url));
  std::vector<std::unique_ptr<NavigationEntry>> entries;
  std::unique_ptr<NavigationEntry> new_entry =
      NavigationController::CreateNavigationEntry(
          regular_url, Referrer(), /* initiator_origin= */ std::nullopt,
          /* initiator_base_url= */ std::nullopt, ui::PAGE_TRANSITION_LINK,
          false, std::string(), browser_context(),
          nullptr /* blob_url_loader_factory */);
  entries.push_back(std::move(new_entry));
  controller().Restore(0, RestoreType::kRestored, &entries);
  ASSERT_EQ(0u, entries.size());

  ASSERT_EQ(1, controller().GetEntryCount());
  EXPECT_TRUE(controller().NeedsReload());
  controller().LoadIfNecessary();
  auto navigation = NavigationSimulator::CreateFromPending(controller());
  navigation->Commit();

  EXPECT_EQ(orig_instance, contents()->GetSiteInstance());
  EXPECT_TRUE(orig_instance->HasSite());
  EXPECT_EQ(!AreStrictSiteInstancesEnabled(),
            orig_instance->IsDefaultSiteInstance());

  // Navigate to another site and verify that a new SiteInstance was created.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  if (AreStrictSiteInstancesEnabled()) {
    EXPECT_NE(orig_instance, contents()->GetSiteInstance());
  } else {
    // Verify this remains the default SiteInstance since |url| does
    // not require a dedicated process.
    EXPECT_TRUE(contents()->GetSiteInstance()->IsDefaultSiteInstance());

    // Navigate to a URL that does require a dedicated process and verify that
    // the SiteInstance changes.
    NavigationSimulator::NavigateAndCommitFromBrowser(
        contents(), isolated_cross_site_url());
    EXPECT_NE(orig_instance, contents()->GetSiteInstance());
  }

  // Cleanup.
  DeleteContents();
}

// Test that we can find an opener RVH even if it's pending.
// http://crbug.com/176252.
TEST_F(WebContentsImplTest, FindOpenerRVHWhenPending) {
  // Navigate to a URL.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Start to navigate first tab to a new site, so that it has a pending RVH.
  const GURL url2("http://www.yahoo.com");
  auto navigation =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  navigation->ReadyToCommit();
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  SiteInstanceImpl* instance = pending_rfh->GetSiteInstance();

  // While it is still pending, simulate opening a new tab with the first tab
  // as its opener.  This will call CreateOpenerProxies on the opener to ensure
  // that an RVH exists.
  std::unique_ptr<TestWebContents> popup(
      TestWebContents::Create(browser_context(), instance));
  popup->SetOpener(contents());
  contents()->GetRenderManager()->CreateOpenerProxies(
      instance->group(), /*skip_this_node=*/nullptr,
      pending_rfh->browsing_context_state(),
      /*navigation_metrics_token=*/std::nullopt);

  // If swapped out is forbidden, a new proxy should be created for the opener
  // in the group |instance| belongs to, and we should ensure that its routing
  // ID is returned here. Otherwise, we should find the pending RFH and not
  // create a new proxy.
  auto opener_frame_token =
      popup->GetRenderManager()->GetOpenerFrameToken(instance->group());
  RenderFrameProxyHost* proxy =
      contents()
          ->GetRenderManager()
          ->current_frame_host()
          ->browsing_context_state()
          ->GetRenderFrameProxyHost(instance->group());
  EXPECT_TRUE(proxy);
  EXPECT_EQ(*opener_frame_token, proxy->GetFrameToken());

  // Ensure that committing the navigation removes the proxy.
  navigation->Commit();
  EXPECT_FALSE(contents()
                   ->GetPrimaryMainFrame()
                   ->browsing_context_state()
                   ->GetRenderFrameProxyHost(instance->group()));
}

// Tests that WebContentsImpl uses the current URL, not the SiteInstance's site,
// to determine whether a navigation is cross-site.
TEST_F(WebContentsImplTest, CrossSiteComparesAgainstCurrentPage) {
  // The assumptions this test makes aren't valid with --site-per-process.  For
  // example, a cross-site URL won't ever commit in the old RFH.  The test also
  // assumes that aggressive BrowsingInstance swapping (even on
  // renderer-initiated navigations) is disabled.
  if (AreAllSitesIsolatedForTesting() ||
      CanCrossSiteNavigationsProactivelySwapBrowsingInstances()) {
    return;
  }

  TestRenderFrameHost* orig_rfh = main_test_rfh();
  SiteInstanceImpl* instance1 = contents()->GetSiteInstance();

  const GURL url("http://www.google.com");

  // Navigate to URL.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Open a related contents to a second site.
  std::unique_ptr<TestWebContents> contents2(
      TestWebContents::Create(browser_context(), instance1));
  const GURL url2("http://www.yahoo.com");
  auto navigation =
      NavigationSimulator::CreateBrowserInitiated(url2, contents2.get());
  navigation->ReadyToCommit();

  // The first RVH in contents2 isn't live yet, so we shortcut the cross site
  // pending.
  EXPECT_FALSE(contents2->CrossProcessNavigationPending());
  navigation->Commit();
  SiteInstance* instance2 = contents2->GetSiteInstance();
  // With default SiteInstances, navigations in both tabs should
  // share the same default SiteInstance, since neither requires a dedicated
  // process.
  EXPECT_EQ(instance1, instance2);
  EXPECT_TRUE(instance1->IsDefaultSiteInstance());
  EXPECT_FALSE(contents2->CrossProcessNavigationPending());

  // Simulate a link click in first contents to second site.  This doesn't
  // switch SiteInstances and stays in the default SiteInstance.
  NavigationSimulator::NavigateAndCommitFromDocument(url2, orig_rfh);
  SiteInstance* instance3 = contents()->GetSiteInstance();
  EXPECT_EQ(instance1, instance3);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());

  // Navigate same-site.  This also stays in the default SiteInstance.
  const GURL url3("http://mail.yahoo.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url3);
  SiteInstance* instance4 = contents()->GetSiteInstance();
  EXPECT_EQ(instance1, instance4);
}

// Test that the onbeforeunload and onunload handlers run when navigating
// across site boundaries.
TEST_F(WebContentsImplTest, CrossSiteUnloadHandlers) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  SiteInstance* instance1 = contents()->GetSiteInstance();

  // Navigate to URL.  First URL should use first RenderViewHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Navigate to new site, but simulate an onbeforeunload denial.
  const GURL url2("http://www.yahoo.com");
  orig_rfh->SuddenTerminationDisablerChanged(
      true, blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler);
  // Put a user gesture on the frame to wait for the beforeunload event to
  // complete.
  orig_rfh->ActivateUserActivation(
      blink::mojom::UserActivationNotificationType::kTest,
      /*sticky_only=*/true);
  controller().LoadURL(url2, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  EXPECT_TRUE(orig_rfh->is_waiting_for_beforeunload_completion());
  orig_rfh->SimulateBeforeUnloadCompleted(false);
  EXPECT_FALSE(orig_rfh->is_waiting_for_beforeunload_completion());
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Navigate again, but simulate an onbeforeunload approval.
  controller().LoadURL(url2, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  EXPECT_TRUE(orig_rfh->is_waiting_for_beforeunload_completion());
  auto navigation =
      NavigationSimulator::CreateFromPending(contents()->GetController());
  navigation->ReadyToCommit();
  EXPECT_FALSE(orig_rfh->is_waiting_for_beforeunload_completion());
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();

  // DidNavigate from the pending page.
  navigation->Commit();
  SiteInstance* instance2 = contents()->GetSiteInstance();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(pending_rfh, main_test_rfh());
  EXPECT_NE(instance1, instance2);
  EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());
}

// Test that during a slow cross-site navigation, the original renderer can
// navigate to a different URL and have it displayed, canceling the slow
// navigation.
TEST_F(WebContentsImplTest, CrossSiteNavigationPreempted) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  SiteInstance* instance1 = contents()->GetSiteInstance();

  // Navigate to URL.  First URL should use first RenderFrameHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Navigate to new site.
  const GURL url2("http://www.yahoo.com");
  orig_rfh->SuddenTerminationDisablerChanged(
      true, blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler);
  // Put a user gesture on the frame to wait for the beforeunload event to
  // complete.
  orig_rfh->ActivateUserActivation(
      blink::mojom::UserActivationNotificationType::kTest,
      /*sticky_only=*/true);
  controller().LoadURL(url2, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());
  EXPECT_TRUE(orig_rfh->is_waiting_for_beforeunload_completion());
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());

  // Suppose the original renderer navigates before the new one is ready.
  const GURL url3("http://www.google.com/foo");
  NavigationSimulator::NavigateAndCommitFromDocument(url3, orig_rfh);

  // Verify that the pending navigation is cancelled.
  SiteInstance* instance2 = contents()->GetSiteInstance();
  if (CanSameSiteMainFrameNavigationsChangeRenderFrameHosts()) {
    // If same-site ProactivelySwapBrowsingInstance or main-frame RenderDocument
    // is enabled, the RFH should change.
    EXPECT_NE(orig_rfh, main_test_rfh());
  } else {
    EXPECT_EQ(orig_rfh, main_test_rfh());
  }
  if (CanSameSiteMainFrameNavigationsChangeSiteInstances()) {
    // When ProactivelySwapBrowsingInstance is enabled on same-site navigations,
    // the SiteInstance will change.
    EXPECT_NE(instance1, instance2);
  } else {
    EXPECT_EQ(instance1, instance2);
  }
  EXPECT_FALSE(main_test_rfh()->is_waiting_for_beforeunload_completion());
  EXPECT_EQ(main_test_rfh()->GetLastCommittedURL(), url3);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(nullptr, contents()->GetSpeculativePrimaryMainFrame());
}

// Tests that if we go back twice (same-site then cross-site), and the cross-
// site RFH commits first, we ignore the now-swapped-out RFH's commit.
TEST_F(WebContentsImplTest, CrossSiteNavigationBackOldNavigationIgnored) {
  // The test assumes the previous page gets deleted after navigation. Disable
  // back/forward cache to ensure that it doesn't get preserved in the cache.
  DisableBackForwardCacheForTesting(contents(),
                                    BackForwardCache::TEST_REQUIRES_NO_CACHING);

  // This test assumes no interaction with the back/forward cache. Indeed, it
  // isn't possible to perform the second back navigation in between the
  // ReadyToCommit and Commit of the first back/forward cache one. Both steps
  // are combined with it, nothing can happen in between.
  contents()->GetController().GetBackForwardCache().DisableForTesting(
      BackForwardCache::TEST_REQUIRES_NO_CACHING);

  // Start with a web ui page, which gets a new RFH with WebUI bindings.
  GURL url1(std::string(kChromeUIScheme) + "://" +
            std::string(kChromeUIGpuHost));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url1);
  TestRenderFrameHost* webui_rfh = main_test_rfh();
  NavigationEntry* entry1 = controller().GetLastCommittedEntry();
  SiteInstance* instance1 = contents()->GetSiteInstance();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(url1, entry1->GetURL());
  EXPECT_EQ(instance1,
            NavigationEntryImpl::FromNavigationEntry(entry1)->site_instance());
  EXPECT_TRUE(webui_rfh->GetEnabledBindings().Has(BindingsPolicyValue::kWebUi));

  // Navigate to new site.
  const GURL url2("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url2);
  TestRenderFrameHost* google_rfh = main_test_rfh();
  NavigationEntry* entry2 = controller().GetLastCommittedEntry();
  SiteInstance* instance2 = contents()->GetSiteInstance();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_NE(instance1, instance2);
  EXPECT_FALSE(contents()->GetSpeculativePrimaryMainFrame());
  EXPECT_EQ(url2, entry2->GetURL());
  EXPECT_EQ(instance2,
            NavigationEntryImpl::FromNavigationEntry(entry2)->site_instance());
  EXPECT_FALSE(
      google_rfh->GetEnabledBindings().Has(BindingsPolicyValue::kWebUi));

  // Navigate to third page on same site.
  const GURL url3("http://google.com/foo");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url3);
  NavigationEntry* entry3 = controller().GetLastCommittedEntry();
  SiteInstance* instance3 = contents()->GetSiteInstance();

  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  if (ShouldCreateNewHostForAllFrames()) {
    // If main-frame RenderDocument is enabled, the RFH should change.
    EXPECT_NE(google_rfh, main_test_rfh());
    google_rfh = main_test_rfh();
  } else {
    EXPECT_EQ(google_rfh, main_test_rfh());
  }

  EXPECT_FALSE(contents()->GetSpeculativePrimaryMainFrame());
  EXPECT_EQ(url3, entry3->GetURL());
  EXPECT_EQ(instance3,
            NavigationEntryImpl::FromNavigationEntry(entry3)->site_instance());

  // Go back within the site.
  auto back_navigation1 = NavigationSimulator::CreateHistoryNavigation(
      -1, contents(), false /* is_renderer_initiated */);
  back_navigation1->Start();
  EXPECT_EQ(entry2, controller().GetPendingEntry());

  // Before that commits, go back again.
  auto back_navigation2 = NavigationSimulatorImpl::CreateHistoryNavigation(
      -1, contents(), false /* is_renderer_initiated */);
  back_navigation2->set_drop_unload_ack(true);
  back_navigation2->ReadyToCommit();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  EXPECT_TRUE(contents()->GetSpeculativePrimaryMainFrame());
  EXPECT_EQ(entry1, controller().GetPendingEntry());
  webui_rfh = contents()->GetSpeculativePrimaryMainFrame();

  // DidNavigate from the second back.
  // Note that the process in instance1 is gone at this point, but we will
  // still use instance1 and entry1 because IsSuitableForUrlInfo will return
  // true when there is no process and the site URL matches.
  back_navigation2->Commit();

  // That should have landed us on the first entry.
  EXPECT_EQ(entry1, controller().GetLastCommittedEntry());

  // When the second back commits, it should be ignored.
  google_rfh->SendNavigateWithTransition(0, false, url2,
                                         ui::PAGE_TRANSITION_TYPED);
  EXPECT_EQ(entry1, controller().GetLastCommittedEntry());

  // The newly created process for url1 should be locked to chrome://gpu.
  RenderProcessHost* new_process =
      contents()->GetPrimaryMainFrame()->GetProcess();
  auto* policy = content::ChildProcessSecurityPolicy::GetInstance();
  EXPECT_TRUE(policy->CanAccessDataForOrigin(new_process->GetDeprecatedID(),
                                             url::Origin::Create(url1)));
  EXPECT_FALSE(policy->CanAccessDataForOrigin(new_process->GetDeprecatedID(),
                                              url::Origin::Create(url2)));
}

// Test that during a slow cross-site navigation, a sub-frame navigation in the
// original renderer will not cancel the slow navigation (bug 42029).
TEST_F(WebContentsImplTest, CrossSiteNavigationNotPreemptedByFrame) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();

  // Navigate to URL.  First URL should use the original RenderFrameHost.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Start navigating to new site.
  const GURL url2("http://www.yahoo.com");
  orig_rfh->SuddenTerminationDisablerChanged(
      true, blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler);
  // Put a user gesture on the frame to wait for the beforeunload event to
  // complete.
  orig_rfh->ActivateUserActivation(
      blink::mojom::UserActivationNotificationType::kTest,
      /*sticky_only=*/true);
  controller().LoadURL(url2, Referrer(), ui::PAGE_TRANSITION_TYPED,
                       std::string());

  // Simulate a sub-frame navigation arriving and ensure the RVH is still
  // waiting for a before unload response.
  TestRenderFrameHost* child_rfh = orig_rfh->AppendChild("subframe");
  child_rfh->SendNavigateWithTransition(0, false,
                                        GURL("http://google.com/frame"),
                                        ui::PAGE_TRANSITION_AUTO_SUBFRAME);
  EXPECT_TRUE(orig_rfh->is_waiting_for_beforeunload_completion());

  // Now simulate the onbeforeunload approval and verify the navigation is
  // not canceled.
  orig_rfh->PrepareForCommit();
  EXPECT_FALSE(orig_rfh->is_waiting_for_beforeunload_completion());
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
}

// Test that a cross-site navigation is not preempted if the previous
// renderer sends a FrameNavigate message just before being told to stop.
// We should only preempt the cross-site navigation if the previous renderer
// has started a new navigation. See http://crbug.com/79176.
TEST_F(WebContentsImplTest, CrossSiteNotPreemptedDuringBeforeUnload) {
  const GURL kUrl("http://foo");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), kUrl);

  // First, make a non-user initiated same-site navigation.
  const GURL kSameSiteUrl("http://foo/1");
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  // When ProactivelySwapBrowsingInstance or RenderDocument is enabled on
  // same-site main frame navigations, the same-site navigation below will
  // create a speculative RFH that will be overwritten when the cross-site
  // navigation starts, finishing the same-site navigation, so the scenario in
  // this test cannot be tested. We should disable same-site proactive
  // BrowsingInstance for |orig_rfh| before continuing, and skip this test if
  // RenderDocument is enabled.
  if (ShouldCreateNewHostForAllFrames()) {
    GTEST_SKIP();
  }
  DisableProactiveBrowsingInstanceSwapFor(orig_rfh);
  // This test assumes a beforeunload handler is present.
  orig_rfh->SuddenTerminationDisablerChanged(
      true, blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler);
  // Put a user gesture on the frame to wait for the beforeunload event to
  // complete.
  orig_rfh->ActivateUserActivation(
      blink::mojom::UserActivationNotificationType::kTest,
      /*sticky_only=*/true);
  auto same_site_navigation = NavigationSimulator::CreateRendererInitiated(
      kSameSiteUrl, main_test_rfh());
  same_site_navigation->SetHasUserGesture(false);
  same_site_navigation->ReadyToCommit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());

  // Navigate to a new site, with the beforeunload request in flight.
  const GURL kCrossSiteUrl("http://www.yahoo.com");
  auto cross_site_navigation = NavigationSimulatorImpl::CreateBrowserInitiated(
      kCrossSiteUrl, contents());
  cross_site_navigation->set_block_invoking_before_unload_completed_callback(
      true);
  cross_site_navigation->Start();
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  EXPECT_TRUE(orig_rfh->is_waiting_for_beforeunload_completion());
  EXPECT_NE(orig_rfh, pending_rfh);

  // Suppose the first navigation tries to commit now, with a
  // blink::mojom::LocalFrame::StopLoading() in flight. This should not cancel
  // the pending navigation, but it should act as if the beforeunload completion
  // callback had been invoked.
  same_site_navigation->Commit();
  EXPECT_TRUE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());
  EXPECT_FALSE(orig_rfh->is_waiting_for_beforeunload_completion());
  // It should commit.
  ASSERT_EQ(2, controller().GetEntryCount());
  EXPECT_EQ(kSameSiteUrl, controller().GetLastCommittedEntry()->GetURL());

  // The pending navigation should be able to commit successfully.
  cross_site_navigation->Commit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(pending_rfh, main_test_rfh());
  EXPECT_EQ(3, controller().GetEntryCount());
}

// Test that NavigationEntries have the correct page state after going
// forward and back.  Prevents regression for bug 1116137.
TEST_F(WebContentsImplTest, NavigationEntryContentState) {
  // Navigate to URL.  Before the navigation finishes, there should be only the
  // initial NavigationEntry.
  const GURL url("http://www.google.com");
  auto navigation =
      NavigationSimulator::CreateBrowserInitiated(url, contents());
  navigation->ReadyToCommit();
  NavigationEntry* entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(!entry || entry->IsInitialEntry());

  // Committed entry should have page state.
  navigation->Commit();
  entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(entry->GetPageState().IsValid());

  // Navigate to same site.
  const GURL url2("http://images.google.com");
  auto navigation2 =
      NavigationSimulator::CreateBrowserInitiated(url2, contents());
  navigation2->ReadyToCommit();
  entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(entry->GetPageState().IsValid());

  // Committed entry should have page state.
  navigation2->Commit();
  entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(entry->GetPageState().IsValid());

  // Now go back.  Committed entry should still have page state.
  NavigationSimulator::GoBack(contents());
  entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(entry->GetPageState().IsValid());
}

// Test that NavigationEntries have the correct page state and SiteInstance
// state after opening a new window to about:blank.  Prevents regression for
// bugs b/1116137 and http://crbug.com/111975.
TEST_F(WebContentsImplTest, NavigationEntryContentStateNewWindow) {
  // Navigate to about:blank.
  const GURL url(url::kAboutBlankURL);
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Should have a page state here.
  NavigationEntry* entry = controller().GetLastCommittedEntry();
  EXPECT_TRUE(entry->GetPageState().IsValid());

  // The SiteInstance should be available for other navigations to use.
  NavigationEntryImpl* entry_impl =
      NavigationEntryImpl::FromNavigationEntry(entry);
  EXPECT_FALSE(entry_impl->site_instance()->HasSite());
  auto site_instance_id = entry_impl->site_instance()->GetId();

  // Navigating to a normal page should not cause a process swap.
  const GURL new_url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), new_url);

  NavigationEntryImpl* entry_impl2 = NavigationEntryImpl::FromNavigationEntry(
      controller().GetLastCommittedEntry());
  EXPECT_EQ(site_instance_id, entry_impl2->site_instance()->GetId());
  EXPECT_TRUE(entry_impl2->site_instance()->HasSite());
}

namespace {

void ExpectTrue(bool value) {
  DCHECK(value);
}

void ExpectFalse(bool value) {
  DCHECK(!value);
}

}  // namespace

// Tests that fullscreen is exited throughout the object hierarchy when
// navigating to a new page.
TEST_F(WebContentsImplTest, NavigationExitsFullscreen) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);
  TestRenderFrameHost* orig_rfh = main_test_rfh();

  // Navigate to a site.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Toggle fullscreen mode on (as if initiated via IPC from renderer).
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));
  EXPECT_TRUE(main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  orig_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                            base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());
  EXPECT_TRUE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  // Navigate to a new site.
  const GURL url2("http://www.yahoo.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url2);

  // Confirm fullscreen has exited.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, FullscreenNoExitOnIframeNavigate) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);

  // Navigate to a site.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.com"));
  TestRenderFrameHost* main_rfh = main_test_rfh();

  // Create a subframe and navigate it.
  TestRenderFrameHost* sub_rfh = main_rfh->AppendChild("subframe");
  sub_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://b.com"),
                                                         sub_rfh));

  // Make the top page fullscreen.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_TRUE(main_rfh->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  main_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                            base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());

  // Navigate the iframe.
  NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://c.com"),
                                                     sub_rfh);

  // Fullscreen should NOT be exited.
  EXPECT_TRUE(contents()->IsFullscreen());
  EXPECT_TRUE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, FullscreenNoExitOnIframeSameDocumentNavigate) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);
  TestRenderFrameHost* main_rfh = main_test_rfh();

  // Navigate to a site.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.com"));
  main_rfh = main_test_rfh();

  // Create a subframe and navigate it.
  TestRenderFrameHost* sub_rfh = main_rfh->AppendChild("subframe");
  sub_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://b.com"),
                                                         sub_rfh));

  // Make the top page fullscreen.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_TRUE(main_rfh->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  main_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                            base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());

  // Navigate the iframe same-document.
  NavigationSimulator::CreateRendererInitiated(GURL("http://b.com/#hash"),
                                               sub_rfh)
      ->CommitSameDocument();

  // Fullscreen should NOT be exited.
  EXPECT_TRUE(contents()->IsFullscreen());
  EXPECT_TRUE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       FullscreenExitOnIframeNavigateWhileIframeIsFullscreen) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);
  TestRenderFrameHost* main_rfh = main_test_rfh();

  // Navigate to a site.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.com"));
  main_rfh = main_test_rfh();

  // Create a subframe with fullscreen Permissions Policy and navigate it.
  TestRenderFrameHost* sub_rfh = main_rfh->AppendChildWithPolicy(
      "subframe", {{network::mojom::PermissionsPolicyFeature::kFullscreen,
                    /*allowed_origins=*/{},
                    /*self_if_matches=*/std::nullopt,
                    /*matches_all_origins=*/true,
                    /*matches_opaque_src=*/false}});
  sub_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://b.com"),
                                                         sub_rfh));

  // Make the subframe fullscreen.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_TRUE(sub_rfh->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  sub_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                           base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());

  // Navigate the iframe.
  NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://c.com"),
                                                     sub_rfh);

  // Fullscreen SHOULD be exited.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       FullscreenExitOnMainFrameNavigateWhileIframeIsFullscreen) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);
  TestRenderFrameHost* main_rfh = main_test_rfh();

  // Navigate to a site.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.com"));
  main_rfh = main_test_rfh();

  // Create a subframe with fullscreen Permissions Policy and navigate it.
  TestRenderFrameHost* sub_rfh = main_rfh->AppendChildWithPolicy(
      "subframe", {{network::mojom::PermissionsPolicyFeature::kFullscreen,
                    /*allowed_origins=*/{},
                    /*self_if_matches=*/std::nullopt,
                    /*matches_all_origins=*/true,
                    /*matches_opaque_src=*/false}});
  sub_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://b.com"),
                                                         sub_rfh));

  // Make the subframe fullscreen.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_TRUE(sub_rfh->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  sub_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                           base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());

  // Navigate the main frame.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://c.com"));

  // Fullscreen SHOULD be exited.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

// Tests that fullscreen is exited throughout the object hierarchy when
// instructing NavigationController to GoBack() or GoForward().
TEST_F(WebContentsImplTest, HistoryNavigationExitsFullscreen) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);
  TestRenderFrameHost* orig_rfh = main_test_rfh();

  // Navigate to a site.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);
  EXPECT_EQ(orig_rfh, main_test_rfh());

  // Now, navigate to another page on the same site.
  const GURL url2("http://www.google.com/search?q=kittens");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url2);
  if (CanSameSiteMainFrameNavigationsChangeRenderFrameHosts()) {
    // If ProactivelySwapBrowsingInstance is enabled on same-site navigations,
    // the same-site navigation above will use a new RFH.
    EXPECT_NE(orig_rfh, main_test_rfh());
  } else {
    EXPECT_EQ(orig_rfh, main_test_rfh());
  }

  // Sanity-check: Confirm we're not starting out in fullscreen mode.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  for (int i = 0; i < 2; ++i) {
    // Toggle fullscreen mode on (as if initiated via IPC from renderer).
    EXPECT_TRUE(main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
        blink::mojom::UserActivationUpdateType::kNotifyActivation,
        blink::mojom::UserActivationNotificationType::kTest));
    main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                     base::BindOnce(&ExpectTrue));
    EXPECT_TRUE(contents()->IsFullscreen());
    EXPECT_TRUE(fake_delegate.IsFullscreenForTabOrPending(contents()));

    // Navigate backward (or forward).
    if (i == 0) {
      NavigationSimulator::GoBack(contents());
    } else {
      NavigationSimulator::GoForward(contents());
    }

    // Confirm fullscreen has exited.
    EXPECT_FALSE(contents()->IsFullscreen());
    EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));
  }

  contents()->SetDelegate(nullptr);
}

// Tests that fullscreen is exited throughout the object hierarchy on a renderer
// crash.
TEST_F(WebContentsImplTest, CrashExitsFullscreen) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Toggle fullscreen mode on (as if initiated via IPC from renderer).
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));
  EXPECT_TRUE(main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::BindOnce(&ExpectTrue));
  EXPECT_TRUE(contents()->IsFullscreen());
  EXPECT_TRUE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  // Crash the renderer.
  main_test_rfh()->GetProcess()->SimulateCrash();

  // Confirm fullscreen has exited.
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       FailEnterFullscreenWhenNoUserActivationNoOrientationChange) {
  FakeFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);

  // Navigate to a site.
  const GURL url("http://www.google.com");
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), url);

  // Toggle fullscreen mode on (as if initiated via IPC from renderer).
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  // When there is no user activation and no orientation change, entering
  // fullscreen will fail.
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::BindOnce(&ExpectFalse));
  EXPECT_TRUE(contents()->IsTransientActivationRequiredForHtmlFullscreen(
      main_test_rfh(), /*is_xr_overlay=*/false));
  EXPECT_FALSE(
      main_test_rfh()->frame_tree_node()->HasTransientUserActivation());
  EXPECT_FALSE(contents()->IsFullscreen());
  EXPECT_FALSE(fake_delegate.IsFullscreenForTabOrPending(contents()));

  contents()->SetDelegate(nullptr);
}

namespace {

// A view that reports that it doesn't have focus and runs a callback when
// asked to focus.
class FocusCallbackTestRenderWidgetHostView : public TestRenderWidgetHostView {
 public:
  FocusCallbackTestRenderWidgetHostView(RenderWidgetHost* rwh,
                                        base::OnceClosure on_focus)
      : TestRenderWidgetHostView(rwh), on_focus_(std::move(on_focus)) {}

  bool HasFocus() override { return false; }

  void Focus() override {
    if (on_focus_) {
      // Running the callback may destroy `this`.
      std::move(on_focus_).Run();
    }
  }

 private:
  base::OnceClosure on_focus_;
};

// A fullscreen delegate that runs a callback when asked to activate the
// WebContents.
class ActivateCallbackFullscreenDelegate : public FakeFullscreenDelegate {
 public:
  void set_on_activate(base::OnceClosure on_activate) {
    on_activate_ = std::move(on_activate);
  }

  bool activate_called() const { return activate_called_; }
  bool enter_fullscreen_called() const { return enter_fullscreen_called_; }

  void ActivateContents(WebContents* contents) override {
    activate_called_ = true;
    if (on_activate_) {
      std::move(on_activate_).Run();
    }
  }

  void EnterFullscreenModeForTab(
      RenderFrameHost* requesting_frame,
      const blink::mojom::FullscreenOptions& options) override {
    enter_fullscreen_called_ = true;
    FakeFullscreenDelegate::EnterFullscreenModeForTab(requesting_frame,
                                                      options);
  }

 private:
  base::OnceClosure on_activate_;
  bool activate_called_ = false;
  bool enter_fullscreen_called_ = false;
};

}  // namespace

// Regression test for https://crbug.com/591405838: destroying the WebContents
// while RenderFrameHostImpl::EnterFullscreen() focuses the view (for a
// delegated fullscreen request) must not cause a use-after-free.
TEST_F(WebContentsImplTest, EnterFullscreenDestroyedDuringFocus) {
  ActivateCallbackFullscreenDelegate fake_delegate;
  contents()->SetDelegate(&fake_delegate);

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("http://www.google.com"));

  // Replace the view with one that isn't focused and destroys the WebContents
  // when asked to focus.
  RenderWidgetHostImpl* rwh = main_test_rfh()->GetRenderWidgetHost();
  if (RenderWidgetHostViewBase* old_view = rwh->GetView()) {
    rwh->SetView(nullptr);
    old_view->DestroyOrDefer();
  }
  bool focus_called = false;
  // Self-owned: registers itself with `rwh` and is deleted when `rwh` is
  // destroyed.
  new FocusCallbackTestRenderWidgetHostView(rwh,
                                            base::BindLambdaForTesting([&]() {
                                              focus_called = true;
                                              DeleteContents();
                                            }));

  // Simulate another frame delegating the fullscreen capability to this frame.
  main_test_rfh()->ReceivedDelegatedCapability(
      blink::mojom::DelegatedCapability::kFullscreenRequest);
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::BindOnce(&ExpectTrue));

  EXPECT_TRUE(focus_called);
  EXPECT_EQ(nullptr, contents());
  EXPECT_FALSE(fake_delegate.enter_fullscreen_called());
}

// Regression test for https://crbug.com/591405838: destroying the WebContents
// while WebContentsImpl::EnterFullscreenMode() activates it must not cause a
// use-after-free.
TEST_F(WebContentsImplTest, EnterFullscreenDestroyedDuringActivate) {
  ActivateCallbackFullscreenDelegate fake_delegate;
  fake_delegate.set_on_activate(
      base::BindLambdaForTesting([&]() { DeleteContents(); }));
  contents()->SetDelegate(&fake_delegate);

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("http://www.google.com"));

  EXPECT_TRUE(main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::BindOnce(&ExpectTrue));

  EXPECT_TRUE(fake_delegate.activate_called());
  EXPECT_EQ(nullptr, contents());
  EXPECT_FALSE(fake_delegate.enter_fullscreen_called());
}

class DestroyingKeyboardLockDelegate : public FakeFullscreenDelegate {
 public:
  void set_on_request_keyboard_lock(base::OnceClosure callback) {
    on_request_keyboard_lock_ = std::move(callback);
  }
  void set_on_cancel_keyboard_lock(base::OnceClosure callback) {
    on_cancel_keyboard_lock_ = std::move(callback);
  }

  void RequestKeyboardLock(WebContents* web_contents,
                           bool esc_key_locked) override {
    if (on_request_keyboard_lock_) {
      ExitFullscreenModeForTab(web_contents);
      std::move(on_request_keyboard_lock_).Run();
    }
  }

  void CancelKeyboardLockRequest(WebContents* web_contents) override {
    if (on_cancel_keyboard_lock_) {
      std::move(on_cancel_keyboard_lock_).Run();
    }
  }

 private:
  base::OnceClosure on_request_keyboard_lock_;
  base::OnceClosure on_cancel_keyboard_lock_;
};

void SetupKeyboardLockDestroyTest(TestWebContents* contents,
                                  TestRenderFrameHost* main_rfh,
                                  DestroyingKeyboardLockDelegate* delegate,
                                  bool enter_fullscreen) {
  contents->SetDelegate(delegate);
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents, GURL("https://www.google.com"));
  EXPECT_TRUE(contents->RequestKeyboardLock(main_rfh->GetRenderWidgetHost(),
                                            /*esc_key_locked=*/true));
  if (enter_fullscreen) {
    EXPECT_TRUE(main_rfh->frame_tree_node()->UpdateUserActivationState(
        blink::mojom::UserActivationUpdateType::kNotifyActivation,
        blink::mojom::UserActivationNotificationType::kTest));
    main_rfh->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                              base::BindOnce(&ExpectTrue));
    ASSERT_TRUE(contents->IsFullscreen());
  }
}

TEST_F(WebContentsImplTest, EnterFullscreenModeDestroyedInRequestKeyboardLock) {
  DestroyingKeyboardLockDelegate fake_delegate;
  SetupKeyboardLockDestroyTest(contents(), main_test_rfh(), &fake_delegate,
                               /*enter_fullscreen=*/false);

  fake_delegate.set_on_request_keyboard_lock(
      base::BindLambdaForTesting([this]() { DeleteContents(); }));

  EXPECT_TRUE(main_test_rfh()->frame_tree_node()->UpdateUserActivationState(
      blink::mojom::UserActivationUpdateType::kNotifyActivation,
      blink::mojom::UserActivationNotificationType::kTest));
  main_test_rfh()->EnterFullscreen(blink::mojom::FullscreenOptions::New(),
                                   base::BindOnce(&ExpectTrue));
  EXPECT_EQ(nullptr, contents());

  // Verify the destroyed WebContents was not inserted into
  // FullscreenContentsSet after destruction.
  std::unique_ptr<WebContents> other = CreateTestWebContents();
  EXPECT_TRUE(
      other->ForSecurityDropFullscreen(display::kInvalidDisplayId).has_value());
}

TEST_F(WebContentsImplTest,
       ExitFullscreenModeDestroyedInCancelKeyboardLockRequest) {
  DestroyingKeyboardLockDelegate fake_delegate;
  SetupKeyboardLockDestroyTest(contents(), main_test_rfh(), &fake_delegate,
                               /*enter_fullscreen=*/true);

  fake_delegate.set_on_cancel_keyboard_lock(
      base::BindLambdaForTesting([this]() { DeleteContents(); }));

  contents()->ExitFullscreenMode(/*will_cause_resize=*/false);
  EXPECT_EQ(nullptr, contents());
}

TEST_F(WebContentsImplTest,
       PrimaryMainFrameRenderProcessGoneDestroyedInExitFullscreenMode) {
  DestroyingKeyboardLockDelegate fake_delegate;
  SetupKeyboardLockDestroyTest(contents(), main_test_rfh(), &fake_delegate,
                               /*enter_fullscreen=*/true);

  fake_delegate.set_on_cancel_keyboard_lock(
      base::BindLambdaForTesting([this]() { DeleteContents(); }));

  main_test_rfh()->GetProcess()->SimulateCrash();
  EXPECT_EQ(nullptr, contents());
}

TEST_F(WebContentsImplTest, CancelKeyboardLockDestroyedInDelegate) {
  DestroyingKeyboardLockDelegate fake_delegate;
  SetupKeyboardLockDestroyTest(contents(), main_test_rfh(), &fake_delegate,
                               /*enter_fullscreen=*/false);

  fake_delegate.set_on_cancel_keyboard_lock(
      base::BindLambdaForTesting([this]() { DeleteContents(); }));

  main_test_rfh()->GetRenderWidgetHost()->CancelKeyboardLock();
  EXPECT_EQ(nullptr, contents());
}

// Regression test for http://crbug.com/168611 - the URLs passed by the
// DidFinishLoad and DidFailLoadWithError IPCs should get filtered.
TEST_F(WebContentsImplTest, FilterURLs) {
  TestWebContentsObserver observer(contents());

  // A navigation to about:whatever should always look like a navigation to
  // about:blank
  GURL url_normalized(url::kAboutBlankURL);
  GURL url_from_ipc("about:whatever");
  GURL url_blocked(kBlockedURL);

  // We navigate the test WebContents to about:blank, since NavigateAndCommit
  // will use the given URL to create the NavigationEntry as well, and that
  // entry should contain the filtered URL.
  contents()->NavigateAndCommit(url_normalized);

  // Check that an IPC with about:whatever is correctly normalized.
  contents()->TestDidFinishLoad(url_from_ipc);

  EXPECT_EQ(url_blocked, observer.last_url());

  // Create and navigate another WebContents.
  std::unique_ptr<TestWebContents> other_contents(
      static_cast<TestWebContents*>(CreateTestWebContents().release()));
  TestWebContentsObserver other_observer(other_contents.get());
  other_contents->NavigateAndCommit(url_normalized);

  // Check that an IPC with about:whatever is correctly normalized.
  other_contents->GetPrimaryMainFrame()->DidFailLoadWithError(url_from_ipc,
                                                              net::ERR_FAILED);
  EXPECT_EQ(url_blocked, other_observer.last_url());
}

// Test that if a pending contents is deleted before it is shown, we don't
// crash.
TEST_F(WebContentsImplTest, PendingContentsDestroyed) {
  auto other_contents = base::WrapUnique(
      static_cast<TestWebContents*>(CreateTestWebContents().release()));
  content::TestWebContents* test_web_contents = other_contents.get();
  contents()->AddPendingContents(std::move(other_contents), GURL());
  RenderWidgetHost* widget =
      test_web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ChildProcessId process_id = widget->GetProcess()->GetID();
  int widget_id = widget->GetRoutingID();

  // TODO(erikchen): Fix ownership semantics of WebContents. Nothing should be
  // able to delete it beside from the owner. https://crbug.com/832879.
  delete test_web_contents;
  EXPECT_FALSE(contents()->GetCreatedWindow(process_id, widget_id).has_value());
}

TEST_F(WebContentsImplTest, PendingContentsShown) {
  GURL url("http://example.com");
  auto other_contents = base::WrapUnique(
      static_cast<TestWebContents*>(CreateTestWebContents().release()));
  content::TestWebContents* test_web_contents = other_contents.get();
  contents()->AddPendingContents(std::move(other_contents), url);

  RenderWidgetHost* widget =
      test_web_contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ChildProcessId process_id = widget->GetProcess()->GetID();
  int widget_id = widget->GetRoutingID();

  // The first call to GetCreatedWindow pops it off the pending list.
  std::optional<CreatedWindow> created_window =
      contents()->GetCreatedWindow(process_id, widget_id);
  EXPECT_TRUE(created_window.has_value());
  EXPECT_EQ(test_web_contents, created_window->contents.get());
  // Validate target_url.
  EXPECT_EQ(url, created_window->target_url);

  // A second call should return nullopt, verifying that it's been forgotten.
  EXPECT_FALSE(contents()->GetCreatedWindow(process_id, widget_id).has_value());
}

TEST_F(WebContentsImplTest, CaptureHoldsWakeLock) {
  EXPECT_FALSE(contents()->IsBeingCaptured());
  EXPECT_FALSE(contents()->capture_wake_lock_);

  auto expect_wake_lock = [&](bool expect_has_wake_lock) {
    base::RunLoop run_loop;
    contents()->capture_wake_lock_->HasWakeLockForTests(
        base::BindLambdaForTesting([&](bool has_wake_lock) {
          EXPECT_EQ(expect_has_wake_lock, has_wake_lock);
          run_loop.QuitWhenIdle();
        }));
    run_loop.Run();
  };

  // Add capturer which doesn't care to stay awake.
  auto handle1 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/false, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  ASSERT_FALSE(contents()->capture_wake_lock_);

  // Add capturer and ensure wake lock is held.
  auto handle2 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  ASSERT_TRUE(contents()->capture_wake_lock_);
  expect_wake_lock(true);

  // Add another capturer and ensure the wake lock is still held.
  auto handle3 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(true);

  // Remove one capturer, but one remains so wake lock should still be held.
  handle3.RunAndReset();
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(true);

  // Remove the last stay_awake capturer and ensure the wake lock is released.
  handle2.RunAndReset();
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(false);

  // Add another capturer which doesn't care to stay awake and ensure the wake
  // lock isn't requested again.
  auto handle4 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/false, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(false);

  // Add a stay_awake capturer again and ensure the wake lock is held again.
  auto handle5 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(true);

  handle5.RunAndReset();
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(false);

  handle4.RunAndReset();
  EXPECT_TRUE(contents()->IsBeingCaptured());
  expect_wake_lock(false);

  handle1.RunAndReset();
  EXPECT_FALSE(contents()->IsBeingCaptured());
  expect_wake_lock(false);
}

TEST_F(WebContentsImplTest, CapturerOverridesPreferredSize) {
  const gfx::Size original_preferred_size(1024, 768);
  contents()->UpdateWindowPreferredSize(main_test_rfh(),
                                        original_preferred_size);

  // With no capturers, expect the preferred size to be the one propagated into
  // WebContentsImpl via the RenderViewHostDelegate interface.
  EXPECT_FALSE(contents()->IsBeingCaptured());
  EXPECT_EQ(original_preferred_size, contents()->GetPreferredSize());

  // Increment capturer count, but without specifying a capture size.  Expect
  // a "not set" preferred size.
  auto handle1 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  EXPECT_EQ(gfx::Size(), contents()->GetPreferredSize());

  // Increment capturer count again, but with an overriding capture size.
  // Expect preferred size to now be overridden to the capture size.
  const gfx::Size capture_size(1280, 720);
  auto handle2 = contents()->IncrementCapturerCount(
      capture_size, /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  EXPECT_EQ(capture_size, contents()->GetPreferredSize());

  // Increment capturer count a third time, but the expect that the preferred
  // size is still the first capture size.
  const gfx::Size another_capture_size(720, 480);
  auto handle3 = contents()->IncrementCapturerCount(another_capture_size,
                                                    /*stay_hidden=*/false,
                                                    /*stay_awake=*/true,
                                                    /*is_activity=*/true);
  EXPECT_TRUE(contents()->IsBeingCaptured());
  EXPECT_EQ(capture_size, contents()->GetPreferredSize());

  // Decrement capturer count twice, but expect the preferred size to still be
  // overridden.
  handle1.RunAndReset();
  handle2.RunAndReset();
  EXPECT_TRUE(contents()->IsBeingCaptured());
  EXPECT_EQ(capture_size, contents()->GetPreferredSize());

  // Decrement capturer count, and since the count has dropped to zero, the
  // original preferred size should be restored.
  handle3.RunAndReset();
  EXPECT_FALSE(contents()->IsBeingCaptured());
  EXPECT_EQ(original_preferred_size, contents()->GetPreferredSize());
}

TEST_F(WebContentsImplTest, UpdateWebContentsVisibility) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      main_test_rfh()->GetRenderViewHost()->GetWidget()->GetView());
  TestWebContentsObserver observer(contents());

  // Test WebContents always start visible.
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());

  // WebContents must be made visible once before its visibility can be changed.
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents()->GetVisibility());

  // Hiding/occluding/showing the WebContents should hide and show |view|.
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_FALSE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::HIDDEN, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::OCCLUDED);
  EXPECT_TRUE(view->is_showing());
  EXPECT_TRUE(view->is_occluded());
  EXPECT_EQ(Visibility::OCCLUDED, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::OCCLUDED);
  EXPECT_TRUE(view->is_showing());
  EXPECT_TRUE(view->is_occluded());
  EXPECT_EQ(Visibility::OCCLUDED, contents()->GetVisibility());

  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_FALSE(view->is_showing());
  EXPECT_EQ(Visibility::HIDDEN, contents()->GetVisibility());
}

TEST_F(WebContentsImplTest, InitiallyHiddenButPainting) {
  WebContents::CreateParams params(browser_context());
  params.initially_hidden_but_painting = true;
  std::unique_ptr<TestWebContents> web_contents(
      TestWebContents::Create(params));

  EXPECT_EQ(Visibility::HIDDEN, web_contents->GetVisibility());
  EXPECT_EQ(PageVisibilityState::kHiddenButPainting,
            web_contents->GetPageVisibilityState());

  web_contents->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_EQ(PageVisibilityState::kVisible,
            web_contents->GetPageVisibilityState());

  web_contents->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_EQ(PageVisibilityState::kHidden,
            web_contents->GetPageVisibilityState());
}

TEST_F(WebContentsImplTest, VideoPictureInPictureStaysVisibleIfHidden) {
  // Entering video Picture in Picture then hiding keeps the view visible.
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      main_test_rfh()->GetRenderViewHost()->GetWidget()->GetView());
  // Must set the visibility to "visible" before anything interesting happens.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  contents()->SetHasPictureInPictureVideo(true);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_TRUE(view->is_showing());
}

TEST_F(WebContentsImplTest, VisibilityIsUpdatedIfVideoPictureInPictureChanges) {
  // Hiding, then entering video Picture in Picture shows the view.  If we then
  // leave picture-in-picture, the view should become hidden.
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      main_test_rfh()->GetRenderViewHost()->GetWidget()->GetView());
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_FALSE(view->is_showing());

  // If the WebContents enters video Picture in Picture while hidden, then it
  // should notify the view that it's visible.
  contents()->SetHasPictureInPictureVideo(true);
  EXPECT_TRUE(view->is_showing());

  // The view should be re-hidden if the WebContents leaves PiP.
  contents()->SetHasPictureInPictureVideo(false);
  EXPECT_FALSE(view->is_showing());
}

TEST_F(WebContentsImplTest, DocumentPictureInPictureStaysVisibleIfHidden) {
  // Entering document Picture in Picture then hiding keeps the view visible.
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      main_test_rfh()->GetRenderViewHost()->GetWidget()->GetView());
  // Must set the visibility to "visible" before anything interesting happens.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  contents()->SetHasPictureInPictureDocument(true);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_TRUE(view->is_showing());
}

TEST_F(WebContentsImplTest,
       VisibilityIsUpdatedIfDocumentPictureInPictureChanges) {
  // Hiding, then entering document Picture in Picture shows the view.  If we
  // then leave picture-in-picture, the view should become hidden.
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      main_test_rfh()->GetRenderViewHost()->GetWidget()->GetView());
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_FALSE(view->is_showing());

  // If the WebContents enters Picture in Picture while hidden, it should notify
  // the view that it's visible.
  contents()->SetHasPictureInPictureDocument(true);
  EXPECT_TRUE(view->is_showing());

  // The view should be re-hidden if the WebContents leaves PiP.
  contents()->SetHasPictureInPictureDocument(false);
  EXPECT_FALSE(view->is_showing());
}

class BlockedDocPipDelegate : public WebContentsDelegate {
 public:
  bool IsDocumentPictureInPictureBlockedBySystem() const override {
    return true;
  }
};

TEST_F(WebContentsImplTest, CreateNewWindowBlockedBySystem) {
  BlockedDocPipDelegate delegate;
  contents()->SetDelegate(&delegate);

  mojom::CreateNewWindowParams params;
  params.disposition = ui::mojom::WindowOpenDisposition::kNewPictureInPicture;

  FrameTree* result =
      static_cast<WebContentsImpl*>(contents())
          ->CreateNewWindow(contents()->GetPrimaryMainFrame(), params,
                            /*is_new_browsing_instance=*/false,
                            /*has_user_gesture=*/false,
                            /*session_storage_namespace=*/nullptr);

  EXPECT_EQ(nullptr, result);

  contents()->SetDelegate(nullptr);
}

namespace {

void HideOrOccludeWithCapturerTest(WebContentsImpl* contents,
                                   Visibility hidden_or_occluded) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents->GetRenderWidgetHostView());

  // Test WebContents always start visible.
  EXPECT_TRUE(view->is_showing());

  // WebContents must be made visible once before its visibility can be changed.
  contents->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents->GetVisibility());

  // Add a capturer when the contents is visible and then hide the contents.
  // |view| should remain visible.
  auto handle1 = contents->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  contents->UpdateWebContentsVisibility(hidden_or_occluded);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(hidden_or_occluded, contents->GetVisibility());

  // Remove the capturer when the contents is hidden/occluded. |view| should be
  // hidden/occluded.
  handle1.RunAndReset();
  if (hidden_or_occluded == Visibility::HIDDEN) {
    EXPECT_FALSE(view->is_showing());
  } else {
    EXPECT_TRUE(view->is_showing());
    EXPECT_TRUE(view->is_occluded());
  }

  // Add a capturer when the contents is hidden. |view| should be unoccluded.
  auto handle2 = contents->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_FALSE(view->is_occluded());

  // Show the contents. The view should be visible.
  contents->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_EQ(Visibility::VISIBLE, contents->GetVisibility());

  // Remove the capturer when the contents is visible. The view should remain
  // visible.
  handle2.RunAndReset();
  EXPECT_TRUE(view->is_showing());
  EXPECT_FALSE(view->is_occluded());
}

class VisibilityRecordingObserver : public WebContentsObserver {
 public:
  explicit VisibilityRecordingObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void OnVisibilityWillChange(Visibility new_visibility) override {
    ++will_change_count_;
  }
  void OnVisibilityChanged(Visibility visibility) override {
    changed_visibilities_.push_back(visibility);
  }

  int will_change_count() const { return will_change_count_; }
  const std::vector<Visibility>& changed_visibilities() const {
    return changed_visibilities_;
  }

 private:
  int will_change_count_ = 0;
  std::vector<Visibility> changed_visibilities_;
};

}  // namespace

TEST_F(WebContentsImplTest, KeepPageVisible) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  VisibilityRecordingObserver observer(contents());

  // Before first show (`did_first_set_visible_ == false`, default
  // `initially_hidden == false`), acquiring and releasing the handle does not
  // emit visibility notifications.
  {
    auto pre_show_handle = contents()->KeepPageVisible();
    EXPECT_EQ(0, observer.will_change_count());
    EXPECT_TRUE(observer.changed_visibilities().empty());
  }
  EXPECT_EQ(0, observer.will_change_count());
  EXPECT_TRUE(observer.changed_visibilities().empty());

  // First show establishes `did_first_set_visible_`.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  EXPECT_TRUE(view->IsShowing());
  EXPECT_FALSE(view->is_occluded());

  // Reset the last active time to a known value because the test clock is
  // frozen.
  contents()->last_active_time_ticks_ = base::TimeTicks();

  // While held across OCCLUDED, real visibility is preserved and delivered to
  // observers, capture state stays false, last active time is unchanged, and
  // the page and view stay visible.
  auto handle1 = contents()->KeepPageVisible();
  EXPECT_FALSE(contents()->IsBeingCaptured());
  EXPECT_FALSE(contents()->IsBeingVisiblyCaptured());

  contents()->UpdateWebContentsVisibility(Visibility::OCCLUDED);
  EXPECT_EQ(Visibility::OCCLUDED, contents()->GetVisibility());
  EXPECT_THAT(observer.changed_visibilities(),
              testing::ElementsAre(Visibility::VISIBLE, Visibility::OCCLUDED));
  EXPECT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  EXPECT_FALSE(contents()->IsHidden());
  EXPECT_TRUE(view->IsShowing());
  EXPECT_FALSE(view->is_occluded());
  EXPECT_TRUE(contents()->GetLastActiveTimeTicks().is_null());

  // Nested handles are ref-counted; releasing the last one reapplies OCCLUDED.
  auto handle2 = contents()->KeepPageVisible();
  handle1.RunAndReset();
  EXPECT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  EXPECT_TRUE(view->IsShowing());

  handle2.RunAndReset();
  EXPECT_EQ(Visibility::OCCLUDED, contents()->GetVisibility());
  EXPECT_EQ(PageVisibilityState::kHidden, contents()->GetPageVisibilityState());
  EXPECT_TRUE(contents()->IsHidden());
  EXPECT_TRUE(view->is_occluded());
  EXPECT_TRUE(view->host()->IsHidden());

  // Acquiring while already HIDDEN immediately reveals the page and view
  // without changing GetVisibility(); releasing after returning to VISIBLE
  // keeps the view showing.
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_FALSE(view->IsShowing());

  auto handle3 = contents()->KeepPageVisible();
  EXPECT_EQ(Visibility::HIDDEN, contents()->GetVisibility());
  EXPECT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  EXPECT_FALSE(contents()->IsHidden());
  EXPECT_TRUE(view->IsShowing());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  handle3.RunAndReset();
  EXPECT_EQ(Visibility::VISIBLE, contents()->GetVisibility());
  EXPECT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  EXPECT_TRUE(view->IsShowing());
}

TEST_F(WebContentsImplTest, KeepPageVisibleOutlivesWebContents) {
  std::unique_ptr<TestWebContents> web_contents(
      TestWebContents::Create(browser_context(), nullptr));
  auto handle = web_contents->KeepPageVisible();
  web_contents.reset();
  handle.RunAndReset();
}

TEST_F(WebContentsImplTest, HideWithCapturer) {
  HideOrOccludeWithCapturerTest(contents(), Visibility::HIDDEN);
}

TEST_F(WebContentsImplTest, OccludeWithCapturer) {
  HideOrOccludeWithCapturerTest(contents(), Visibility::OCCLUDED);
}

TEST_F(WebContentsImplTest, HiddenCapture) {
  TestRenderWidgetHostView* rwhv = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  EXPECT_EQ(Visibility::HIDDEN, contents()->GetVisibility());

  auto handle1 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(rwhv->is_showing());

  auto handle2 = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/false,
      /*stay_awake=*/true, /*is_activity=*/true);
  EXPECT_TRUE(rwhv->is_showing());

  handle1.RunAndReset();
  EXPECT_TRUE(rwhv->is_showing());

  handle2.RunAndReset();
  EXPECT_FALSE(rwhv->is_showing());
}

TEST_F(WebContentsImplTest, NonActivityCaptureDoesNotCountAsActivity) {
  TestRenderWidgetHostView* rwhv = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  ASSERT_EQ(Visibility::VISIBLE, contents()->GetVisibility());

  // Reset the last active time to a known value.
  // This is done because the clock in these tests is frozen,
  // so recording the value and comparing against it later is meaningless.
  contents()->last_active_time_ticks_ = base::TimeTicks();
  contents()->last_active_time_ = base::Time();

  auto handle = contents()->IncrementCapturerCount(
      gfx::Size(), /*stay_hidden=*/true,
      /*stay_awake=*/true, /*is_activity=*/false);
  ASSERT_TRUE(rwhv->is_showing());

  // The value returned by GetLastActiveTime() should not have been updated.
  EXPECT_TRUE(contents()->GetLastActiveTimeTicks().is_null());
  EXPECT_TRUE(contents()->GetLastActiveTime().is_null());
}

// Tests that GetLastActiveTimeTicks starts with a real, non-zero time and
// updates on activity.
TEST_F(WebContentsImplTest, GetLastActiveTimeTicks) {
  // The WebContents starts with a valid creation time.
  EXPECT_FALSE(contents()->GetLastActiveTimeTicks().is_null());

  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  ASSERT_EQ(Visibility::HIDDEN, contents()->GetVisibility());

  // Reset the last active time to a known-bad value.
  // This is done because the clock in these tests is frozen,
  // so recording the value and comparing against it later is meaningless.
  contents()->last_active_time_ticks_ = base::TimeTicks();
  ASSERT_TRUE(contents()->GetLastActiveTimeTicks().is_null());
  contents()->last_active_time_ = base::Time();
  ASSERT_TRUE(contents()->GetLastActiveTime().is_null());

  // Simulate activating the WebContents. The active time should update.
  contents()->WasShown();
  EXPECT_FALSE(contents()->GetLastActiveTimeTicks().is_null());
  EXPECT_FALSE(contents()->GetLastActiveTime().is_null());
}

class ContentsZoomChangedDelegate : public WebContentsDelegate {
 public:
  ContentsZoomChangedDelegate() = default;

  ContentsZoomChangedDelegate(const ContentsZoomChangedDelegate&) = delete;
  ContentsZoomChangedDelegate& operator=(const ContentsZoomChangedDelegate&) =
      delete;

  int GetAndResetContentsZoomChangedCallCount() {
    int count = contents_zoom_changed_call_count_;
    contents_zoom_changed_call_count_ = 0;
    return count;
  }

  bool last_zoom_in() const { return last_zoom_in_; }

  // WebContentsDelegate:
  void ContentsZoomChange(bool zoom_in) override {
    contents_zoom_changed_call_count_++;
    last_zoom_in_ = zoom_in;
  }

 private:
  int contents_zoom_changed_call_count_ = 0;
  bool last_zoom_in_ = false;
};

// Tests that some mouseehweel events get turned into browser zoom requests.
TEST_F(WebContentsImplTest, HandleWheelEvent) {
  using blink::WebInputEvent;

  std::unique_ptr<ContentsZoomChangedDelegate> delegate(
      new ContentsZoomChangedDelegate());
  contents()->SetDelegate(delegate.get());

  int modifiers = 0;
  // Verify that normal mouse wheel events do nothing to change the zoom level.
  blink::WebMouseWheelEvent event =
      blink::SyntheticWebMouseWheelEventBuilder::Build(
          0, 0, 0, 1, modifiers, ui::ScrollGranularity::kScrollByPixel);
  EXPECT_FALSE(contents()->HandleWheelEvent(event));
  EXPECT_EQ(0, delegate->GetAndResetContentsZoomChangedCallCount());

  // But whenever the ctrl modifier is applied zoom can be increased or
  // decreased. Except on MacOS where we never want to adjust zoom
  // with mousewheel.
  modifiers = WebInputEvent::kControlKey;
  event = blink::SyntheticWebMouseWheelEventBuilder::Build(
      0, 0, 0, 1, modifiers, ui::ScrollGranularity::kScrollByPixel);
  bool handled = contents()->HandleWheelEvent(event);
#if defined(USE_AURA) || BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(handled);
  EXPECT_EQ(1, delegate->GetAndResetContentsZoomChangedCallCount());
  EXPECT_TRUE(delegate->last_zoom_in());
#else
  EXPECT_FALSE(handled);
  EXPECT_EQ(0, delegate->GetAndResetContentsZoomChangedCallCount());
#endif

  modifiers = WebInputEvent::kControlKey | WebInputEvent::kShiftKey |
              WebInputEvent::kAltKey;
  event = blink::SyntheticWebMouseWheelEventBuilder::Build(
      0, 0, 2, -5, modifiers, ui::ScrollGranularity::kScrollByPixel);
  handled = contents()->HandleWheelEvent(event);
#if defined(USE_AURA) || BUILDFLAG(IS_ANDROID)
  EXPECT_TRUE(handled);
  EXPECT_EQ(1, delegate->GetAndResetContentsZoomChangedCallCount());
  EXPECT_FALSE(delegate->last_zoom_in());
#else
  EXPECT_FALSE(handled);
  EXPECT_EQ(0, delegate->GetAndResetContentsZoomChangedCallCount());
#endif

  // Unless there is no vertical movement.
  event = blink::SyntheticWebMouseWheelEventBuilder::Build(
      0, 0, 2, 0, modifiers, ui::ScrollGranularity::kScrollByPixel);
  EXPECT_FALSE(contents()->HandleWheelEvent(event));
  EXPECT_EQ(0, delegate->GetAndResetContentsZoomChangedCallCount());

  // Events containing precise scrolling deltas also shouldn't result in the
  // zoom being adjusted, to avoid accidental adjustments caused by
  // two-finger-scrolling on a touchpad.
  modifiers = WebInputEvent::kControlKey;
  event = blink::SyntheticWebMouseWheelEventBuilder::Build(
      0, 0, 0, 5, modifiers, ui::ScrollGranularity::kScrollByPrecisePixel);
  EXPECT_FALSE(contents()->HandleWheelEvent(event));
  EXPECT_EQ(0, delegate->GetAndResetContentsZoomChangedCallCount());

  // Ensure pointers to the delegate aren't kept beyond its lifetime.
  contents()->SetDelegate(nullptr);
}

// Tests that GetRelatedActiveContentsCount is shared between related
// SiteInstances and includes WebContents that have not navigated yet.
TEST_F(WebContentsImplTest, ActiveContentsCountBasic) {
  scoped_refptr<SiteInstance> instance1(
      SiteInstance::CreateForURL(browser_context(), GURL("http://a.com")));
  scoped_refptr<SiteInstance> instance2(
      instance1->GetRelatedSiteInstance(GURL("http://b.com")));

  EXPECT_EQ(0u, instance1->GetRelatedActiveContentsCount());
  EXPECT_EQ(0u, instance2->GetRelatedActiveContentsCount());

  std::unique_ptr<TestWebContents> contents1(
      TestWebContents::Create(browser_context(), instance1.get()));
  EXPECT_EQ(1u, instance1->GetRelatedActiveContentsCount());
  EXPECT_EQ(1u, instance2->GetRelatedActiveContentsCount());

  std::unique_ptr<TestWebContents> contents2(
      TestWebContents::Create(browser_context(), instance1.get()));
  EXPECT_EQ(2u, instance1->GetRelatedActiveContentsCount());
  EXPECT_EQ(2u, instance2->GetRelatedActiveContentsCount());

  contents1.reset();
  EXPECT_EQ(1u, instance1->GetRelatedActiveContentsCount());
  EXPECT_EQ(1u, instance2->GetRelatedActiveContentsCount());

  contents2.reset();
  EXPECT_EQ(0u, instance1->GetRelatedActiveContentsCount());
  EXPECT_EQ(0u, instance2->GetRelatedActiveContentsCount());
}

// Tests that GetRelatedActiveContentsCount is preserved correctly across
// same-site and cross-site navigations.
TEST_F(WebContentsImplTest, ActiveContentsCountNavigate) {
  scoped_refptr<SiteInstance> instance(SiteInstance::Create(browser_context()));

  EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());

  std::unique_ptr<TestWebContents> contents(
      TestWebContents::Create(browser_context(), instance.get()));
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL.
  auto navigation1 = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://a.com/1"), contents.get());
  navigation1->Start();
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  navigation1->Commit();
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL in the same site.
  auto navigation2 = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://a.com/2"), contents.get());
  navigation2->Start();
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  navigation2->Commit();
  if (CanSameSiteMainFrameNavigationsChangeSiteInstances()) {
    // When ProactivelySwapBrowsingInstance turned on for same-site navigations,
    // the BrowsingInstance will change on same-site navigations.
    EXPECT_NE(instance, contents->GetSiteInstance());
    // Check the previous instance's count.
    EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
    // Update the current instance.
    instance = contents->GetSiteInstance();
    EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  }

  // Navigate to a URL in a different site in the same BrowsingInstance.
  const GURL kUrl2("http://b.com");
  auto navigation3 = NavigationSimulator::CreateRendererInitiated(
      kUrl2, contents->GetPrimaryMainFrame());
  navigation3->ReadyToCommit();
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  if (AreAllSitesIsolatedForTesting() ||
      CanCrossSiteNavigationsProactivelySwapBrowsingInstances()) {
    EXPECT_TRUE(contents->CrossProcessNavigationPending());
  } else {
    EXPECT_FALSE(contents->CrossProcessNavigationPending());
  }
  navigation3->Commit();
  if (CanCrossSiteNavigationsProactivelySwapBrowsingInstances()) {
    // When ProactivelySwapBrowsingInstance turned on, the BrowsingInstance will
    // change on cross-site navigations.
    EXPECT_NE(instance, contents->GetSiteInstance());
    EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
    // Update the current instance.
    instance = contents->GetSiteInstance();
  }
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL in a different site and different BrowsingInstance, by
  // using a TYPED page transition instead of LINK.
  const GURL kUrl3("http://c.com");
  auto navigation4 =
      NavigationSimulator::CreateBrowserInitiated(kUrl3, contents.get());
  navigation4->SetTransition(ui::PAGE_TRANSITION_TYPED);
  navigation4->ReadyToCommit();
  EXPECT_TRUE(contents->CrossProcessNavigationPending());
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  scoped_refptr<SiteInstance> new_instance =
      contents->GetSpeculativePrimaryMainFrame()->GetSiteInstance();
  navigation4->Commit();
  EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
  EXPECT_EQ(1u, new_instance->GetRelatedActiveContentsCount());
  EXPECT_FALSE(new_instance->IsRelatedSiteInstance(instance.get()));

  contents.reset();
  EXPECT_EQ(0u, new_instance->GetRelatedActiveContentsCount());
}

// Tests that GetRelatedActiveContentsCount tracks BrowsingInstance changes
// from WebUI.
TEST_F(WebContentsImplTest, ActiveContentsCountChangeBrowsingInstance) {
  scoped_refptr<SiteInstance> instance(SiteInstance::Create(browser_context()));

  EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());

  std::unique_ptr<TestWebContents> contents(
      TestWebContents::Create(browser_context(), instance.get()));
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL.
  contents->NavigateAndCommit(GURL("http://a.com"));
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL which sort of looks like a chrome:// url.
  contents->NavigateAndCommit(GURL("http://gpu"));
  if (CanCrossSiteNavigationsProactivelySwapBrowsingInstances()) {
    // The navigation from "a.com" to "gpu" is using a new BrowsingInstance.
    EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
    // The rest of the test expects |instance| to match the one in the main
    // frame.
    instance = contents->GetPrimaryMainFrame()->GetSiteInstance();
  }
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());

  // Navigate to a URL with WebUI. This will change BrowsingInstances.
  const GURL kWebUIUrl = GURL(GetWebUIURL(kChromeUIGpuHost));
  auto web_ui_navigation =
      NavigationSimulator::CreateBrowserInitiated(kWebUIUrl, contents.get());
  web_ui_navigation->Start();
  EXPECT_TRUE(contents->CrossProcessNavigationPending());
  scoped_refptr<SiteInstance> instance_webui(
      contents->GetSpeculativePrimaryMainFrame()->GetSiteInstance());
  EXPECT_FALSE(instance->IsRelatedSiteInstance(instance_webui.get()));

  // At this point, contents still counts for the old BrowsingInstance.
  EXPECT_EQ(1u, instance->GetRelatedActiveContentsCount());
  EXPECT_EQ(0u, instance_webui->GetRelatedActiveContentsCount());

  // Commit and contents counts for the new one.
  web_ui_navigation->Commit();
  EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
  EXPECT_EQ(1u, instance_webui->GetRelatedActiveContentsCount());

  contents.reset();
  EXPECT_EQ(0u, instance->GetRelatedActiveContentsCount());
  EXPECT_EQ(0u, instance_webui->GetRelatedActiveContentsCount());
}

class LoadingWebContentsObserver : public WebContentsObserver {
 public:
  explicit LoadingWebContentsObserver(WebContents* contents)
      : WebContentsObserver(contents), is_loading_(false) {}

  LoadingWebContentsObserver(const LoadingWebContentsObserver&) = delete;
  LoadingWebContentsObserver& operator=(const LoadingWebContentsObserver&) =
      delete;

  ~LoadingWebContentsObserver() override = default;

  // The assertions on these messages ensure that they are received in order.
  void DidStartLoading() override {
    ASSERT_FALSE(is_loading_);
    is_loading_ = true;
  }
  void DidStopLoading() override {
    ASSERT_TRUE(is_loading_);
    is_loading_ = false;
  }

  bool is_loading() const { return is_loading_; }

 private:
  bool is_loading_;
};

// Subclass of WebContentsImplTest for cases that need out-of-process iframes.
class WebContentsImplTestWithSiteIsolation : public WebContentsImplTest {
 public:
  WebContentsImplTestWithSiteIsolation() {
    IsolateAllSitesForTesting(base::CommandLine::ForCurrentProcess());
  }
};

// Ensure that DidStartLoading/DidStopLoading events balance out properly with
// interleaving cross-process navigations in multiple subframes.
// See https://crbug.com/448601 for details of the underlying issue. The
// sequence of events that reproduce it are as follows:
// * Navigate top-level frame with one subframe.
// * Subframe navigates more than once before the top-level frame has had a
//   chance to complete the load.
// The subframe navigations cause the loading_frames_in_progress_ to drop down
// to 0, while the loading_progresses_ map is not reset.
TEST_F(WebContentsImplTestWithSiteIsolation, StartStopEventsBalance) {
  // For now, disable AvoidUnnecessaryBeforeUnloadCheckSync until its
  // expectations are updated.
  // TODO(crbug.com/396998476): Update expectations and remove this.
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitFromCommandLine(
      {}, {"AvoidUnnecessaryBeforeUnloadCheckSync"});

  // The bug manifests itself in regular mode as well, but browser-initiated
  // navigation of subframes is only possible in --site-per-process mode within
  // unit tests.
  const GURL initial_url("about:blank");
  const GURL main_url("http://www.chromium.org");
  const GURL foo_url("http://foo.chromium.org");
  const GURL bar_url("http://bar.chromium.org");
  TestRenderFrameHost* orig_rfh = main_test_rfh();

  // Use a WebContentsObserver to observe the behavior of the tab's spinner.
  LoadingWebContentsObserver observer(contents());

  // Navigate the main RenderFrame and commit. The frame should still be
  // loading.
  auto main_frame_navigation =
      NavigationSimulatorImpl::CreateBrowserInitiated(main_url, contents());
  main_frame_navigation->SetKeepLoading(true);
  main_frame_navigation->Commit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());
  EXPECT_TRUE(contents()->IsLoading());

  // The Observer callback implementations contain assertions to ensure that the
  // events arrive in the correct order.
  EXPECT_TRUE(observer.is_loading());

  // Create a child frame to navigate multiple times.
  TestRenderFrameHost* subframe = orig_rfh->AppendChild("subframe");

  // Navigate the child frame to about:blank, which will send DidStopLoading
  // message.
  NavigationSimulator::NavigateAndCommitFromDocument(initial_url, subframe);

  // Navigate the frame to another URL, which will send again
  // DidStartLoading and DidStopLoading messages.
  NavigationSimulator::NavigateAndCommitFromDocument(foo_url, subframe);

  // Since the main frame hasn't sent any DidStopLoading messages, it is
  // expected that the WebContents is still in loading state.
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(observer.is_loading());

  // After navigation, the RenderFrameHost may change.
  subframe = static_cast<TestRenderFrameHost*>(contents()
                                                   ->GetPrimaryFrameTree()
                                                   .root()
                                                   ->child_at(0)
                                                   ->current_frame_host());
  // Navigate the frame again, this time using LoadURLWithParams. This causes
  // RenderFrameHost to call into WebContents::DidStartLoading, which starts
  // the spinner.
  {
    auto navigation =
        NavigationSimulatorImpl::CreateBrowserInitiated(bar_url, contents());

    NavigationController::LoadURLParams load_params(bar_url);
    load_params.referrer = Referrer(GURL("http://referrer"),
                                    network::mojom::ReferrerPolicy::kDefault);
    load_params.transition_type = ui::PAGE_TRANSITION_MANUAL_SUBFRAME;
    load_params.extra_headers = "content-type: text/plain";
    load_params.load_type = NavigationController::LOAD_TYPE_DEFAULT;
    load_params.is_renderer_initiated = false;
    load_params.override_user_agent = NavigationController::UA_OVERRIDE_TRUE;
    load_params.frame_tree_node_id =
        subframe->frame_tree_node()->frame_tree_node_id();
    navigation->SetLoadURLParams(&load_params);

    navigation->Commit();
    subframe = static_cast<TestRenderFrameHost*>(
        navigation->GetFinalRenderFrameHost());
  }

  // At this point the status should still be loading, since the main frame
  // hasn't sent the DidstopLoading message yet.
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(observer.is_loading());

  // Send the DidStopLoading for the main frame and ensure it isn't loading
  // anymore.
  main_frame_navigation->StopLoading();
  EXPECT_FALSE(contents()->IsLoading());
  EXPECT_FALSE(observer.is_loading());
}

// Tests that WebContentsImpl::ShouldShowLoadingUI only reports main
// frame loads. Browser-initiated navigation of subframes is only possible in
// --site-per-process mode within unit tests.
TEST_F(WebContentsImplTestWithSiteIsolation, ShouldShowLoadingUI) {
  const GURL main_url("http://www.chromium.org");
  TestRenderFrameHost* orig_rfh = main_test_rfh();

  // Navigate the main RenderFrame and commit. The frame should still be
  // loading.
  auto navigation =
      NavigationSimulatorImpl::CreateBrowserInitiated(main_url, contents());
  navigation->SetKeepLoading(true);
  navigation->Commit();
  EXPECT_FALSE(contents()->CrossProcessNavigationPending());
  EXPECT_EQ(orig_rfh, main_test_rfh());
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(contents()->ShouldShowLoadingUI());

  // Send the DidStopLoading for the main frame and ensure it isn't loading
  // anymore.
  navigation->StopLoading();
  EXPECT_FALSE(contents()->IsLoading());
  EXPECT_FALSE(contents()->ShouldShowLoadingUI());

  // Create a child frame to navigate.
  TestRenderFrameHost* subframe = orig_rfh->AppendChild("subframe");

  // Navigate the child frame to about:blank, make sure the web contents is
  // marked as "loading" but not "showing loading UI".
  subframe->SendNavigateWithTransition(0, false, GURL("about:blank"),
                                       ui::PAGE_TRANSITION_AUTO_SUBFRAME);
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_FALSE(contents()->ShouldShowLoadingUI());
  static_cast<mojom::FrameHost*>(subframe)->DidStopLoading();
  EXPECT_FALSE(contents()->IsLoading());
}

// Ensure that WebContentsImpl does not stop loading too early when there still
// is a pending renderer. This can happen if a same-process non user-initiated
// navigation completes while there is an ongoing cross-process navigation.
// TODO(clamy): Rewrite that test when the renderer-initiated non-user-initiated
// navigation no longer kills the speculative RenderFrameHost. See
// https://crbug.com/889039.
TEST_F(WebContentsImplTest, DISABLED_NoEarlyStop) {
  const GURL kUrl1("http://www.chromium.org");
  const GURL kUrl2("http://www.google.com");
  const GURL kUrl3("http://www.chromium.org/foo");

  contents()->NavigateAndCommit(kUrl1);

  TestRenderFrameHost* current_rfh = main_test_rfh();

  // Start a browser-initiated cross-process navigation to |kUrl2|. The
  // WebContents should be loading.
  auto cross_process_navigation =
      NavigationSimulator::CreateBrowserInitiated(kUrl2, contents());
  cross_process_navigation->ReadyToCommit();
  TestRenderFrameHost* pending_rfh =
      contents()->GetSpeculativePrimaryMainFrame();
  EXPECT_TRUE(contents()->IsLoading());

  // The current RenderFrameHost starts a non user-initiated render-initiated
  // navigation. The WebContents should still be loading.
  auto same_process_navigation =
      NavigationSimulator::CreateRendererInitiated(kUrl3, current_rfh);
  same_process_navigation->SetHasUserGesture(false);
  same_process_navigation->Start();
  EXPECT_TRUE(contents()->IsLoading());

  // Simulate the commit and DidStopLoading from the renderer-initiated
  // navigation in the current RenderFrameHost. There should still be a pending
  // RenderFrameHost and the WebContents should still be loading.
  same_process_navigation->Commit();
  static_cast<mojom::FrameHost*>(current_rfh)->DidStopLoading();
  EXPECT_EQ(contents()->GetSpeculativePrimaryMainFrame(), pending_rfh);
  EXPECT_TRUE(contents()->IsLoading());

  // The same-process navigation should have committed.
  ASSERT_EQ(2, controller().GetEntryCount());
  EXPECT_EQ(kUrl3, controller().GetLastCommittedEntry()->GetURL());

  // Commit the cross-process navigation. The formerly pending RenderFrameHost
  // should now be the current RenderFrameHost and the WebContents should still
  // be loading.
  cross_process_navigation->Commit();
  EXPECT_FALSE(contents()->GetSpeculativePrimaryMainFrame());
  TestRenderFrameHost* new_current_rfh = main_test_rfh();
  EXPECT_EQ(new_current_rfh, pending_rfh);
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_EQ(3, controller().GetEntryCount());

  // Simulate the new current RenderFrameHost DidStopLoading. The WebContents
  // should now have stopped loading.
  static_cast<mojom::FrameHost*>(new_current_rfh)->DidStopLoading();
  EXPECT_EQ(main_test_rfh(), new_current_rfh);
  EXPECT_FALSE(contents()->IsLoading());
}

TEST_F(WebContentsImplTest, MediaWakeLock) {
  EXPECT_FALSE(has_audio_wake_lock());

  AudioStreamMonitor* monitor = contents()->audio_stream_monitor();

  // Ensure RenderFrame is initialized before simulating events coming from it.
  main_test_rfh()->InitializeRenderFrameIfNeeded();

  // Send a fake audio stream monitor notification.  The audio wake lock
  // should be created.
  monitor->set_was_recently_audible_for_testing(true);
  contents()->NotifyNavigationStateChanged(INVALIDATE_TYPE_AUDIO);
  EXPECT_TRUE(has_audio_wake_lock());

  // Send another fake notification, this time when WasRecentlyAudible() will
  // be false.  The wake lock should be released.
  monitor->set_was_recently_audible_for_testing(false);
  contents()->NotifyNavigationStateChanged(INVALIDATE_TYPE_AUDIO);
  EXPECT_FALSE(has_audio_wake_lock());

  main_test_rfh()->GetProcess()->SimulateCrash();

  // Verify that all the wake locks have been released.
  EXPECT_FALSE(has_audio_wake_lock());
}

TEST_F(WebContentsImplTest, StartBrowserControlsAnimation) {
  base::test::ScopedFeatureList feature_list(::features::kControlsInBrowser);
  NavigateAndCommit(GURL("https://www.example.com"));
  auto* widget_host = static_cast<TestRenderWidgetHost*>(
      main_test_rfh()->GetRenderWidgetHost());
  MockWidgetInputHandler* input_handler =
      widget_host->GetMockWidgetInputHandler();
  input_handler->GetAndResetDispatchedMessages();

  contents()->StartBrowserControlsAnimation(cc::BrowserControlsAnimationParams{
      .target_top_controls_visible_height = 100.f,
      .target_bottom_controls_visible_height = 50.f,
      .duration = base::Milliseconds(200),
      .curve = gfx::CubicBezier(0.25, -0.5, 0.75, 1.5),
  });

  MockWidgetInputHandler::MessageVector messages =
      input_handler->GetAndResetDispatchedMessages();
  ASSERT_EQ(1u, messages.size());
  MockWidgetInputHandler::DispatchedStartBrowserControlsAnimationMessage*
      message = messages[0]->ToStartBrowserControlsAnimation();
  ASSERT_TRUE(message);
  const cc::BrowserControlsAnimationParams& sent = message->params();
  EXPECT_EQ(100.f, sent.target_top_controls_visible_height);
  EXPECT_EQ(50.f, sent.target_bottom_controls_visible_height);
  EXPECT_EQ(base::Milliseconds(200), sent.duration);
  EXPECT_DOUBLE_EQ(0.25, sent.curve.GetX1());
  EXPECT_DOUBLE_EQ(-0.5, sent.curve.GetY1());
  EXPECT_DOUBLE_EQ(0.75, sent.curve.GetX2());
  EXPECT_DOUBLE_EQ(1.5, sent.curve.GetY2());
}

TEST_F(WebContentsImplTest, StartBrowserControlsAnimationIgnoredWhenNotLive) {
  base::test::ScopedFeatureList feature_list(::features::kControlsInBrowser);
  NavigateAndCommit(GURL("https://www.example.com"));
  auto* widget_host = static_cast<TestRenderWidgetHost*>(
      main_test_rfh()->GetRenderWidgetHost());
  MockWidgetInputHandler* input_handler =
      widget_host->GetMockWidgetInputHandler();
  main_test_rfh()->GetProcess()->SimulateCrash();
  ASSERT_FALSE(main_test_rfh()->IsRenderFrameLive());
  input_handler->GetAndResetDispatchedMessages();

  contents()->StartBrowserControlsAnimation(
      cc::BrowserControlsAnimationParams());

  EXPECT_TRUE(input_handler->GetAndResetDispatchedMessages().empty());
}

TEST_F(WebContentsImplTest, MarkAudible) {
  AudioStreamMonitor* monitor = contents()->audio_stream_monitor();
  EXPECT_FALSE(monitor->IsCurrentlyAudible());

  base::ScopedClosureRunner audible_closure = contents()->MarkAudible();
  EXPECT_TRUE(monitor->IsCurrentlyAudible());

  audible_closure.RunAndReset();
  EXPECT_FALSE(monitor->IsCurrentlyAudible());
}

// Test that the WebContentsObserver is notified when text is copied to the
// clipboard for a given RenderFrameHost.
TEST_F(WebContentsImplTest, OnTextCopiedToClipboard) {
  TestWebContentsObserver observer(contents());
  TestRenderFrameHost* rfh = main_test_rfh();
  const std::u16string copied_text = u"copied_text";

  rfh->OnTextCopiedToClipboard(copied_text);

  EXPECT_EQ(copied_text, observer.text_copied_to_clipboard());
}

TEST_F(WebContentsImplTest, ThemeColorChangeDependingOnFirstVisiblePaint) {
  TestWebContentsObserver observer(contents());
  TestRenderFrameHost* rfh = main_test_rfh();
  rfh->InitializeRenderFrameIfNeeded();

  EXPECT_EQ(std::nullopt, contents()->GetThemeColor());
  EXPECT_EQ(0, observer.theme_color_change_calls());

  // Theme color changes should not propagate past the WebContentsImpl before
  // the first visually non-empty paint has occurred.
  rfh->DidChangeThemeColor(SK_ColorRED);

  EXPECT_EQ(SK_ColorRED, contents()->GetThemeColor());
  EXPECT_EQ(0, observer.theme_color_change_calls());

  // Simulate that the first visually non-empty paint has occurred. This will
  // propagate the current theme color to the delegates.
  rfh->GetPage().OnFirstVisuallyNonEmptyPaint();

  EXPECT_EQ(SK_ColorRED, contents()->GetThemeColor());
  EXPECT_EQ(1, observer.theme_color_change_calls());

  // Additional changes made by the web contents should propagate as well.
  rfh->DidChangeThemeColor(SK_ColorGREEN);

  EXPECT_EQ(SK_ColorGREEN, contents()->GetThemeColor());
  EXPECT_EQ(2, observer.theme_color_change_calls());
}

TEST_F(WebContentsImplTest, ParseDownloadHeaders) {
  download::DownloadUrlParameters::RequestHeadersType request_headers =
      WebContentsImpl::ParseDownloadHeaders("A: 1\r\nB: 2\r\nC: 3\r\n\r\n");
  ASSERT_EQ(3u, request_headers.size());
  EXPECT_EQ("A", request_headers[0].first);
  EXPECT_EQ("1", request_headers[0].second);
  EXPECT_EQ("B", request_headers[1].first);
  EXPECT_EQ("2", request_headers[1].second);
  EXPECT_EQ("C", request_headers[2].first);
  EXPECT_EQ("3", request_headers[2].second);

  request_headers = WebContentsImpl::ParseDownloadHeaders("A:1\r\nA:2\r\n");
  ASSERT_EQ(2u, request_headers.size());
  EXPECT_EQ("A", request_headers[0].first);
  EXPECT_EQ("1", request_headers[0].second);
  EXPECT_EQ("A", request_headers[1].first);
  EXPECT_EQ("2", request_headers[1].second);

  request_headers = WebContentsImpl::ParseDownloadHeaders("A 1\r\nA: 2");
  ASSERT_EQ(1u, request_headers.size());
  EXPECT_EQ("A", request_headers[0].first);
  EXPECT_EQ("2", request_headers[0].second);

  request_headers = WebContentsImpl::ParseDownloadHeaders("A: 1");
  ASSERT_EQ(1u, request_headers.size());
  EXPECT_EQ("A", request_headers[0].first);
  EXPECT_EQ("1", request_headers[0].second);

  request_headers = WebContentsImpl::ParseDownloadHeaders("A 1");
  ASSERT_EQ(0u, request_headers.size());
}

// CHECKs should occur when `WebContentsImpl::DidLoadResourceFromMemoryCache()`
// is called with RequestDestinations that can only correspond to navigations.
TEST_F(WebContentsImplTest, DidLoadResourceFromMemoryCache_NavigationCheck) {
  const GURL kImgUrl("https://www.example.com/image.png");

  EXPECT_CHECK_DEATH(contents()->DidLoadResourceFromMemoryCache(
      main_test_rfh(), kImgUrl, "GET", "image/png",
      network::mojom::RequestDestination::kDocument,
      /*include_credentials=*/false));

  EXPECT_CHECK_DEATH(contents()->DidLoadResourceFromMemoryCache(
      main_test_rfh(), kImgUrl, "GET", "image/png",
      network::mojom::RequestDestination::kIframe,
      /*include_credentials=*/false));
}

// Regression test for crbug.com/347934841#comment3 to ensure that if
// `WebContentsImpl::DidLoadResourceFromMemoryCache()` is called with a
// `request_destination` parameter value of
// `network::mojom::RequestDestination::kObject` or
// `network::mojom::RequestDestination::kEmbed`, a CHECK does not occur since
// those can correspond to both navigations and resource loads.
TEST_F(WebContentsImplTest,
       DidLoadResourceFromMemoryCache_BypassNavigationCheck) {
  mojo::PendingRemote<network::mojom::NetworkContext> network_context_remote;
  MockNetworkContext mock_network_context(
      network_context_remote.InitWithNewPipeAndPassReceiver());
  auto* storage_partition_impl = static_cast<StoragePartitionImpl*>(
      GetBrowserContext()->GetDefaultStoragePartition());
  storage_partition_impl->SetNetworkContextForTesting(
      std::move(network_context_remote));

  const GURL kImgUrl("https://www.example.com/image.png");
  const std::string kGet = "GET";

  for (const auto destination : {network::mojom::RequestDestination::kObject,
                                 network::mojom::RequestDestination::kEmbed}) {
    SCOPED_TRACE(static_cast<int>(destination));

    base::test::TestFuture<void> signal;

    // If the NotifyExternalCacheHit call is reached then we know the CHECKs
    // were evaluated but didn't trigger.
    EXPECT_CALL(
        mock_network_context,
        NotifyExternalCacheHit(kImgUrl, kGet, ::testing::_, ::testing::_))
        .WillOnce(base::test::InvokeFuture(signal));

    contents()->DidLoadResourceFromMemoryCache(main_test_rfh(), kImgUrl, kGet,
                                               "image/png", destination,
                                               /*include_credentials=*/false);
    EXPECT_TRUE(signal.Wait());
  }
}

namespace {

class TestJavaScriptDialogManager : public JavaScriptDialogManager,
                                    public WebContentsDelegate {
 public:
  TestJavaScriptDialogManager() = default;

  TestJavaScriptDialogManager(const TestJavaScriptDialogManager&) = delete;
  TestJavaScriptDialogManager& operator=(const TestJavaScriptDialogManager&) =
      delete;

  ~TestJavaScriptDialogManager() override = default;

  size_t reset_count() { return reset_count_; }

  void set_on_cancel_dialogs(base::RepeatingClosure callback) {
    on_cancel_dialogs_ = std::move(callback);
  }

  // WebContentsDelegate

  JavaScriptDialogManager* GetJavaScriptDialogManager(
      WebContents* source) override {
    return this;
  }

  // JavaScriptDialogManager

  void RunJavaScriptDialog(WebContents* web_contents,
                           RenderFrameHost* render_frame_host,
                           JavaScriptDialogType dialog_type,
                           const std::u16string& message_text,
                           const std::u16string& default_prompt_text,
                           DialogClosedCallback callback,
                           bool* did_suppress_message) override {
    *did_suppress_message = true;
  }

  void RunBeforeUnloadDialog(WebContents* web_contents,
                             RenderFrameHost* render_frame_host,
                             bool is_reload,
                             DialogClosedCallback callback) override {}

  bool HandleJavaScriptDialog(WebContents* web_contents,
                              bool accept,
                              const std::u16string* prompt_override) override {
    return true;
  }

  void CancelDialogs(WebContents* web_contents, bool reset_state) override {
    if (reset_state) {
      ++reset_count_;
    }
    if (on_cancel_dialogs_) {
      on_cancel_dialogs_.Run();
    }
  }

 private:
  size_t reset_count_ = 0;
  base::RepeatingClosure on_cancel_dialogs_;
};

class StubBrowserPluginGuestManager : public BrowserPluginGuestManager {
 public:
  explicit StubBrowserPluginGuestManager(WebContents* guest) : guest_(guest) {}

  bool ForEachGuest(WebContents* owner_web_contents,
                    base::FunctionRef<bool(WebContents*)> fn) override {
    return fn(guest_);
  }

 private:
  raw_ptr<WebContents> guest_;
};

class GuestManagerTestBrowserContext : public TestBrowserContext {
 public:
  void set_guest_manager(BrowserPluginGuestManager* guest_manager) {
    guest_manager_ = guest_manager;
  }

  BrowserPluginGuestManager* GetGuestManager() override {
    return guest_manager_;
  }

 private:
  raw_ptr<BrowserPluginGuestManager> guest_manager_ = nullptr;
};

}  // namespace

TEST_F(WebContentsImplTest, ResetJavaScriptDialogOnUserNavigate) {
  const GURL kUrl("http://www.google.com");
  const GURL kUrl2("http://www.google.com/sub");
  TestJavaScriptDialogManager dialog_manager;
  contents()->SetDelegate(&dialog_manager);
  contents()->created_dialog_since_last_cancel_ = true;
  // A user-initiated navigation.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), kUrl);
  EXPECT_EQ(1u, dialog_manager.reset_count());

  contents()->created_dialog_since_last_cancel_ = true;
  // An automatic navigation.
  auto navigation =
      NavigationSimulator::CreateRendererInitiated(kUrl2, main_test_rfh());
  navigation->SetHasUserGesture(false);
  navigation->Commit();
  if (CanSameSiteMainFrameNavigationsChangeRenderFrameHosts()) {
    // If we changed RenderFrameHost on a renderer-initiated navigation above,
    // we would trigger RenderFrameHostManager::UnloadOldFrame, similar to the
    // first (user/browser-initiated) navigation, which will trigger dialog
    // cancellations and increment the reset_count to 2.
    EXPECT_EQ(2u, dialog_manager.reset_count());
  } else {
    EXPECT_EQ(1u, dialog_manager.reset_count());
  }

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       CancelActiveAndPendingDialogsPreventsWebContentsDestruction) {
  TestJavaScriptDialogManager dialog_manager;
  dialog_manager.set_on_cancel_dialogs(
      base::BindLambdaForTesting([this] { DeleteContents(); }));
  contents()->SetDelegate(&dialog_manager);
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, base::DoNothing());

  EXPECT_CHECK_DEATH_WITH(contents()->CancelActiveAndPendingDialogs(),
                          "prevent_destruction_");

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       CancelGuestDialogsPreventsEmbedderWebContentsDestruction) {
  GuestManagerTestBrowserContext guest_browser_context;
  std::unique_ptr<TestWebContents> embedder =
      TestWebContents::Create(&guest_browser_context, nullptr);
  std::unique_ptr<TestWebContents> guest =
      TestWebContents::Create(&guest_browser_context, nullptr);
  StubBrowserPluginGuestManager guest_manager(guest.get());
  guest_browser_context.set_guest_manager(&guest_manager);
  embedder->CreateBrowserPluginEmbedderIfNecessary();

  // Only the guest has a dialog so `embedder->CancelDialogManagerDialogs()`
  // returns early and `CancelActiveAndPendingDialogs()`'s own guard is tested.
  TestJavaScriptDialogManager guest_dialog_manager;
  guest_dialog_manager.set_on_cancel_dialogs(
      base::BindLambdaForTesting([&] { embedder.reset(); }));
  guest->SetDelegate(&guest_dialog_manager);
  guest->RunJavaScriptDialog(
      guest->GetPrimaryMainFrame(), u"msg", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, base::DoNothing());

  EXPECT_CHECK_DEATH_WITH(embedder->CancelActiveAndPendingDialogs(),
                          "prevent_destruction_");

  guest->SetDelegate(nullptr);
  guest_browser_context.set_guest_manager(nullptr);
}

TEST_F(WebContentsImplTest,
       CommitPendingCancelModalDialogsPreventsWebContentsDestruction) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.test/"));

  TestJavaScriptDialogManager dialog_manager;
  dialog_manager.set_on_cancel_dialogs(
      base::BindLambdaForTesting([this] { DeleteContents(); }));
  contents()->SetDelegate(&dialog_manager);
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, base::DoNothing());

  EXPECT_CHECK_DEATH_WITH(NavigationSimulator::NavigateAndCommitFromBrowser(
                              contents(), GURL("http://b.test/")),
                          "prevent_destruction_");

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, DevToolsOnlyDialogCanceledOnNavigationStart) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.test/"));
  contents()->SetDelegate(nullptr);

  class MinimalDevToolsClient : public DevToolsAgentHostClient {
   public:
    void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                                 base::span<const uint8_t> message) override {}
    void AgentHostClosed(DevToolsAgentHost* agent_host) override {}
  };

  MinimalDevToolsClient client;
  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetOrCreateFor(contents());
  agent_host->AttachClient(&client);
  agent_host->DispatchProtocolMessage(
      &client, base::as_byte_span(
                   std::string_view(R"({"id":1,"method":"Page.enable"})")));

  // Add a subframe so we can verify subframe DidStartNavigation does not
  // cancel a primary main frame dialog (mirroring TabModalDialogManager).
  TestRenderFrameHost* subframe = main_test_rfh()->AppendChild("child");
  NavigationSimulator::NavigateAndCommitFromDocument(GURL("http://a.test/sub"),
                                                     subframe);

  // Open a DevTools-only alert() dialog.
  base::test::TestFuture<bool, const std::u16string&> dialog1;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg1", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, dialog1.GetCallback());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog1.IsReady());

  // Starting a subframe navigation must not cancel the dialog.
  auto subframe_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("http://a.test/sub2"), subframe);
  subframe_nav->Start();
  EXPECT_FALSE(dialog1.IsReady());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  subframe_nav->Fail(net::ERR_ABORTED);

  // Starting a primary main frame cross-document navigation cancels it.
  auto main_nav = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://b.test/"), contents());
  main_nav->Start();
  ASSERT_TRUE(dialog1.IsReady());
  EXPECT_FALSE(dialog1.Get<0>());
  EXPECT_FALSE(contents()->IsJavaScriptDialogShowing());
  main_nav->Commit();

  // Starting a primary main frame same-document navigation also cancels it.
  base::test::TestFuture<bool, const std::u16string&> dialog2;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg2", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, dialog2.GetCallback());
  EXPECT_FALSE(dialog2.IsReady());
  auto same_doc_nav = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://b.test/#section"), contents());
  same_doc_nav->CommitSameDocument();
  ASSERT_TRUE(dialog2.IsReady());
  EXPECT_FALSE(dialog2.Get<0>());

  // Detaching the client cancels an open DevTools-only dialog.
  base::test::TestFuture<bool, const std::u16string&> dialog3;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg3", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, dialog3.GetCallback());
  EXPECT_FALSE(dialog3.IsReady());

  agent_host->DetachClient(&client);
  ASSERT_TRUE(dialog3.IsReady());
  EXPECT_FALSE(dialog3.Get<0>());
}

TEST_F(WebContentsImplTest, DevToolsOnlyBeforeUnloadDialogLifecycle) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.test/"));
  contents()->SetDelegate(nullptr);

  class MinimalDevToolsClient : public DevToolsAgentHostClient {
   public:
    void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                                 base::span<const uint8_t> message) override {}
    void AgentHostClosed(DevToolsAgentHost* agent_host) override {}
  };

  MinimalDevToolsClient client;
  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetOrCreateFor(contents());
  agent_host->AttachClient(&client);
  agent_host->DispatchProtocolMessage(
      &client, base::as_byte_span(
                   std::string_view(R"({"id":1,"method":"Page.enable"})")));

  // Beforeunload dialogs are not canceled by DidStartNavigation (matching
  // TabModalDialogManager, which delegates them to AppModalDialogManager), but
  // are canceled by CancelActiveAndPendingDialogs(), CommitPending(), and
  // WebContents destruction.
  base::test::TestFuture<bool, const std::u16string&> beforeunload1;
  contents()->RunBeforeUnloadConfirm(main_test_rfh(), /*is_reload=*/false,
                                     beforeunload1.GetCallback());
  EXPECT_FALSE(beforeunload1.IsReady());

  auto same_doc_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("http://a.test/#hash"), main_test_rfh());
  same_doc_nav->SetHasUserGesture(false);
  same_doc_nav->CommitSameDocument();
  EXPECT_FALSE(beforeunload1.IsReady());

  auto cross_doc_nav = NavigationSimulator::CreateRendererInitiated(
      GURL("http://b.test/"), main_test_rfh());
  cross_doc_nav->SetHasUserGesture(false);
  cross_doc_nav->Start();
  EXPECT_FALSE(beforeunload1.IsReady());
  cross_doc_nav->Fail(net::ERR_ABORTED);

  contents()->CancelActiveAndPendingDialogs();
  ASSERT_TRUE(beforeunload1.IsReady());
  EXPECT_FALSE(beforeunload1.Get<0>());

  // Committing a cross-document navigation cancels a pending beforeunload
  // dialog (via CancelModalDialogsForRenderManager /
  // DidNavigateAnyFramePostCommit).
  base::test::TestFuture<bool, const std::u16string&> beforeunload2;
  contents()->RunBeforeUnloadConfirm(main_test_rfh(), /*is_reload=*/false,
                                     beforeunload2.GetCallback());
  EXPECT_FALSE(beforeunload2.IsReady());
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://c.test/"));
  ASSERT_TRUE(beforeunload2.IsReady());
  EXPECT_FALSE(beforeunload2.Get<0>());

  // Beforeunload dialog is also cleanly canceled during WebContents
  // destruction.
  base::test::TestFuture<bool, const std::u16string&> beforeunload3;
  contents()->RunBeforeUnloadConfirm(main_test_rfh(), /*is_reload=*/false,
                                     beforeunload3.GetCallback());
  EXPECT_FALSE(beforeunload3.IsReady());
  DeleteContents();
  ASSERT_TRUE(beforeunload3.IsReady());
  EXPECT_FALSE(beforeunload3.Get<0>());
}

TEST_F(WebContentsImplTest, DevToolsOnlyDialogMultipleSessions) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.test/"));
  contents()->SetDelegate(nullptr);

  class MinimalDevToolsClient : public DevToolsAgentHostClient {
   public:
    void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                                 base::span<const uint8_t> message) override {}
    void AgentHostClosed(DevToolsAgentHost* agent_host) override {}
  };

  MinimalDevToolsClient client1;
  MinimalDevToolsClient client2;
  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetOrCreateFor(contents());
  agent_host->AttachClient(&client1);
  agent_host->AttachClient(&client2);
  agent_host->DispatchProtocolMessage(
      &client1, base::as_byte_span(
                    std::string_view(R"({"id":1,"method":"Page.enable"})")));
  agent_host->DispatchProtocolMessage(
      &client2, base::as_byte_span(
                    std::string_view(R"({"id":1,"method":"Page.enable"})")));

  // Disabling Page on one session leaves the dialog open for the remaining
  // enabled session to handle.
  base::test::TestFuture<bool, const std::u16string&> dialog1;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg1", u"", JAVASCRIPT_DIALOG_TYPE_CONFIRM,
      /*disable_third_party_subframe_suppresion=*/false, dialog1.GetCallback());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog1.IsReady());

  agent_host->DispatchProtocolMessage(
      &client1, base::as_byte_span(
                    std::string_view(R"({"id":2,"method":"Page.disable"})")));
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog1.IsReady());

  agent_host->DispatchProtocolMessage(
      &client2, base::as_byte_span(std::string_view(
                    R"({"id":2,"method":"Page.handleJavaScriptDialog",)"
                    R"("params":{"accept":true}})")));
  ASSERT_TRUE(dialog1.IsReady());
  EXPECT_TRUE(dialog1.Get<0>());
  EXPECT_FALSE(contents()->IsJavaScriptDialogShowing());

  // Re-enable client1 and verify the dialog is only canceled once the last
  // enabled session detaches.
  agent_host->DispatchProtocolMessage(
      &client1, base::as_byte_span(
                    std::string_view(R"({"id":3,"method":"Page.enable"})")));
  base::test::TestFuture<bool, const std::u16string&> dialog2;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg2", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, dialog2.GetCallback());
  EXPECT_FALSE(dialog2.IsReady());

  agent_host->DetachClient(&client1);
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog2.IsReady());

  agent_host->DetachClient(&client2);
  ASSERT_TRUE(dialog2.IsReady());
  EXPECT_FALSE(dialog2.Get<0>());
}

TEST_F(WebContentsImplTest, DevToolsDialogOnDisconnectWebContents) {
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("http://a.test/"));
  contents()->SetDelegate(nullptr);

  class MinimalDevToolsClient : public DevToolsAgentHostClient {
   public:
    void DispatchProtocolMessage(DevToolsAgentHost* agent_host,
                                 base::span<const uint8_t> message) override {}
    void AgentHostClosed(DevToolsAgentHost* agent_host) override {}
  };

  MinimalDevToolsClient client;
  scoped_refptr<DevToolsAgentHost> agent_host =
      DevToolsAgentHost::GetOrCreateFor(contents());
  agent_host->AttachClient(&client);
  agent_host->DispatchProtocolMessage(
      &client, base::as_byte_span(
                   std::string_view(R"({"id":1,"method":"Page.enable"})")));

  // Disconnecting from WebContents posts an asynchronous cancellation for a
  // DevTools-only dialog (avoiding synchronous observer notifications during
  // PrerenderHost::Activate()) so the disconnected WebContents is not left
  // blocked.
  base::test::TestFuture<bool, const std::u16string&> dialog1;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg1", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false, dialog1.GetCallback());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog1.IsReady());

  agent_host->DisconnectWebContents();
  EXPECT_FALSE(dialog1.IsReady());
  ASSERT_TRUE(dialog1.Wait());
  EXPECT_FALSE(dialog1.Get<0>());
  EXPECT_FALSE(contents()->IsJavaScriptDialogShowing());

  // Reconnecting to a WebContents still works and handles subsequent dialogs.
  agent_host->ConnectWebContents(contents());

  // If the dialog is canceled via CancelActiveAndPendingDialogs() before the
  // deferred disconnect task runs (as happens on prerender activation commit),
  // a new dialog opened afterward is not canceled by the stale task.
  base::test::TestFuture<bool, const std::u16string&> dialog1b;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg1b", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false,
      dialog1b.GetCallback());
  agent_host->DisconnectWebContents();
  contents()->CancelActiveAndPendingDialogs();
  ASSERT_TRUE(dialog1b.IsReady());
  EXPECT_FALSE(dialog1b.Get<0>());

  auto flush_ui_tasks = [] {
    base::RunLoop run_loop;
    GetUIThreadTaskRunner({})->PostTask(FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  };

  agent_host->ConnectWebContents(contents());
  base::test::TestFuture<bool, const std::u16string&> dialog1c;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg1c", u"", JAVASCRIPT_DIALOG_TYPE_ALERT,
      /*disable_third_party_subframe_suppresion=*/false,
      dialog1c.GetCallback());
  flush_ui_tasks();
  EXPECT_FALSE(dialog1c.IsReady());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  agent_host->DispatchProtocolMessage(
      &client, base::as_byte_span(std::string_view(
                   R"({"id":2,"method":"Page.handleJavaScriptDialog",)"
                   R"("params":{"accept":true}})")));
  ASSERT_TRUE(dialog1c.IsReady());
  EXPECT_TRUE(dialog1c.Get<0>());

  // With a non-DevTools dialog manager, DisconnectWebContents leaves the
  // browser-handled dialog open and drops DevTools' pending callback once the
  // deferred task runs without affecting a reconnected WebContents.
  class HoldingDialogManager : public TestJavaScriptDialogManager {
   public:
    void RunJavaScriptDialog(WebContents* web_contents,
                             RenderFrameHost* render_frame_host,
                             JavaScriptDialogType dialog_type,
                             const std::u16string& message_text,
                             const std::u16string& default_prompt_text,
                             DialogClosedCallback callback,
                             bool* did_suppress_message) override {
      *did_suppress_message = false;
      held_callback_ = std::move(callback);
    }

    DialogClosedCallback held_callback_;
  };

  HoldingDialogManager dialog_manager;
  contents()->SetDelegate(&dialog_manager);

  base::test::TestFuture<bool, const std::u16string&> dialog2;
  contents()->RunJavaScriptDialog(
      main_test_rfh(), u"msg2", u"", JAVASCRIPT_DIALOG_TYPE_CONFIRM,
      /*disable_third_party_subframe_suppresion=*/false, dialog2.GetCallback());
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog2.IsReady());

  std::unique_ptr<WebContents> second_contents = CreateTestWebContents();
  NavigationSimulator::NavigateAndCommitFromBrowser(second_contents.get(),
                                                    GURL("http://b.test/"));

  agent_host->DisconnectWebContents();
  agent_host->ConnectWebContents(second_contents.get());
  flush_ui_tasks();
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog2.IsReady());

  // Page.handleJavaScriptDialog on the reconnected WebContents must not close
  // the pre-disconnect dialog on the original WebContents.
  agent_host->DispatchProtocolMessage(
      &client, base::as_byte_span(std::string_view(
                   R"({"id":3,"method":"Page.handleJavaScriptDialog",)"
                   R"("params":{"accept":true}})")));
  EXPECT_TRUE(contents()->IsJavaScriptDialogShowing());
  EXPECT_FALSE(dialog2.IsReady());

  std::move(dialog_manager.held_callback_).Run(true, std::u16string());
  ASSERT_TRUE(dialog2.IsReady());
  EXPECT_TRUE(dialog2.Get<0>());
  EXPECT_FALSE(contents()->IsJavaScriptDialogShowing());

  contents()->SetDelegate(nullptr);
  agent_host->DetachClient(&client);
}

TEST_F(WebContentsImplTest, StartingSandboxFlags) {
  WebContents::CreateParams params(browser_context());
  network::mojom::WebSandboxFlags expected_flags =
      network::mojom::WebSandboxFlags::kPopups |
      network::mojom::WebSandboxFlags::kModals |
      network::mojom::WebSandboxFlags::kTopNavigation;
  params.starting_sandbox_flags = expected_flags;
  std::unique_ptr<WebContentsImpl> new_contents(
      WebContentsImpl::CreateWithOpener(params, nullptr));
  FrameTreeNode* root = new_contents->GetPrimaryFrameTree().root();
  network::mojom::WebSandboxFlags pending_flags =
      root->pending_frame_policy().sandbox_flags;
  EXPECT_EQ(pending_flags, expected_flags);
  network::mojom::WebSandboxFlags effective_flags =
      root->effective_frame_policy().sandbox_flags;
  EXPECT_EQ(effective_flags, expected_flags);
}

TEST_F(WebContentsImplTest, PrivilegedParams) {
  // Unset by default: an ordinary WebContents carries no privileged
  // declaration.
  EXPECT_FALSE(contents()->privileged_params().has_value());

  WebContents::CreateParams params(browser_context());
  WebContents::PrivilegedParams privileged_params;
  privileged_params.feature_id = 7;
  privileged_params.disallow_service_worker_control = true;
  privileged_params.disallow_shared_workers = true;
  params.privileged_params = privileged_params;
  std::unique_ptr<WebContentsImpl> new_contents(
      WebContentsImpl::CreateWithOpener(params, nullptr));
  ASSERT_TRUE(new_contents->privileged_params().has_value());
  EXPECT_EQ(new_contents->privileged_params()->feature_id, 7);
  EXPECT_TRUE(
      new_contents->privileged_params()->disallow_service_worker_control);
  EXPECT_TRUE(new_contents->privileged_params()->disallow_shared_workers);
  EXPECT_TRUE(new_contents->IsPrivileged());
  EXPECT_TRUE(new_contents->DoesWebContentsDisallowServiceWorkerControl());
  EXPECT_TRUE(new_contents->DoesWebContentsDisallowSharedWorkers());
}

// Worker restrictions set directly on CreateParams must not make the
// WebContents privileged.
TEST_F(WebContentsImplTest, WorkerRestrictionsWithoutPrivilege) {
  EXPECT_FALSE(contents()->DoesWebContentsDisallowServiceWorkerControl());
  EXPECT_FALSE(contents()->DoesWebContentsDisallowSharedWorkers());

  WebContents::CreateParams params(browser_context());
  params.disallow_service_worker_control = true;
  params.disallow_shared_workers = true;
  std::unique_ptr<WebContentsImpl> new_contents(
      WebContentsImpl::CreateWithOpener(params, nullptr));
  EXPECT_FALSE(new_contents->IsPrivileged());
  EXPECT_FALSE(new_contents->GetPrivilegedContentsFeatureId().has_value());
  EXPECT_TRUE(new_contents->DoesWebContentsDisallowServiceWorkerControl());
  EXPECT_TRUE(new_contents->DoesWebContentsDisallowSharedWorkers());
}

TEST_F(WebContentsImplTest, DidFirstVisuallyNonEmptyPaint) {
  TestWebContentsObserver observer(contents());

  contents()->GetPrimaryPage().OnFirstVisuallyNonEmptyPaint();

  EXPECT_TRUE(observer.observed_did_first_visually_non_empty_paint());
}

TEST_F(WebContentsImplTest, DidChangeVerticalScrollDirection) {
  TestWebContentsObserver observer(contents());

  EXPECT_FALSE(observer.last_vertical_scroll_direction().has_value());

  contents()->OnVerticalScrollDirectionChanged(
      viz::VerticalScrollDirection::kUp);

  EXPECT_EQ(viz::VerticalScrollDirection::kUp,
            observer.last_vertical_scroll_direction().value());
}

TEST_F(WebContentsImplTest, HandleContextMenuDelegate) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost& main_rfh = *main_test_rfh();
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_))
      .WillOnce(::testing::Return(true));

  ContextMenuParams params;
  contents()->ShowContextMenu(main_rfh, mojo::NullAssociatedRemote(), params,
                              /*coords_transformed_to_root=*/true);

  contents()->SetDelegate(nullptr);
}

namespace {

class TestContextMenuClient : public blink::mojom::ContextMenuClient {
 public:
  TestContextMenuClient() = default;
  ~TestContextMenuClient() override = default;

  mojo::PendingAssociatedRemote<blink::mojom::ContextMenuClient>
  BindNewEndpointAndPassDedicatedRemote() {
    receiver_.reset();
    closed_ = false;
    actions_.clear();
    closed_links_.clear();
    return receiver_.BindNewEndpointAndPassDedicatedRemote();
  }

  // blink::mojom::ContextMenuClient:
  void CustomContextMenuAction(uint32_t action) override {
    actions_.push_back(action);
  }

  void ContextMenuClosed(const GURL& link_followed) override {
    closed_ = true;
    closed_links_.push_back(link_followed);
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  bool closed() const { return closed_; }
  const std::vector<uint32_t>& actions() const { return actions_; }
  const std::vector<GURL>& closed_links() const { return closed_links_; }

 private:
  mojo::AssociatedReceiver<blink::mojom::ContextMenuClient> receiver_{this};
  bool closed_ = false;
  std::vector<uint32_t> actions_;
  std::vector<GURL> closed_links_;
};

class CapturingContextMenuDelegate : public WebContentsDelegate {
 public:
  // WebContentsDelegate:
  bool HandleContextMenu(RenderFrameHost& render_frame_host,
                         const ContextMenuParams& params) override {
    last_params_ = params;
    return true;
  }

  const ContextMenuParams& last_params() const { return last_params_; }

 private:
  ContextMenuParams last_params_;
};

}  // namespace

TEST_F(WebContentsImplTest, ShowContextMenuPermissionExclusionArea) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost& main_rfh = *main_test_rfh();
  auto* permission_controller =
      PermissionControllerImpl::FromBrowserContext(browser_context());
  TestContextMenuClient client;

  // When container bounds are empty while an exclusion area is active, fail
  // closed and suppress the context menu.
  ASSERT_TRUE(contents()->GetContainerBounds().IsEmpty());
  permission_controller->set_exclusion_area_bounds_for_tests(
      gfx::Rect(50, 50, 200, 200));
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams empty_bounds_params;
  empty_bounds_params.x = 400;
  empty_bounds_params.y = 300;
  contents()->ShowContextMenu(main_rfh,
                              client.BindNewEndpointAndPassDedicatedRemote(),
                              empty_bounds_params,
                              /*coords_transformed_to_root=*/true);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());

#if BUILDFLAG(IS_ANDROID)
  ui::ViewAndroid* native_view = contents()->GetNativeView();
  ASSERT_TRUE(native_view);
  native_view->SetLayoutForTesting(0, 0, 800, 600);
#else
  contents()->Resize(gfx::Rect(0, 0, 800, 600));
#endif
  gfx::Rect client_area = contents()->GetContainerBounds();
  ASSERT_FALSE(client_area.IsEmpty());
  permission_controller->set_exclusion_area_bounds_for_tests(
      gfx::Rect(client_area.x() + 50, client_area.y() + 50, 200, 200));

  // A context menu request whose coordinates could not be mapped to root space
  // while an exclusion area is active should be suppressed and notify the
  // client.
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams untransformed_params;
  untransformed_params.x = 400;
  untransformed_params.y = 300;
  contents()->ShowContextMenu(main_rfh,
                              client.BindNewEndpointAndPassDedicatedRemote(),
                              untransformed_params,
                              /*coords_transformed_to_root=*/false);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());

  // A context menu request whose screen coordinates fall inside the active
  // permission exclusion area should be suppressed and notify the client.
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams intersecting_params;
  intersecting_params.x = 100;
  intersecting_params.y = 100;
  contents()->ShowContextMenu(main_rfh,
                              client.BindNewEndpointAndPassDedicatedRemote(),
                              intersecting_params,
                              /*coords_transformed_to_root=*/true);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());

  // A context menu request with negative coordinates while an exclusion area
  // is active should also be suppressed and notify the client.
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams negative_params;
  negative_params.x = 15;
  negative_params.y = -40;
  contents()->ShowContextMenu(
      main_rfh, client.BindNewEndpointAndPassDedicatedRemote(), negative_params,
      /*coords_transformed_to_root=*/true);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());

  // A context menu request on the exclusive right/bottom container edge while
  // an exclusion area is active should also be suppressed and notify the
  // client (e.g., so it cannot slip past a full-container exclusion area).
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams right_edge_params;
  right_edge_params.x = client_area.width();
  right_edge_params.y = 300;
  contents()->ShowContextMenu(main_rfh,
                              client.BindNewEndpointAndPassDedicatedRemote(),
                              right_edge_params,
                              /*coords_transformed_to_root=*/true);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());

  // A context menu request from a hidden WebContents should be suppressed.
  // WebContents must be marked visible once before its visibility can change.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
  ASSERT_EQ(Visibility::HIDDEN, contents()->GetVisibility());
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_)).Times(0);
  ContextMenuParams hidden_params;
  hidden_params.x = 400;
  hidden_params.y = 300;
  contents()->ShowContextMenu(
      main_rfh, client.BindNewEndpointAndPassDedicatedRemote(), hidden_params,
      /*coords_transformed_to_root=*/true);
  client.FlushForTesting();
  EXPECT_TRUE(client.closed());
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);

  // A context menu request outside the exclusion area should proceed.
  EXPECT_CALL(delegate, HandleContextMenu(::testing::_, ::testing::_))
      .WillOnce(::testing::Return(true));
  ContextMenuParams safe_params;
  safe_params.x = 400;
  safe_params.y = 300;
  contents()->ShowContextMenu(
      main_rfh, client.BindNewEndpointAndPassDedicatedRemote(), safe_params,
      /*coords_transformed_to_root=*/true);

  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, ContextMenuClientScopedToOriginatingDocument) {
  CapturingContextMenuDelegate delegate;
  contents()->SetDelegate(&delegate);

  contents()->NavigateAndCommit(GURL("https://main.test/page.html"));
  TestRenderFrameHost* main_rfh = main_test_rfh();
  TestRenderFrameHost* subframe_rfh = main_rfh->AppendChild("subframe");
  subframe_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/subframe.html"), subframe_rfh));
  ASSERT_TRUE(subframe_rfh);
  ASSERT_NE(main_rfh->GetLastCommittedOrigin(),
            subframe_rfh->GetLastCommittedOrigin());

  TestContextMenuClient main_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_rfh, main_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams main_params = delegate.last_params();

  // Another frame sending ShowContextMenu before the first menu opens or closes
  // must not overwrite the first frame's ContextMenuClient.
  TestContextMenuClient subframe_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *subframe_rfh, subframe_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams subframe_params = delegate.last_params();

  // Focus the subframe to verify callbacks route by originating document rather
  // than current focus.
  contents()->SetAsFocusedWebContentsIfNecessary();
  contents()->GetPrimaryFrameTree().SetFocusedFrame(
      subframe_rfh->frame_tree_node(),
      subframe_rfh->GetSiteInstance()->group());

  // Negative custom action IDs are ignored.
  contents()->ExecuteCustomContextMenuCommand(-1, main_params);

  const GURL followed_url("https://a.test/destination?item=1");
  main_params.link_followed = followed_url;
  contents()->ExecuteCustomContextMenuCommand(7, main_params);
  contents()->NotifyContextMenuClosed(main_params);
  main_client.FlushForTesting();
  subframe_client.FlushForTesting();

  EXPECT_THAT(main_client.actions(), ::testing::ElementsAre(7u));
  EXPECT_THAT(main_client.closed_links(), ::testing::ElementsAre(followed_url));
  EXPECT_TRUE(subframe_client.actions().empty());
  EXPECT_TRUE(subframe_client.closed_links().empty());

  // Subsequent callbacks with already-closed params are ignored.
  contents()->ExecuteCustomContextMenuCommand(8, main_params);
  contents()->NotifyContextMenuClosed(main_params);
  main_client.FlushForTesting();
  EXPECT_THAT(main_client.actions(), ::testing::ElementsAre(7u));
  EXPECT_THAT(main_client.closed_links(), ::testing::ElementsAre(followed_url));

  // Closing the subframe's menu delivers only to the subframe's client.
  const GURL subframe_followed("https://b.test/sub_dest");
  subframe_params.link_followed = subframe_followed;
  contents()->ExecuteCustomContextMenuCommand(11, subframe_params);
  contents()->NotifyContextMenuClosed(subframe_params);
  subframe_client.FlushForTesting();

  EXPECT_THAT(main_client.actions(), ::testing::ElementsAre(7u));
  EXPECT_THAT(main_client.closed_links(), ::testing::ElementsAre(followed_url));
  EXPECT_THAT(subframe_client.actions(), ::testing::ElementsAre(11u));
  EXPECT_THAT(subframe_client.closed_links(),
              ::testing::ElementsAre(subframe_followed));

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest,
       ContextMenuClientSupersededAndInvalidatedOnLifecycleChange) {
  CapturingContextMenuDelegate delegate;
  contents()->SetDelegate(&delegate);

  contents()->NavigateAndCommit(GURL("https://a.test/first.html"));
  TestRenderFrameHost* main_rfh = main_test_rfh();

  // A second ShowContextMenu on the same document supersedes the first request
  // ID so stale params cannot invoke either client.
  TestContextMenuClient first_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_rfh, first_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams first_params = delegate.last_params();

  TestContextMenuClient second_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_rfh, second_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams second_params = delegate.last_params();

  first_params.link_followed = GURL("https://a.test/stale");
  contents()->ExecuteCustomContextMenuCommand(3, first_params);
  contents()->NotifyContextMenuClosed(first_params);
  first_client.FlushForTesting();
  second_client.FlushForTesting();

  EXPECT_TRUE(first_client.actions().empty());
  EXPECT_TRUE(first_client.closed_links().empty());
  EXPECT_TRUE(second_client.actions().empty());
  EXPECT_TRUE(second_client.closed_links().empty());

  // A synthetic clientless ShowContextMenu must not clobber the active client.
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_rfh, mojo::NullAssociatedRemote(), ContextMenuParams(),
      /*coords_transformed_to_root=*/true));
  ContextMenuParams null_client_params = delegate.last_params();
  contents()->NotifyContextMenuClosed(null_client_params);

  const GURL active_url("https://a.test/active");
  second_params.link_followed = active_url;
  contents()->ExecuteCustomContextMenuCommand(4, second_params);
  contents()->NotifyContextMenuClosed(second_params);
  second_client.FlushForTesting();

  EXPECT_THAT(second_client.actions(), ::testing::ElementsAre(4u));
  EXPECT_THAT(second_client.closed_links(), ::testing::ElementsAre(active_url));

  // Cross-WebContents and cross-document navigation checks.
  TestContextMenuClient pre_nav_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_test_rfh(), pre_nav_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams pre_nav_params = delegate.last_params();

  std::unique_ptr<WebContents> other_contents = CreateTestWebContents();
  other_contents->ExecuteCustomContextMenuCommand(5, pre_nav_params);
  other_contents->NotifyContextMenuClosed(pre_nav_params);
  pre_nav_client.FlushForTesting();
  EXPECT_TRUE(pre_nav_client.actions().empty());
  EXPECT_TRUE(pre_nav_client.closed_links().empty());

  contents()->NavigateAndCommit(GURL("https://b.test/second.html"));
  TestContextMenuClient post_nav_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_test_rfh(), post_nav_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));

  pre_nav_params.link_followed = GURL("https://a.test/after_nav");
  contents()->ExecuteCustomContextMenuCommand(9, pre_nav_params);
  contents()->NotifyContextMenuClosed(pre_nav_params);
  pre_nav_client.FlushForTesting();
  post_nav_client.FlushForTesting();

  EXPECT_TRUE(pre_nav_client.actions().empty());
  EXPECT_TRUE(pre_nav_client.closed_links().empty());
  EXPECT_TRUE(post_nav_client.actions().empty());
  EXPECT_TRUE(post_nav_client.closed_links().empty());

  // Leaving LifecycleState::kActive (e.g. entering BackForwardCache) resets
  // the client so stale params cannot fire even after restoration to kActive.
  TestContextMenuClient bfcache_client;
  TestRenderFrameHost* bfcache_rfh = main_test_rfh();
  ASSERT_TRUE(contents()->ShowContextMenu(
      *bfcache_rfh, bfcache_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams bfcache_params = delegate.last_params();

  contents()->RenderFrameHostStateChanged(
      bfcache_rfh, RenderFrameHost::LifecycleState::kActive,
      RenderFrameHost::LifecycleState::kInBackForwardCache);
  contents()->RenderFrameHostStateChanged(
      bfcache_rfh, RenderFrameHost::LifecycleState::kInBackForwardCache,
      RenderFrameHost::LifecycleState::kActive);
  ASSERT_TRUE(bfcache_rfh->IsActive());
  ASSERT_TRUE(bfcache_rfh->IsRenderFrameLive());

  bfcache_params.link_followed = GURL("https://b.test/bfcache_stale");
  contents()->ExecuteCustomContextMenuCommand(12, bfcache_params);
  contents()->NotifyContextMenuClosed(bfcache_params);
  bfcache_client.FlushForTesting();

  EXPECT_TRUE(bfcache_client.actions().empty());
  EXPECT_TRUE(bfcache_client.closed_links().empty());

  // Detaching a subframe triggers RenderFrameDeleted and invalidates its
  // ContextMenuClient.
  TestContextMenuClient deleted_client;
  TestRenderFrameHost* deleted_rfh = main_test_rfh()->AppendChild("child");
  deleted_rfh = static_cast<TestRenderFrameHost*>(
      NavigationSimulator::NavigateAndCommitFromDocument(
          GURL("https://b.test/child.html"), deleted_rfh));
  ASSERT_TRUE(deleted_rfh);
  ASSERT_TRUE(contents()->ShowContextMenu(
      *deleted_rfh, deleted_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams deleted_params = delegate.last_params();

  deleted_rfh->Detach();
  deleted_params.link_followed = GURL("https://b.test/deleted");
  contents()->ExecuteCustomContextMenuCommand(13, deleted_params);
  contents()->NotifyContextMenuClosed(deleted_params);
  deleted_client.FlushForTesting();

  EXPECT_TRUE(deleted_client.actions().empty());
  EXPECT_TRUE(deleted_client.closed_links().empty());

  // Renderer crash invalidates any pending ContextMenuClient on that frame.
  TestContextMenuClient crash_client;
  ASSERT_TRUE(contents()->ShowContextMenu(
      *main_test_rfh(), crash_client.BindNewEndpointAndPassDedicatedRemote(),
      ContextMenuParams(), /*coords_transformed_to_root=*/true));
  ContextMenuParams crash_params = delegate.last_params();

  main_test_rfh()->GetProcess()->SimulateCrash();
  ASSERT_FALSE(main_test_rfh()->IsRenderFrameLive());

  crash_params.link_followed = GURL("https://b.test/crashed");
  contents()->ExecuteCustomContextMenuCommand(6, crash_params);
  contents()->NotifyContextMenuClosed(crash_params);
  crash_client.FlushForTesting();

  EXPECT_TRUE(crash_client.actions().empty());
  EXPECT_TRUE(crash_client.closed_links().empty());

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, RegisterProtocolHandlerDifferentOrigin) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  GURL url("https://www.google.com");
  GURL handler_url1("https://www.google.com/handler/%s");
  GURL handler_url2("https://www.example.com/handler/%s");

  contents()->NavigateAndCommit(url);

  // Only the first call to RegisterProtocolHandler should register because the
  // other call has a handler from a different origin.
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                handler_url1, true))
      .Times(1);
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                handler_url2, true))
      .Times(0);

  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url1,
                                        /*user_gesture=*/true);
  }

  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url2,
                                        /*user_gesture=*/true);
  }

  // Check behavior for RegisterProtocolHandler::kUntrustedOrigins.
  MockWebContentsDelegate unrestrictive_delegate(
      blink::ProtocolHandlerSecurityLevel::kUntrustedOrigins);
  contents()->SetDelegate(&unrestrictive_delegate);
  EXPECT_CALL(
      unrestrictive_delegate,
      RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url1, true))
      .Times(1);
  EXPECT_CALL(
      unrestrictive_delegate,
      RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url2, true))
      .Times(1);

  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url1,
                                        /*user_gesture=*/true);
  }

  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url2,
                                        /*user_gesture=*/true);
  }

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, RegisterProtocolHandlerDataURL) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  GURL data("data:text/html,<html><body><b>hello world</b></body></html>");
  GURL data_handler(data.spec() + "%s");

  contents()->NavigateAndCommit(data);

  // Data URLs should fail.
  EXPECT_CALL(delegate,
              RegisterProtocolHandler(contents()->GetPrimaryMainFrame(),
                                      "mailto", data_handler, true))
      .Times(0);

  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", data_handler,
                                        /*user_gesture=*/true);
  }

  contents()->SetDelegate(nullptr);
}

// Test suite for registering protocol handlers with an extension scheme.
// A dedicated fixture is needed because `scoped_registry_` must outlive the
// test harness teardown (`RenderViewHostTestHarness::TearDown()`), ensuring the
// scheme remains registered while `WebContents` is destroyed and pending
// IPC/Mojo messages are drained.
//
// This is a bit unusual, because we're (kind of) injecting knowledge of
// extensions into the //content layer, which is normally a code smell. However,
// in this case, the handling code lives in web_contents_impl.cc, so it makes
// sense to have the test be coincident with that code.
class WebContentsImplExtensionSchemeTest : public WebContentsImplTest {
 public:
  WebContentsImplExtensionSchemeTest() {
    url::AddStandardScheme("chrome-extension", url::SCHEME_WITH_HOST);
    url::AddSecureScheme("chrome-extension");
    blink::CommonSchemeRegistry::RegisterURLSchemeAsExtension(
        "chrome-extension");
  }

  ~WebContentsImplExtensionSchemeTest() override {
    blink::CommonSchemeRegistry::RemoveURLSchemeAsExtensionForTest(
        "chrome-extension");
  }

 private:
  url::ScopedSchemeRegistryForTests scoped_registry_;
};

// Exercises schemes with increased protocol handler security levels registering
// cross-origin handlers.
TEST_F(WebContentsImplExtensionSchemeTest,
       RegisterProtocolHandlerExtensionScheme) {
  MockWebContentsDelegate delegate(
      blink::ProtocolHandlerSecurityLevel::kExtensionFeatures);
  contents()->SetDelegate(&delegate);

  GURL extension_url("chrome-extension://ext-id-1/page.html");
  GURL same_extension_handler("chrome-extension://ext-id-1/handler/%s");
  GURL other_extension_handler("chrome-extension://ext-id-2/handler/%s");
  GURL https_handler("https://www.example.com/handler/%s");

  contents()->NavigateAndCommit(extension_url);

  // A same-origin extension handler is allowed.
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                same_extension_handler, true))
      .Times(1);
  // An extension may register a cross-origin HTTPS handler under
  // kExtensionFeatures.
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                https_handler, true))
      .Times(1);
  // A cross-origin extension handler must be rejected.
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                other_extension_handler, true))
      .Times(0);

  contents()->RegisterProtocolHandler(main_test_rfh(), "mailto",
                                      same_extension_handler,
                                      /*user_gesture=*/true);
  contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", https_handler,
                                      /*user_gesture=*/true);
  contents()->RegisterProtocolHandler(main_test_rfh(), "mailto",
                                      other_extension_handler,
                                      /*user_gesture=*/true);

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, RegisterProtocolHandlerOpaqueOrigin) {
  MockWebContentsDelegate delegate(
      blink::ProtocolHandlerSecurityLevel::kUntrustedOrigins);
  contents()->SetDelegate(&delegate);

  GURL data_url("data:text/html,<html><body>hello</body></html>");
  GURL handler_url("https://www.google.com/handler/%s");

  contents()->NavigateAndCommit(data_url);
  EXPECT_TRUE(main_test_rfh()->GetLastCommittedOrigin().opaque());

  // An opaque requesting origin must not be allowed to register a protocol
  // handler, even at elevated security levels (kUntrustedOrigins).
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                handler_url, true))
      .Times(0);

  contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url,
                                      /*user_gesture=*/true);

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, RegisterProtocolHandlerInvalidURLSyntax) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  GURL url("https://www.google.com");
  GURL handler_url1("https://www.google.com/handler/%s");
  GURL handler_url2("https://www.google.com/handler/");
  GURL handler_url3("http://%s.com");

  contents()->NavigateAndCommit(url);

  // Only the first call to RegisterProtocolHandler should register because the
  // other call has a handler from a different origin.
  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                handler_url1, true))
      .Times(1);

  EXPECT_CALL(delegate, RegisterProtocolHandler(main_test_rfh(), "mailto",
                                                handler_url2, true))
      .Times(0);
  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url1,
                                        /*user_gesture=*/true);
  }
  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url2,
                                        /*user_gesture=*/true);
  }
  {
    contents()->RegisterProtocolHandler(main_test_rfh(), "mailto", handler_url3,
                                        /*user_gesture=*/true);
  }

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, Usb) {
  testing::StrictMock<TestWebContentsObserver> observer(contents());
  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(WebContentsCapabilityType::kUSB, true))
      .WillOnce([&]() {
        // Accessor must return the updated state when the observer is notified.
        EXPECT_TRUE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));
      });
  contents()->TestIncrementUsbActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));

  // Additional increment/decrement don't modify state.
  contents()->TestIncrementUsbActiveFrameCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));
  contents()->TestDecrementUsbActiveFrameCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(WebContentsCapabilityType::kUSB, false))
      .WillOnce([&]() {
        EXPECT_FALSE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));
      });
  contents()->TestDecrementUsbActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kUSB));
}

TEST_F(WebContentsImplTest, Hid) {
  testing::StrictMock<TestWebContentsObserver> observer(contents());
  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(WebContentsCapabilityType::kHID, true))
      .WillOnce([&]() {
        // Accessor must return the updated state when the observer is notified.
        EXPECT_TRUE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));
      });
  contents()->TestIncrementHidActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));

  // Additional increment/decrement don't modify state.
  contents()->TestIncrementHidActiveFrameCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));
  contents()->TestDecrementHidActiveFrameCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(WebContentsCapabilityType::kHID, false))
      .WillOnce([&]() {
        EXPECT_FALSE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));
      });
  contents()->TestDecrementHidActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_FALSE(contents()->IsCapabilityActive(WebContentsCapabilityType::kHID));
}

TEST_F(WebContentsImplTest, Serial) {
  testing::StrictMock<TestWebContentsObserver> observer(contents());
  EXPECT_FALSE(
      contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));

  EXPECT_CALL(observer, OnCapabilityTypesChanged(
                            WebContentsCapabilityType::kSerial, true))
      .WillOnce([&]() {
        // Accessor must return the updated state when the observer is notified.
        EXPECT_TRUE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));
      });
  contents()->TestIncrementSerialActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_TRUE(
      contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));

  // Additional increment/decrement don't modify state.
  contents()->TestIncrementSerialActiveFrameCount();
  EXPECT_TRUE(
      contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));
  contents()->TestDecrementSerialActiveFrameCount();
  EXPECT_TRUE(
      contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));

  EXPECT_CALL(observer, OnCapabilityTypesChanged(
                            WebContentsCapabilityType::kSerial, false))
      .WillOnce([&]() {
        EXPECT_FALSE(
            contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));
      });
  contents()->TestDecrementSerialActiveFrameCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_FALSE(
      contents()->IsCapabilityActive(WebContentsCapabilityType::kSerial));
}

TEST_F(WebContentsImplTest, Bluetooth) {
  testing::StrictMock<TestWebContentsObserver> observer(contents());
  EXPECT_FALSE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(
                  WebContentsCapabilityType::kBluetoothConnected, true))
      .WillOnce([&]() {
        // Accessor must return the updated state when the observer is notified.
        EXPECT_TRUE(contents()->IsCapabilityActive(
            WebContentsCapabilityType::kBluetoothConnected));
      });
  contents()->TestIncrementBluetoothConnectedDeviceCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_TRUE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));

  // Additional increment/decrement don't modify state.
  contents()->TestIncrementBluetoothConnectedDeviceCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));
  contents()->TestDecrementBluetoothConnectedDeviceCount();
  EXPECT_TRUE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));

  EXPECT_CALL(observer,
              OnCapabilityTypesChanged(
                  WebContentsCapabilityType::kBluetoothConnected, false))
      .WillOnce([&]() {
        EXPECT_FALSE(contents()->IsCapabilityActive(
            WebContentsCapabilityType::kBluetoothConnected));
      });
  contents()->TestDecrementBluetoothConnectedDeviceCount();
  testing::Mock::VerifyAndClearExpectations(&observer);
  EXPECT_FALSE(contents()->IsCapabilityActive(
      WebContentsCapabilityType::kBluetoothConnected));
}

TEST_F(WebContentsImplTest, BadDownloadImageResponseFromRenderer) {
  // Avoid using TestWebContents, which fakes image download logic without
  // exercising the code in WebContentsImpl.
  scoped_refptr<SiteInstance> instance =
      SiteInstance::Create(GetBrowserContext());
  instance->GetOrCreateProcessForTesting()->Init();
  WebContents::CreateParams create_params(GetBrowserContext(),
                                          std::move(instance));
  create_params.desired_renderer_state = WebContents::CreateParams::
      CreateParams::kInitializeAndWarmupRendererProcess;
  std::unique_ptr<WebContentsImpl> contents(
      WebContentsImpl::CreateWithOpener(create_params, /*opener_rfh=*/nullptr));
  ASSERT_FALSE(
      contents->GetPrimaryMainFrame()->GetProcess()->ShutdownRequested());

  // Set up the fake image downloader.
  FakeImageDownloader fake_image_downloader;
  fake_image_downloader.Init(
      contents->GetPrimaryMainFrame()->GetRemoteInterfaces());

  // For the purpose of this test, set up a malformed response with different
  // vector sizes.
  const GURL kImageUrl = GURL("https://example.com/favicon.ico");
  fake_image_downloader.SetFakeResponseData(
      kImageUrl,
      /*bitmaps=*/{}, /*original_bitmap_sizes=*/{gfx::Size(16, 16)});

  base::RunLoop run_loop;
  contents->DownloadImage(
      kImageUrl,
      /*is_favicon=*/true,
      /*preferred_size=*/gfx::Size(16, 16),
      /*max_bitmap_size=*/32,
      /*bypass_cache=*/false,
      base::BindLambdaForTesting([&](int id, int http_status_code,
                                     const GURL& image_url,
                                     const std::vector<SkBitmap>& bitmaps,
                                     const std::vector<gfx::Size>& sizes) {
        EXPECT_EQ(400, http_status_code);
        EXPECT_TRUE(bitmaps.empty());
        EXPECT_TRUE(sizes.empty());
        run_loop.Quit();
      }));
  run_loop.Run();

  // The renderer process should have been killed due to
  // WCI_INVALID_DOWNLOAD_IMAGE_RESULT.
  EXPECT_TRUE(
      contents->GetPrimaryMainFrame()->GetProcess()->ShutdownRequested());
}

TEST_F(WebContentsImplTest,
       GetCaptureHandleConfigBeforeSetIsCalledReturnsEmptyConfig) {
  const auto empty_config = blink::mojom::CaptureHandleConfig::New();
  EXPECT_EQ(contents()->GetPrimaryPage().GetCaptureHandleConfig(),
            *empty_config);
}

TEST_F(WebContentsImplTest, SetAndGetCaptureHandleConfig) {
  // Value set - value returned.
  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"Pay not attention";
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config->Clone());
    EXPECT_EQ(*config, contents()->GetPrimaryPage().GetCaptureHandleConfig());
  }

  // New value set - new value returned.
  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"to the man behind the curtain.";
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config->Clone());
    EXPECT_EQ(*config, contents()->GetPrimaryPage().GetCaptureHandleConfig());
  }
}

TEST_F(WebContentsImplTest, NoOnCaptureHandleConfigUpdateCallIfResettingEmpty) {
  const auto empty_config = blink::mojom::CaptureHandleConfig::New();

  // Reminder - empty in the beginning.
  ASSERT_EQ(contents()->GetPrimaryPage().GetCaptureHandleConfig(),
            *blink::mojom::CaptureHandleConfig::New());

  TestWebContentsObserver observer(contents());
  // Note that ExpectOnCaptureHandleConfigUpdate() is NOT called.
  // If OnCaptureHandleConfigUpdate() is called, the test will fail.

  contents()->GetPrimaryPage().SetCaptureHandleConfig(empty_config.Clone());
}

TEST_F(WebContentsImplTest,
       OnCaptureHandleConfigUpdateCalledWhenHandleChanges) {
  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"Some handle.";
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());
  }

  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"A different handle.";
    TestWebContentsObserver observer(contents());
    observer.ExpectOnCaptureHandleConfigUpdate(config.Clone());
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());
  }
}

TEST_F(WebContentsImplTest,
       OnCaptureHandleConfigUpdateNotCalledWhenResettingAnIdenticalHandle) {
  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"The ministry of redundancy ministry.";
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());
  }

  {
    auto config = blink::mojom::CaptureHandleConfig::New();
    config->capture_handle = u"The ministry of redundancy ministry.";
    TestWebContentsObserver observer(contents());
    // Note that ExpectOnCaptureHandleConfigUpdate() is NOT called.
    // If OnCaptureHandleConfigUpdate() is called, the test will fail.
    contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());
  }
}

TEST_F(WebContentsImplTest,
       OnCaptureHandleConfigUpdateCalledWhenClearingTheConfig) {
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"Some handle.";
  contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());

  auto empty_config = blink::mojom::CaptureHandleConfig::New();
  TestWebContentsObserver observer(contents());
  observer.ExpectOnCaptureHandleConfigUpdate(empty_config.Clone());
  contents()->GetPrimaryPage().SetCaptureHandleConfig(empty_config.Clone());
}

TEST_F(WebContentsImplTest,
       CrossDocumentMainPageNavigationClearsCaptureHandleConfig) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  ASSERT_EQ(orig_rfh, orig_rfh->GetMainFrame());

  // Navigate to the first site.
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("http://www.google.com/a.html"));
  orig_rfh->GetSiteInstance()->group()->IncrementActiveFrameCount();

  // Set a capture handle.
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"Some handle.";
  contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());

  // Expect that navigation to a new site will reset the capture handle config.
  const auto empty_config = blink::mojom::CaptureHandleConfig::New();
  TestWebContentsObserver observer(contents());
  observer.ExpectOnCaptureHandleConfigUpdate(empty_config.Clone());

  // Navigate to the second site.
  auto new_site_navigation = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://www.google.com/b.html"), contents());
  new_site_navigation->Commit();

  // Further proof that the config was reset.
  EXPECT_EQ(contents()->GetPrimaryPage().GetCaptureHandleConfig(),
            *empty_config);
}

TEST_F(WebContentsImplTest,
       SameDocumentMainPageNavigationDoesNotClearCaptureHandleConfig) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  ASSERT_EQ(orig_rfh, orig_rfh->GetMainFrame());

  // Navigate to the first site.
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("http://www.google.com/index.html"));
  orig_rfh->GetSiteInstance()->group()->IncrementActiveFrameCount();

  // Set a capture handle.
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"Some handle.";
  contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());

  // ExpectOnCaptureHandleConfigUpdate() not called - the test will fail
  // if OnCaptureHandleConfigUpdate() is called.
  TestWebContentsObserver observer(contents());

  // Navigate to the second site.
  auto new_site_navigation = NavigationSimulator::CreateBrowserInitiated(
      GURL("http://www.google.com/index.html#same_doc"), contents());
  new_site_navigation->ReadyToCommit();

  // Further proof that the config was not reset.
  EXPECT_EQ(contents()->GetPrimaryPage().GetCaptureHandleConfig(), *config);
}

TEST_F(WebContentsImplTest,
       CrossDocumentChildPageNavigationDoesNotClearCaptureHandleConfig) {
  TestRenderFrameHost* orig_rfh = main_test_rfh();
  ASSERT_EQ(orig_rfh, orig_rfh->GetMainFrame());

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("http://www.google.com/a.html"));

  TestRenderFrameHost* subframe = orig_rfh->AppendChild("subframe");
  ASSERT_NE(subframe, subframe->GetMainFrame());
  subframe->GetSiteInstance()->group()->IncrementActiveFrameCount();
  NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("http://www.google.com/b.html"), subframe);

  // Set a capture handle.
  auto config = blink::mojom::CaptureHandleConfig::New();
  config->capture_handle = u"Some handle.";
  contents()->GetPrimaryPage().SetCaptureHandleConfig(config.Clone());

  // ExpectOnCaptureHandleConfigUpdate() not called - the test will fail
  // if OnCaptureHandleConfigUpdate() is called.
  TestWebContentsObserver observer(contents());

  NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("http://www.google.com/c.html"), subframe);

  // Further proof that the config was not reset.
  EXPECT_EQ(contents()->GetPrimaryPage().GetCaptureHandleConfig(), *config);
}

class TestCanonicalUrlLocalFrame : public content::FakeLocalFrame,
                                   public WebContentsObserver {
 public:
  explicit TestCanonicalUrlLocalFrame(WebContents* web_contents,
                                      std::optional<GURL> canonical_url)
      : WebContentsObserver(web_contents), canonical_url_(canonical_url) {}

  void RenderFrameCreated(RenderFrameHost* render_frame_host) override {
    if (!initialized_) {
      initialized_ = true;
      Init(render_frame_host->GetRemoteAssociatedInterfaces());
    }
  }

  void GetCanonicalUrlForSharing(
      base::OnceCallback<void(const std::optional<GURL>&)> callback) override {
    std::move(callback).Run(canonical_url_);
  }

 private:
  bool initialized_ = false;
  std::optional<GURL> canonical_url_;
};

TEST_F(WebContentsImplTest, CanonicalUrlSchemeHttpsIsAllowed) {
  TestCanonicalUrlLocalFrame local_frame(contents(), GURL("https://someurl/"));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("https://site/"));

  base::RunLoop run_loop;
  std::optional<GURL> canonical_url;
  base::RepeatingClosure quit = run_loop.QuitClosure();
  auto on_done = [&](const std::optional<GURL>& result) {
    canonical_url = result;
    quit.Run();
  };
  contents()->GetPrimaryMainFrame()->GetCanonicalUrl(
      base::BindLambdaForTesting(on_done));
  run_loop.Run();

  ASSERT_TRUE(canonical_url);
  EXPECT_EQ(GURL("https://someurl/"), *canonical_url);
}

TEST_F(WebContentsImplTest, CanonicalUrlSchemeChromeIsNotAllowed) {
  TestCanonicalUrlLocalFrame local_frame(contents(), GURL("chrome://someurl/"));
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(),
                                                    GURL("https://site/"));

  base::RunLoop run_loop;
  std::optional<GURL> canonical_url;
  base::RepeatingClosure quit = run_loop.QuitClosure();
  auto on_done = [&](const std::optional<GURL>& result) {
    canonical_url = result;
    quit.Run();
  };
  contents()->GetPrimaryMainFrame()->GetCanonicalUrl(
      base::BindLambdaForTesting(on_done));
  run_loop.Run();

  ASSERT_FALSE(canonical_url) << "canonical_url=" << *canonical_url;
}

TEST_F(WebContentsImplTest, RequestMediaAccessPermissionNoDelegate) {
  MediaStreamRequest dummy_request(
      /*render_process_id=*/0, /*render_frame_id=*/0, /*page_request_id=*/0,
      /*url_origin=*/url::Origin::Create(GURL("")), /*user_gesture=*/false,
      blink::MediaStreamRequestType::MEDIA_GENERATE_STREAM,
      /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DISPLAY_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::DISPLAY_VIDEO_CAPTURE,
      /*disable_local_echo=*/false, /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  bool callback_run = false;
  contents()->RequestMediaAccessPermission(
      contents()->GetPrimaryMainFrame(), dummy_request,
      base::BindLambdaForTesting(
          [&callback_run](
              const blink::mojom::StreamDevicesSet& stream_devices_set,
              blink::mojom::MediaStreamRequestResult result,
              std::unique_ptr<MediaStreamUI> ui) {
            EXPECT_TRUE(stream_devices_set.stream_devices.empty());
            EXPECT_EQ(result,
                      blink::mojom::MediaStreamRequestResult::
                          FAILED_DUE_TO_SHUTDOWN_WEB_CONTENTS_NO_DELEGATE);
            callback_run = true;
          }));
  ASSERT_TRUE(callback_run);
}

TEST_F(WebContentsImplTest, RequestMediaAccessPermissionInactiveFrame) {
  class RecordingMediaWebContentsDelegate : public WebContentsDelegate {
   public:
    void RequestMediaAccessPermission(WebContents* web_contents,
                                      const MediaStreamRequest& request,
                                      MediaResponseCallback callback) override {
      delegate_called_ = true;
      std::move(callback).Run(blink::mojom::StreamDevicesSet(),
                              blink::mojom::MediaStreamRequestResult::OK,
                              nullptr);
    }
    bool delegate_called() const { return delegate_called_; }

   private:
    bool delegate_called_ = false;
  };

  RecordingMediaWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  rfh->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  MediaStreamRequest dummy_request(
      rfh->GetProcess()->GetDeprecatedID(), rfh->GetRoutingID(),
      /*page_request_id=*/0,
      /*url_origin=*/url::Origin::Create(GURL("https://example.com")),
      /*user_gesture=*/false,
      blink::MediaStreamRequestType::MEDIA_GENERATE_STREAM,
      /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::DEVICE_VIDEO_CAPTURE,
      /*disable_local_echo=*/false, /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);

  bool callback_run = false;
  contents()->RequestMediaAccessPermission(
      rfh, dummy_request,
      base::BindLambdaForTesting(
          [&callback_run](
              const blink::mojom::StreamDevicesSet& stream_devices_set,
              blink::mojom::MediaStreamRequestResult result,
              std::unique_ptr<MediaStreamUI> ui) {
            EXPECT_TRUE(stream_devices_set.stream_devices.empty());
            EXPECT_EQ(result, blink::mojom::MediaStreamRequestResult::
                                  FAILED_DUE_TO_SHUTDOWN_NO_RFH_IN_HANDLER);
            callback_run = true;
          }));
  ASSERT_TRUE(callback_run);
  EXPECT_FALSE(delegate.delegate_called());

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, IgnoreInputEvents) {
  // By default, input events should not be ignored.
  EXPECT_FALSE(contents()->ShouldIgnoreInputEvents());

  std::optional<WebContents::ScopedIgnoreInputEvents> ignore_1 =
      contents()->IgnoreInputEvents(std::nullopt);
  EXPECT_TRUE(contents()->ShouldIgnoreInputEvents());

  // A second request to ignore should continue to ignore events.
  WebContents::ScopedIgnoreInputEvents ignore_2 =
      contents()->IgnoreInputEvents(std::nullopt);
  EXPECT_TRUE(contents()->ShouldIgnoreInputEvents());

  // Releasing one of them should not change anything.
  ignore_1.reset();
  EXPECT_TRUE(contents()->ShouldIgnoreInputEvents());

  // Move construction should not allow input.
  WebContents::ScopedIgnoreInputEvents ignore_3(std::move(ignore_2));
  EXPECT_TRUE(contents()->ShouldIgnoreInputEvents());

  {
    // Cannot create an empty `ScopedIgnoreInputEvents`, so get a new one and
    // move-assign over it to verify that we end up with one outstanding token.
    WebContents::ScopedIgnoreInputEvents ignore_4 =
        contents()->IgnoreInputEvents(std::nullopt);
    ignore_4 = std::move(ignore_3);
    EXPECT_TRUE(contents()->ShouldIgnoreInputEvents());
    // `ignore_4` goes out of scope.
  }

  // Now input should be allowed.
  EXPECT_FALSE(contents()->ShouldIgnoreInputEvents());
}

TEST_F(WebContentsImplTest, OnColorProviderChangedTriggersPageBroadcast) {
  TestColorProviderSource color_provider_source;
  mojo::AssociatedRemote<blink::mojom::PageBroadcast> broadcast_remote;
  testing::NiceMock<MockPageBroadcast> mock_page_broadcast(
      broadcast_remote.BindNewEndpointAndPassDedicatedReceiver());
  contents()->GetRenderViewHost()->BindPageBroadcast(broadcast_remote.Unbind());

  blink::ColorProviderColorMaps expected_color_maps{
      color_provider_source.GetRendererColorMap(
          ui::ColorProviderKey::ColorMode::kLight,
          ui::ColorProviderKey::ForcedColors::kNone),
      color_provider_source.GetRendererColorMap(
          ui::ColorProviderKey::ColorMode::kDark,
          ui::ColorProviderKey::ForcedColors::kNone),
      contents()->GetColorProviderColorMaps().forced_colors_map};

  // Setting a new source should broadcast a change.
  base::test::TestFuture<blink::ColorProviderColorMaps> setup_future;
  EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(::testing::_))
      .WillOnce([&](const blink::ColorProviderColorMaps& maps) {
        setup_future.SetValue(maps);
      });
  contents()->SetColorProviderSource(&color_provider_source);
  EXPECT_EQ(setup_future.Take(), expected_color_maps);
  ::testing::Mock::VerifyAndClearExpectations(&mock_page_broadcast);

  // Change something, then notify, which should broadcast another change. (If
  // nothing has changed, the broadcast won't occur.)
  expected_color_maps.light_colors_map.swap(
      expected_color_maps.dark_colors_map);
  base::test::TestFuture<blink::ColorProviderColorMaps> run_future;
  EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(::testing::_))
      .WillOnce([&](const blink::ColorProviderColorMaps& maps) {
        run_future.SetValue(maps);
      });
  color_provider_source.SwapMaps();
  color_provider_source.NotifyColorProviderChanged();
  EXPECT_EQ(run_future.Take(), expected_color_maps);
}

TEST_F(WebContentsImplTest, ColorRelatedStateChangesCoalesced) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kThemeChangeOptimization);

  TestColorProviderSource color_provider_source;
  mojo::AssociatedRemote<blink::mojom::PageBroadcast> broadcast_remote;
  testing::NiceMock<MockPageBroadcast> mock_page_broadcast(
      broadcast_remote.BindNewEndpointAndPassDedicatedReceiver());
  contents()->GetRenderViewHost()->BindPageBroadcast(broadcast_remote.Unbind());

  base::RunLoop setup_run_loop;
  EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(::testing::_))
      .WillOnce(
          [&](const blink::ColorProviderColorMaps&) { setup_run_loop.Quit(); });
  contents()->SetColorProviderSource(&color_provider_source);
  setup_run_loop.Run();
  mock_page_broadcast.FlushForTesting();
  ::testing::Mock::VerifyAndClearExpectations(&mock_page_broadcast);

  blink::ColorProviderColorMaps color_maps =
      contents()->GetColorProviderColorMaps();
  color_maps.light_colors_map.swap(color_maps.dark_colors_map);

  // Expect exactly one broadcast call despite multiple rapid notifications.
  base::RunLoop run_loop;
  EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(color_maps))
      .WillOnce([&](const blink::ColorProviderColorMaps&) { run_loop.Quit(); });

  color_provider_source.SwapMaps();
  // Fire multiple notifications in the same task cycle.
  color_provider_source.NotifyColorProviderChanged();
  contents()->OnNativeThemeUpdated(ui::NativeTheme::GetInstanceForWeb());
  color_provider_source.NotifyColorProviderChanged();

  // Run the event loop until the single coalesced scheduled update executes.
  run_loop.Run();
  mock_page_broadcast.FlushForTesting();
  ::testing::Mock::VerifyAndClearExpectations(&mock_page_broadcast);
}

namespace {

class ColorSchemeTestContentBrowserClient : public TestContentBrowserClient {
 public:
  static blink::mojom::PreferredColorScheme GetPreferredColorScheme(
      WebContents* web_contents) {
    if (WebContents* outer = web_contents->GetOuterWebContents()) {
      return outer->GetOrCreateWebPreferences().preferred_color_scheme;
    }
    return web_contents->GetColorMode() ==
                   ui::ColorProviderKey::ColorMode::kDark
               ? blink::mojom::PreferredColorScheme::kDark
               : blink::mojom::PreferredColorScheme::kLight;
  }

  void OverrideWebPreferences(
      WebContents* web_contents,
      SiteInstance& main_frame_site,
      blink::web_pref::WebPreferences* web_prefs) override {
    ++override_count_;
    web_prefs->preferred_color_scheme = GetPreferredColorScheme(web_contents);
  }

  bool WebPreferencesNeedUpdateForColorRelatedStateChanges(
      WebContents& web_contents,
      const SiteInstance& main_frame_site) const override {
    ++color_change_check_count_;
    return GetPreferredColorScheme(&web_contents) !=
           web_contents.GetOrCreateWebPreferences().preferred_color_scheme;
  }

  int override_count() const { return override_count_; }
  int color_change_check_count() const { return color_change_check_count_; }

 private:
  int override_count_ = 0;
  mutable int color_change_check_count_ = 0;
};

}  // namespace

TEST_F(WebContentsImplTest,
       InitialColorProviderChangeUpdatesSynchronouslyThenDefers) {
  ui::NativeTheme::SetPreferredColorSchemeOverride(
      ui::NativeTheme::PreferredColorScheme::kLight);
  base::ScopedClosureRunner reset_color_scheme(base::BindOnce(
      &ui::NativeTheme::SetPreferredColorSchemeOverride, std::nullopt));

  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(features::kThemeChangeOptimization);

  ColorSchemeTestContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting setting(&browser_client);

  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://example.com/outer"));
  TestRenderFrameHost* child_frame = main_test_rfh()->AppendChild("child");
  EXPECT_EQ(contents()->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);

  std::unique_ptr<WebContents> inner_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);
  WebContents* inner_contents_ptr = inner_contents.get();
  contents()->AttachInnerWebContents(std::move(inner_contents), child_frame,
                                     /*is_full_page=*/false);
  EXPECT_EQ(
      inner_contents_ptr->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kLight);

  // A `NativeTheme` update while `contents()` is still observing
  // `DefaultColorProviderSource` must be deferred and must not prevent the
  // subsequent initial `SetColorProviderSource()` attachment from updating
  // `WebPreferences` synchronously.
  ui::NativeTheme::SetPreferredColorSchemeOverride(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_EQ(contents()->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kLight);
  EXPECT_EQ(
      inner_contents_ptr->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kLight);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return contents()->GetOrCreateWebPreferences().preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kDark &&
           inner_contents_ptr->GetOrCreateWebPreferences()
                   .preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kDark;
  }));

  // Restore the default `NativeTheme` color scheme.
  ui::NativeTheme::SetPreferredColorSchemeOverride(
      ui::NativeTheme::PreferredColorScheme::kLight);
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return contents()->GetOrCreateWebPreferences().preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kLight &&
           inner_contents_ptr->GetOrCreateWebPreferences()
                   .preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kLight;
  }));

  // Initial attachment to a `ColorProviderSource` must synchronously update
  // `WebPreferences` on both the outer and attached inner `WebContents` without
  // waiting for a posted task.
  TestColorProviderSource color_provider_source;
  color_provider_source.SetColorMode(ui::ColorProviderKey::ColorMode::kDark);
  contents()->SetColorProviderSource(&color_provider_source);
  EXPECT_EQ(contents()->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(
      inner_contents_ptr->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kDark);

  // Subsequent color provider notifications are deferred until the scheduled
  // task runs.
  color_provider_source.SetColorMode(ui::ColorProviderKey::ColorMode::kLight);
  color_provider_source.NotifyColorProviderChanged();
  EXPECT_EQ(contents()->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(
      inner_contents_ptr->GetOrCreateWebPreferences().preferred_color_scheme,
      blink::mojom::PreferredColorScheme::kDark);

  EXPECT_TRUE(base::test::RunUntil([&]() {
    return contents()->GetOrCreateWebPreferences().preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kLight &&
           inner_contents_ptr->GetOrCreateWebPreferences()
                   .preferred_color_scheme ==
               blink::mojom::PreferredColorScheme::kLight;
  }));
}

TEST_F(WebContentsImplTest,
       SetColorProviderSourceDoesNotEagerlyComputeWebPreferences) {
  ColorSchemeTestContentBrowserClient browser_client;
  ScopedContentBrowserClientSetting setting(&browser_client);

  std::unique_ptr<WebContents> web_contents =
      WebContentsTester::CreateTestWebContents(browser_context(), nullptr);

  // Attaching a ColorProviderSource before WebPreferences have been computed
  // must not eagerly compute them or query color-related change checks.
  TestColorProviderSource dark_source;
  dark_source.SetColorMode(ui::ColorProviderKey::ColorMode::kDark);
  web_contents->SetColorProviderSource(&dark_source);
  EXPECT_EQ(0, browser_client.override_count());
  EXPECT_EQ(0, browser_client.color_change_check_count());

  // The first GetOrCreateWebPreferences() computes them once with the attached
  // source.
  EXPECT_EQ(web_contents->GetOrCreateWebPreferences().preferred_color_scheme,
            blink::mojom::PreferredColorScheme::kDark);
  EXPECT_EQ(1, browser_client.override_count());
  EXPECT_EQ(0, browser_client.color_change_check_count());
}

// Regression test: a re-entrant OnColorProviderChanged() during teardown must
// not re-attach to the default source and recurse into
// HandleColorRelatedStateChanges(), which would dereference the partially-freed
// primary frame tree (use after free).
TEST_F(WebContentsImplTest, OnColorProviderChangedNoOpDuringDestruction) {
  mojo::AssociatedRemote<blink::mojom::PageBroadcast> broadcast_remote;
  testing::NiceMock<MockPageBroadcast> mock_page_broadcast(
      broadcast_remote.BindNewEndpointAndPassDedicatedReceiver());
  contents()->GetRenderViewHost()->BindPageBroadcast(broadcast_remote.Unbind());

  {
    TestColorProviderSource color_provider_source;
    contents()->SetColorProviderSource(&color_provider_source);
    mock_page_broadcast.FlushForTesting();
    ::testing::Mock::VerifyAndClearExpectations(&mock_page_broadcast);

    contents()->is_being_destroyed_ = true;

    // Letting `color_provider_source` go out of scope fires
    // OnColorProviderSourceDestroying() -> Observe(nullptr) ->
    // OnColorProviderChanged() while the source is null.
    EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(::testing::_))
        .Times(0);
  }

  // The guard should have short-circuited the re-attach, leaving the source
  // null.
  EXPECT_EQ(contents()->GetColorProviderSource(), nullptr);

  // A direct call must also be a no-op while the flag is set.
  contents()->OnColorProviderChanged();
  mock_page_broadcast.FlushForTesting();
  EXPECT_EQ(contents()->GetColorProviderSource(), nullptr);

  // Restore the flag so ~WebContentsImpl's CHECK(!IsBeingDestroyed()) is not
  // tripped during test teardown.
  contents()->is_being_destroyed_ = false;
}

// Companion regression test for the other caller of
// HandleColorRelatedStateChanges(): OnNativeThemeUpdated() must also be a no-op
// while the WebContents is being destroyed.
TEST_F(WebContentsImplTest, OnNativeThemeUpdatedNoOpDuringDestruction) {
  mojo::AssociatedRemote<blink::mojom::PageBroadcast> broadcast_remote;
  testing::NiceMock<MockPageBroadcast> mock_page_broadcast(
      broadcast_remote.BindNewEndpointAndPassDedicatedReceiver());
  contents()->GetRenderViewHost()->BindPageBroadcast(broadcast_remote.Unbind());

  contents()->is_being_destroyed_ = true;

  EXPECT_CALL(mock_page_broadcast, UpdateColorProviders(::testing::_)).Times(0);
  contents()->OnNativeThemeUpdated(ui::NativeTheme::GetInstanceForWeb());
  mock_page_broadcast.FlushForTesting();

  contents()->is_being_destroyed_ = false;
}

TEST_F(WebContentsImplTest, InvalidNetworkHandleAsDefault) {
  WebContents::CreateParams params(browser_context());
  std::unique_ptr<WebContents> contents(WebContents::Create(params));
  EXPECT_EQ(net::handles::kInvalidNetworkHandle, contents->GetTargetNetwork());
}

TEST_F(WebContentsImplTest, CreateWebContentsWithNetworkHandle) {
  int64_t test_target_network_handle = 100;
  WebContents::CreateParams params(browser_context());
  params.target_network = test_target_network_handle;

  std::unique_ptr<WebContents> contents(WebContents::Create(params));
  EXPECT_EQ(test_target_network_handle, contents->GetTargetNetwork());
}

TEST_F(WebContentsImplTest, CreateWebContentsWithOpenerAndNetworkHandle) {
  int64_t test_target_network_handle = 100;
  WebContents::CreateParams params(browser_context());
  params.target_network = test_target_network_handle;

  std::unique_ptr<WebContentsImpl> contents(
      WebContentsImpl::CreateWithOpener(params, /*opener_rfh=*/nullptr));
  EXPECT_EQ(test_target_network_handle, contents->GetTargetNetwork());
}

TEST_F(WebContentsImplTest, BadDownloadImageFromAXNodeId) {
  // Avoid using TestWebContents, which fakes image download logic without
  // exercising the code in WebContentsImpl.
  scoped_refptr<SiteInstance> instance =
      SiteInstance::Create(GetBrowserContext());
  instance->GetOrCreateProcessForTesting()->Init();
  WebContents::CreateParams create_params(GetBrowserContext(),
                                          std::move(instance));
  create_params.desired_renderer_state = WebContents::CreateParams::
      CreateParams::kInitializeAndWarmupRendererProcess;
  std::unique_ptr<WebContentsImpl> contents(
      WebContentsImpl::CreateWithOpener(create_params, /*opener_rfh=*/nullptr));
  ASSERT_FALSE(
      contents->GetPrimaryMainFrame()->GetProcess()->ShutdownRequested());

  // Set up the fake image downloader.
  FakeImageDownloader fake_image_downloader;
  fake_image_downloader.Init(
      contents->GetPrimaryMainFrame()->GetRemoteInterfaces());

  int img_node_id = 3;
  fake_image_downloader.SetFakeResponseData(img_node_id, {},
                                            {gfx::Size(30, 30)});

  base::RunLoop run_loop;
  contents->DownloadImageFromAxNode(
      contents->GetPrimaryMainFrame()->GetAXTreeID(), img_node_id, gfx::Size(),
      0, false,
      base::BindLambdaForTesting([&](int download_id, int http_status_code,
                                     const GURL& url,
                                     const std::vector<SkBitmap>& bitmaps,
                                     const std::vector<gfx::Size>& sizes) {
        EXPECT_EQ(400, http_status_code);
        EXPECT_TRUE(bitmaps.empty());
        EXPECT_TRUE(sizes.empty());
        run_loop.Quit();
      }));
  run_loop.Run();
}

TEST_F(WebContentsImplTest, DownloadImageFromAxNodeInSubframe) {
  const GURL main_url("https://a.com");
  const GURL child_url("https://b.com");

  // Navigate the main frame.
  NavigationSimulator::NavigateAndCommitFromBrowser(contents(), main_url);
  RenderFrameHostImpl* main_rfh = contents()->GetPrimaryMainFrame();
  // Create and navigate a child frame.
  RenderFrameHostImpl* child_rfh = static_cast<RenderFrameHostImpl*>(
      RenderFrameHostTester::For(main_rfh)->AppendChild("iframe"));
  child_rfh = static_cast<RenderFrameHostImpl*>(
      NavigationSimulator::NavigateAndCommitFromDocument(child_url, child_rfh));

  ASSERT_NE(main_rfh->GetAXTreeID(), child_rfh->GetAXTreeID());
  FakeImageDownloader fake_downloader;
  fake_downloader.Init(child_rfh->GetRemoteInterfaces());

  constexpr int kAxNodeId = 42;
  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  bitmap.eraseColor(SK_ColorBLUE);
  fake_downloader.SetFakeResponseData(kAxNodeId, {bitmap}, {gfx::Size(10, 10)});

  base::test::TestFuture<int, int, const GURL&, const std::vector<SkBitmap>&,
                         const std::vector<gfx::Size>&>
      future;
  contents()->DownloadImageFromAxNode(
      child_rfh->GetAXTreeID(), kAxNodeId, /*preferred_size=*/gfx::Size(),
      /*max_bitmap_size=*/0, /*bypass_cache=*/false, future.GetCallback());

  ASSERT_TRUE(future.Wait());
  EXPECT_EQ(0, std::get<1>(future.Get()));

  // Check that we received the correct bitmap from the fake downloader.
  const auto& bitmaps = std::get<3>(future.Get());
  ASSERT_EQ(1u, bitmaps.size());
  EXPECT_EQ(10, bitmaps[0].width());
  EXPECT_EQ(10, bitmaps[0].height());
  EXPECT_EQ(SK_ColorBLUE, bitmaps[0].getColor(5, 5));
}

// Test that the WebContentsObserver is notified when a fetch keepalive request
// is created in a given RenderFrameHost.
TEST_F(WebContentsImplTest, OnKeepAliveRequestCreated) {
  TestWebContentsObserver observer(contents());
  TestRenderFrameHost* rfh = main_test_rfh();
  network::ResourceRequest request;
  request.url = GURL("https://example.com");
  request.keepalive = true;
  request.keepalive_token = base::UnguessableToken::Create();

  rfh->OnKeepAliveRequestCreated(request);

  EXPECT_EQ(request.url, observer.fetch_keepalive_request().url);
  EXPECT_EQ(request.keepalive, observer.fetch_keepalive_request().keepalive);
  EXPECT_EQ(request.keepalive_token,
            observer.fetch_keepalive_request().keepalive_token);
}

TEST_F(WebContentsImplTest, RegisterFocusSelectionBoundsChanged) {
  TextInputManager* text_input_manager = contents()->GetTextInputManager();
  ASSERT_TRUE(text_input_manager);
  EXPECT_FALSE(text_input_manager->HasObserver(contents()));

  int call_count = 0;
  base::CallbackListSubscription subscription =
      contents()->RegisterFocusSelectionBoundsChanged(
          base::BindLambdaForTesting(
              [&call_count](RenderWidgetHostView* view) { call_count++; }));

  EXPECT_TRUE(text_input_manager->HasObserver(contents()));
  EXPECT_EQ(0, call_count);

  contents()->OnSelectionBoundsChanged(text_input_manager, nullptr);
  EXPECT_EQ(1, call_count);

  subscription = base::CallbackListSubscription();
  EXPECT_FALSE(text_input_manager->HasObserver(contents()));
}

// The renderer-supplied selection bounding box is stored unclamped, but
// GetTextSelectionBounds() is used to position UI, so it clips the selection
// to the visible viewport and returns nullopt when completely offscreen.
TEST_F(WebContentsImplTest, GetTextSelectionBoundsIsClippedToView) {
  TestRenderFrameHost* rfh = main_test_rfh();
  auto* view = static_cast<RenderWidgetHostViewBase*>(rfh->GetView());
  ASSERT_TRUE(view);
  view->SetBounds(gfx::Rect(100, 50, 800, 600));

  // Fetching the manager through the view is what registers the view with it.
  TextInputManager* text_input_manager = view->GetTextInputManager();
  ASSERT_TRUE(text_input_manager);
  ASSERT_EQ(text_input_manager, contents()->GetTextInputManager());

  ui::mojom::TextInputState state;
  state.type = ui::TEXT_INPUT_TYPE_TEXT;
  text_input_manager->UpdateTextInputState(view, state);

  const gfx::Rect anchor_rect(8, 16, 0, 19);
  const gfx::Vector2d offset = view->GetViewBounds().OffsetFromOrigin();

  const gfx::Rect out_of_view_bounding_box(200, -120, 40, 20);
  text_input_manager->SelectionBoundsChanged(
      view, anchor_rect, base::i18n::LEFT_TO_RIGHT, anchor_rect,
      base::i18n::LEFT_TO_RIGHT, out_of_view_bounding_box,
      /*is_anchor_first=*/true);
  const TextInputManager::SelectionRegion* region =
      text_input_manager->GetSelectionRegion(view);
  ASSERT_TRUE(region);
  EXPECT_EQ(region->bounding_box, out_of_view_bounding_box);
  EXPECT_FALSE(contents()->GetTextSelectionBounds(rfh).has_value());

  const gfx::Rect partially_visible_box(200, -10, 40, 20);
  text_input_manager->SelectionBoundsChanged(
      view, anchor_rect, base::i18n::LEFT_TO_RIGHT, anchor_rect,
      base::i18n::LEFT_TO_RIGHT, partially_visible_box,
      /*is_anchor_first=*/true);
  EXPECT_EQ(region->bounding_box, partially_visible_box);
  EXPECT_EQ(contents()->GetTextSelectionBounds(rfh),
            gfx::Rect(gfx::Point(200, 0) + offset, gfx::Size(40, 10)));

  const gfx::Rect in_view_box(200, 100, 40, 20);
  text_input_manager->SelectionBoundsChanged(
      view, anchor_rect, base::i18n::LEFT_TO_RIGHT, anchor_rect,
      base::i18n::LEFT_TO_RIGHT, in_view_box,
      /*is_anchor_first=*/true);
  EXPECT_EQ(contents()->GetTextSelectionBounds(rfh),
            gfx::Rect(gfx::Point(200, 100) + offset, gfx::Size(40, 20)));
}

class WebContentsImplTestKeyboardEvents
    : public WebContentsImplTest,
      public testing::WithParamInterface<blink::WebInputEvent::Type> {};

INSTANTIATE_TEST_SUITE_P(
    WebContentsImplTest,
    WebContentsImplTestKeyboardEvents,
    testing::Values(blink::WebInputEvent::Type::kKeyDown,
                    blink::WebInputEvent::Type::kRawKeyDown));

TEST_P(WebContentsImplTestKeyboardEvents,
       EventUpdatesRecentInteractionTracking) {
  ASSERT_FALSE(contents()->HasRecentInteraction());
  const int no_modifiers = 0;
  const base::TimeTicks dummy_timestamp{};
  input::NativeWebKeyboardEvent event{blink::WebInputEvent::Type::kKeyDown,
                                      no_modifiers, dummy_timestamp};
  contents()->DidReceiveInputEvent(
      contents()->GetRenderWidgetHostWithPageFocus(), event);
  EXPECT_TRUE(contents()->HasRecentInteraction());
}

TEST_F(WebContentsImplTest, HandleKeyboardEventIgnoredWhenNotVisible) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderWidgetHost* rwh = main_test_rfh()->GetRenderWidgetHost();
  rwh->input_router()->MakeActive();
  mojo::Remote<blink::mojom::WidgetInputHandler> widget_input_handler_remote;
  MockWidgetInputHandler input_handler(
      widget_input_handler_remote.BindNewPipeAndPassReceiver(),
      mojo::NullRemote());
  rwh->GetRenderInputRouter()->SetWidgetInputHandlerForTesting(
      std::move(widget_input_handler_remote));
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());

  auto forward_and_get_dispatched = [&]() {
    input_handler.GetAndResetDispatchedMessages();
    rwh->ForwardKeyboardEvent(event);
    base::RunLoop().RunUntilIdle();
    return input_handler.GetAndResetDispatchedMessages();
  };

  // Visible WebContents forwards unprocessed keyboard event acks to its
  // delegate.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  ASSERT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  {
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());
    EXPECT_CALL(delegate, HandleKeyboardEvent(contents(), ::testing::_))
        .WillOnce(::testing::Return(true));
    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    base::RunLoop().RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Hiding with a stay-hidden capturer (e.g. thumbnail capture during a tab
  // switch) keeps the view painting in kHiddenButPainting so the
  // RenderWidgetHost stays unhidden, but a delayed unprocessed keyboard event
  // ack must not be forwarded to the delegate.
  {
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());

    auto capturer_handle = contents()->IncrementCapturerCount(
        gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
        /*is_activity=*/false);
    contents()->UpdateWebContentsVisibility(Visibility::HIDDEN);
    ASSERT_EQ(Visibility::HIDDEN, contents()->GetVisibility());
    ASSERT_EQ(PageVisibilityState::kHiddenButPainting,
              contents()->GetPageVisibilityState());
    ASSERT_TRUE(view->is_showing());
    EXPECT_FALSE(rwh->IsHidden());

    EXPECT_CALL(delegate, HandleKeyboardEvent(::testing::_, ::testing::_))
        .Times(0);
    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    base::RunLoop().RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }

  // Showing the WebContents again resumes forwarding to the delegate.
  contents()->UpdateWebContentsVisibility(Visibility::VISIBLE);
  ASSERT_EQ(PageVisibilityState::kVisible,
            contents()->GetPageVisibilityState());
  {
    MockWidgetInputHandler::MessageVector dispatched =
        forward_and_get_dispatched();
    ASSERT_EQ(1u, dispatched.size());
    ASSERT_TRUE(dispatched[0]->ToEvent());
    EXPECT_CALL(delegate, HandleKeyboardEvent(contents(), ::testing::_))
        .WillOnce(::testing::Return(true));
    dispatched[0]->ToEvent()->CallCallback(
        blink::mojom::InputEventResultState::kNotConsumed);
    base::RunLoop().RunUntilIdle();
    testing::Mock::VerifyAndClearExpectations(&delegate);
  }
}

TEST_F(WebContentsImplTest, ProcessSelectAudioOutputNoDelegate) {
  SelectAudioOutputRequest dummy_request(content::GlobalRenderFrameHostId(0, 0),
                                         std::vector<AudioOutputDeviceInfo>());

  bool callback_run = false;

  contents()->ProcessSelectAudioOutput(
      dummy_request,
      base::BindLambdaForTesting(
          [&](base::expected<std::string, content::SelectAudioOutputError>
                  result) {
            EXPECT_FALSE(result.has_value());
            EXPECT_EQ(result.error(),
                      content::SelectAudioOutputError::kNotSupported);
            callback_run = true;
          }));

  ASSERT_TRUE(callback_run);
}

TEST_F(WebContentsImplTest, ProcessSelectAudioOutputInactiveFrame) {
  class RecordingAudioOutputWebContentsDelegate : public WebContentsDelegate {
   public:
    void ProcessSelectAudioOutput(const SelectAudioOutputRequest& request,
                                  SelectAudioOutputCallback callback) override {
      delegate_called_ = true;
      std::move(callback).Run("device_id");
    }
    bool delegate_called() const { return delegate_called_; }

   private:
    bool delegate_called_ = false;
  };

  RecordingAudioOutputWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  TestRenderFrameHost* rfh = contents()->GetPrimaryMainFrame();
  rfh->SetLifecycleState(
      RenderFrameHostImpl::LifecycleStateImpl::kInBackForwardCache);

  SelectAudioOutputRequest request(rfh->GetGlobalId(),
                                   std::vector<AudioOutputDeviceInfo>());
  base::test::TestFuture<
      base::expected<std::string, content::SelectAudioOutputError>>
      future;
  contents()->ProcessSelectAudioOutput(request, future.GetCallback());

  const auto& result = future.Get();
  ASSERT_FALSE(result.has_value());
  EXPECT_EQ(result.error(), content::SelectAudioOutputError::kOtherError);
  EXPECT_FALSE(delegate.delegate_called());

  contents()->SetDelegate(nullptr);
}

TEST_F(WebContentsImplTest, IsLoadingExcludingAdFrames) {
  const GURL main_url("https://a.com");
  const GURL child_url("https://b.com");
  const GURL ad_url("https://c.com");

  contents()->NavigateAndCommit(main_url);

  // Start a browser-initiated main frame navigation.
  auto main_frame_navigation =
      NavigationSimulator::CreateBrowserInitiated(main_url, contents());
  main_frame_navigation->ReadyToCommit();
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(contents()->IsLoadingExcludingAdSubframes());

  main_frame_navigation->Commit();
  EXPECT_FALSE(contents()->IsLoading());
  EXPECT_FALSE(contents()->IsLoadingExcludingAdSubframes());

  RenderFrameHostImpl* main_rfh = contents()->GetPrimaryMainFrame();
  // Create a child frame.
  RenderFrameHost* child_rfh =
      RenderFrameHostTester::For(main_rfh)->AppendChild("iframe");

  // Start a renderer-initiated child frame navigation.
  auto child_navigation =
      NavigationSimulator::CreateRendererInitiated(child_url, child_rfh);
  child_navigation->ReadyToCommit();
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_TRUE(contents()->IsLoadingExcludingAdSubframes());

  child_navigation->Commit();
  EXPECT_FALSE(contents()->IsLoading());
  EXPECT_FALSE(contents()->IsLoadingExcludingAdSubframes());

  // Now set the child frame to be an ad frame.
  child_rfh = contents()
                  ->GetPrimaryFrameTree()
                  .root()
                  ->child_at(0)
                  ->current_frame_host();
  child_rfh->UpdateToAdFrame();

  // Start the navigation again for the ad frame.
  auto ad_frame_navigation =
      NavigationSimulator::CreateRendererInitiated(ad_url, child_rfh);
  ad_frame_navigation->ReadyToCommit();
  // Note the loading state is different depending on whether ad subframes are
  // excluded when checking loading state.
  EXPECT_TRUE(contents()->IsLoading());
  EXPECT_FALSE(contents()->IsLoadingExcludingAdSubframes());

  ad_frame_navigation->Commit();
  EXPECT_FALSE(contents()->IsLoading());
  EXPECT_FALSE(contents()->IsLoadingExcludingAdSubframes());
}

TEST_F(WebContentsImplTest, SetIgnoreZoomGestures) {
  MockWebContentsDelegate delegate;
  contents()->SetDelegate(&delegate);

  // Setup Gesture Events
  blink::WebGestureEvent pinch_event(
      blink::WebInputEvent::Type::kGesturePinchUpdate,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now(),
      blink::WebGestureDevice::kTouchpad);

  blink::WebGestureEvent double_tap_event(
      blink::WebInputEvent::Type::kGestureDoubleTap,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now(),
      blink::WebGestureDevice::kTouchscreen);

  blink::WebGestureEvent scroll_event(
      blink::WebInputEvent::Type::kGestureScrollUpdate,
      blink::WebInputEvent::kNoModifiers, base::TimeTicks::Now(),
      blink::WebGestureDevice::kTouchscreen);

  // Default case. Zoom gesture events are not ignored.
  EXPECT_CALL(delegate, PreHandleGestureEvent(::testing::_, ::testing::_))
      .WillRepeatedly(::testing::Return(false));
  EXPECT_FALSE(contents()->PreHandleGestureEvent(pinch_event));
  EXPECT_FALSE(contents()->PreHandleGestureEvent(double_tap_event));
  testing::Mock::VerifyAndClearExpectations(&delegate);

  // Only pinch and Double Tab gestures should be ignored.
  contents()->SetIgnoreZoomGestures(true);
  EXPECT_CALL(delegate, PreHandleGestureEvent(::testing::_, ::testing::_))
      .Times(0);
  EXPECT_TRUE(contents()->PreHandleGestureEvent(pinch_event));
  EXPECT_TRUE(contents()->PreHandleGestureEvent(double_tap_event));

  testing::Mock::VerifyAndClearExpectations(&delegate);

  EXPECT_CALL(delegate, PreHandleGestureEvent(::testing::_, ::testing::_))
      .WillOnce(::testing::Return(false));
  EXPECT_FALSE(contents()->PreHandleGestureEvent(scroll_event));
}

namespace {

// Records what observers see when a drag starts.
class DragStartObserver : public WebContentsObserver {
 public:
  explicit DragStartObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void DidStartDrag(RenderFrameHost* source_rfh,
                    const DropData& drop_data) override {
    ++call_count_;
    observed_drag_id_ = drop_data.drag_id;
    observed_rfh_token_ = source_rfh->GetGlobalFrameToken();
  }

  int call_count() const { return call_count_; }
  const std::optional<base::UnguessableToken>& observed_drag_id() const {
    return observed_drag_id_;
  }
  const GlobalRenderFrameHostToken& observed_rfh_token() const {
    return observed_rfh_token_;
  }

 private:
  int call_count_ = 0;
  std::optional<base::UnguessableToken> observed_drag_id_;
  GlobalRenderFrameHostToken observed_rfh_token_;
};

}  // namespace

TEST_F(WebContentsImplTest, ObserverNotifiedOnDragStartWithDragId) {
  DragStartObserver observer(contents());

  GlobalRenderFrameHostToken source_rfh_token =
      main_test_rfh()->GetGlobalFrameToken();

  DropData drop_data;
  contents()->OnStartDragging(&drop_data, source_rfh_token);

  // Observers key drag-start state on `drag_id`, so it must already be
  // assigned by the time the notification fires.
  EXPECT_EQ(observer.call_count(), 1);
  ASSERT_TRUE(drop_data.drag_id.has_value());
  EXPECT_FALSE(drop_data.drag_id->is_empty());
  EXPECT_TRUE(drop_data.custom_data.empty())
      << "custom_data must remain untouched so internal drag tokens never leak "
         "to web renderers via DataTransfer.";
  EXPECT_EQ(observer.observed_drag_id(), drop_data.drag_id);
  EXPECT_EQ(observer.observed_rfh_token(), source_rfh_token);

  DropData second_drop_data;
  contents()->OnStartDragging(&second_drop_data, source_rfh_token);
  ASSERT_TRUE(second_drop_data.drag_id.has_value());
  EXPECT_NE(*drop_data.drag_id, *second_drop_data.drag_id);
}

TEST_F(WebContentsImplTest, ObserverNotNotifiedIfInvalidSourceFrame) {
  DragStartObserver observer(contents());

  DropData drop_data;
  contents()->OnStartDragging(&drop_data, GlobalRenderFrameHostToken());

  EXPECT_EQ(observer.call_count(), 0);
  EXPECT_FALSE(drop_data.drag_id.has_value());
  EXPECT_TRUE(drop_data.custom_data.empty());
}

TEST_F(WebContentsImplTest, ConstrainPopupBounds) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  const int kLineOfDeath = 150;
  view->SetBounds(gfx::Rect(50, kLineOfDeath, 800, 600));

  // A popup whose top is above the line of death is clamped to the line of
  // death.
  gfx::Rect above_line_of_death(100, 50, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(above_line_of_death),
            gfx::Rect(100, kLineOfDeath, 200, 100));

  // If moving the popup down to the line of death would push its bottom past
  // the display's work area, its height is reduced to fit within the work area.
  const gfx::Rect work_area =
      display::Screen::Get()->GetPrimaryDisplay().work_area();
  ASSERT_GT(work_area.bottom(), kLineOfDeath);
  const int kTallHeight = work_area.bottom() - 50;
  gfx::Rect tall_popup_above_line_of_death(100, 50, 200, kTallHeight);
  EXPECT_EQ(
      contents()->ConstrainPopupBounds(tall_popup_above_line_of_death),
      gfx::Rect(100, kLineOfDeath, 200, work_area.bottom() - kLineOfDeath));

#if !BUILDFLAG(IS_WIN)
  // If the top-level view is below the work area (e.g. a Wayland window, whose
  // origin doesn't match its output's), the popup keeps its height instead of
  // being clipped to empty. Windows always fits popups to the display work area
  // (see ConstrainPopupBoundsToDisplayWorkArea).
  const int kBelowWorkArea = work_area.bottom() + 100;
  view->SetBounds(gfx::Rect(50, kBelowWorkArea, 800, 600));
  EXPECT_EQ(contents()->ConstrainPopupBounds(above_line_of_death),
            gfx::Rect(100, kBelowWorkArea, 200, 100));
  view->SetBounds(gfx::Rect(50, kLineOfDeath, 800, 600));
#endif

  // A popup whose top is exactly at the line of death is unchanged.
  gfx::Rect at_line_of_death(100, kLineOfDeath, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(at_line_of_death),
            at_line_of_death);

  // A popup whose top is below the line of death is unchanged.
  gfx::Rect below_line_of_death(100, 200, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(below_line_of_death),
            below_line_of_death);

  // If the line of death moves, clamping respects the new line of death.
  const int kNewLineOfDeath = 250;
  view->SetBounds(gfx::Rect(50, kNewLineOfDeath, 800, 600));
  EXPECT_EQ(contents()->ConstrainPopupBounds(above_line_of_death),
            gfx::Rect(100, kNewLineOfDeath, 200, 100));

  // When the feature is disabled, popups above the line of death are not
  // clamped.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      blink::features::kLimitPopupWidgetHostPosition);
  EXPECT_EQ(contents()->ConstrainPopupBounds(above_line_of_death),
            above_line_of_death);
}

TEST_F(WebContentsImplTest, ConstrainPopupBoundsWithAnchor) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  const int kLineOfDeath = 150;
  view->SetBounds(gfx::Rect(50, kLineOfDeath, 800, 600));

  const gfx::Rect work_area =
      display::Screen::Get()->GetPrimaryDisplay().work_area();
  ASSERT_GT(work_area.bottom(), kLineOfDeath + 200);

  // A popup placed above an anchor near the bottom of the work area has its
  // top clipped to the line of death while keeping its bottom at the anchor.
  const gfx::Rect bottom_anchor(100, work_area.bottom() - 40, 200, 20);
  const gfx::Rect above_bottom_anchor(100, 50, 200, bottom_anchor.y() - 50);
  EXPECT_EQ(
      contents()->ConstrainPopupBoundsInternal(above_bottom_anchor,
                                               bottom_anchor),
      gfx::Rect(100, kLineOfDeath, 200, bottom_anchor.y() - kLineOfDeath));

  // A popup that extends past its anchor (e.g. placed beside the anchor when
  // space is tight) is not clipped to the gap between the line of death and
  // the anchor.
  const gfx::Rect top_anchor(15, kLineOfDeath + 8, 50, 27);
  const gfx::Rect beside_anchor(65, kLineOfDeath, 234, 252);
  EXPECT_EQ(contents()->ConstrainPopupBoundsInternal(beside_anchor, top_anchor),
            beside_anchor);
  const gfx::Rect beside_anchor_above_lod(65, kLineOfDeath - 20, 234, 252);
  EXPECT_EQ(contents()->ConstrainPopupBoundsInternal(beside_anchor_above_lod,
                                                     top_anchor),
            gfx::Rect(65, kLineOfDeath, 234, 252));

  // When more space is available below the anchor than above it, an
  // above-anchor popup is shifted down rather than clipped to the small gap.
  const gfx::Rect above_top_anchor(100, 50, 200, top_anchor.y() - 50);
  EXPECT_EQ(
      contents()->ConstrainPopupBoundsInternal(above_top_anchor, top_anchor),
      gfx::Rect(100, kLineOfDeath, 200, top_anchor.y() - 50));

  // A popup whose bottom is at or above the line of death is shifted down
  // instead of being clipped to empty.
  const gfx::Rect completely_above(100, 20, 200, 50);
  EXPECT_EQ(
      contents()->ConstrainPopupBoundsInternal(completely_above, bottom_anchor),
      gfx::Rect(100, kLineOfDeath, 200, 50));

#if !BUILDFLAG(IS_WIN)
  // If the top-level view is below the work area (e.g. a Wayland window, whose
  // origin doesn't match its output's), a popup above its anchor is shifted
  // down instead of being clipped to the line of death or the work area.
  // Windows always fits popups to the display work area (see
  // ConstrainPopupBoundsToDisplayWorkArea).
  const int kBelowWorkArea = work_area.bottom() + 100;
  view->SetBounds(gfx::Rect(50, kBelowWorkArea, 800, 600));
  const gfx::Rect anchor(100, kBelowWorkArea + 100, 200, 20);
  const gfx::Rect above_anchor(100, anchor.y() - 150, 200, 150);
  EXPECT_EQ(contents()->ConstrainPopupBoundsInternal(above_anchor, anchor),
            gfx::Rect(100, kBelowWorkArea, 200, 150));
#endif
}

#if BUILDFLAG(IS_WIN)
TEST_F(WebContentsImplTest, ConstrainPopupBoundsToDisplayWorkArea) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  const gfx::Rect work_area =
      display::Screen::Get()->GetPrimaryDisplay().work_area();
  ASSERT_FALSE(work_area.IsEmpty());
  ASSERT_GE(work_area.width(), 300);
  const int kLineOfDeath = work_area.y() + 150;
  ASSERT_GT(work_area.bottom(), kLineOfDeath + 150);
  view->SetBounds(gfx::Rect(work_area.x() + 50, kLineOfDeath,
                            work_area.width() - 50, work_area.height() - 150));

  // A popup extending past the right edge of the display is shifted left to fit
  // within the display's work area.
  const gfx::Rect overhangs_right(work_area.right() - 50, kLineOfDeath, 200,
                                  100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(overhangs_right),
            gfx::Rect(work_area.right() - 200, kLineOfDeath, 200, 100));

  // A popup wider than the display's work area is clamped to the work area
  // width and origin.
  const gfx::Rect wider_than_display(work_area.x() - 100, kLineOfDeath,
                                     work_area.width() + 500, 80);
  EXPECT_EQ(contents()->ConstrainPopupBounds(wider_than_display),
            gfx::Rect(work_area.x(), kLineOfDeath, work_area.width(), 80));

  // A popup positioned completely outside the display's work area is moved
  // inside it.
  const gfx::Rect outside_right(work_area.right() + 100, kLineOfDeath, 200,
                                100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(outside_right),
            gfx::Rect(work_area.right() - 200, kLineOfDeath, 200, 100));

  // A popup taller than the remaining space below the view top is clamped
  // vertically without moving above the view top.
  const gfx::Rect taller_than_display(work_area.x() + 100, kLineOfDeath, 200,
                                      work_area.height() + 500);
  EXPECT_EQ(contents()->ConstrainPopupBounds(taller_than_display),
            gfx::Rect(work_area.x() + 100, kLineOfDeath, 200,
                      work_area.bottom() - kLineOfDeath));

  // A popup extending past the bottom edge is shifted up to fit within the work
  // area when there is room below the view top.
  const gfx::Rect overhangs_bottom(work_area.x() + 100, work_area.bottom() - 50,
                                   200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(overhangs_bottom),
            gfx::Rect(work_area.x() + 100, work_area.bottom() - 100, 200, 100));

  // Extreme origin coordinates are clamped safely within the display work area.
  constexpr int kMaxInt = std::numeric_limits<int>::max();
  constexpr int kMinInt = std::numeric_limits<int>::min();
  const gfx::Rect extreme_max_near_edge(kMaxInt - 10, kMaxInt - 10, 100, 100);
  EXPECT_EQ(
      contents()->ConstrainPopupBounds(extreme_max_near_edge),
      gfx::Rect(work_area.right() - extreme_max_near_edge.width(),
                work_area.bottom() - extreme_max_near_edge.height(),
                extreme_max_near_edge.width(), extreme_max_near_edge.height()));
  const gfx::Rect extreme_max_exact(kMaxInt - 200, kLineOfDeath, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(extreme_max_exact),
            gfx::Rect(work_area.right() - 200, kLineOfDeath, 200, 100));
  const gfx::Rect extreme_min(kMinInt, kMinInt, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(extreme_min),
            gfx::Rect(work_area.x(), kLineOfDeath, 200, 100));

  // A zero-sized popup outside the work area has its origin clamped while
  // preserving its zero dimensions.
  const gfx::Rect zero_size_outside(work_area.right() + 50, kLineOfDeath, 0, 0);
  EXPECT_EQ(contents()->ConstrainPopupBounds(zero_size_outside),
            gfx::Rect(work_area.right(), kLineOfDeath, 0, 0));

  // When the view top is close to the bottom of the work area, fitting within
  // the work area does not move the popup above the view top.
  const int kNearBottom = work_area.bottom() - 60;
  view->SetBounds(gfx::Rect(work_area.x() + 50, kNearBottom, 400, 200));
  const gfx::Rect near_bottom_popup(work_area.x() + 100, kNearBottom + 20, 200,
                                    100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(near_bottom_popup),
            gfx::Rect(work_area.x() + 100, kNearBottom, 200, 60));

  // When the view top is below the work area, the constrained popup height is
  // reduced to zero.
  const int kBelowWorkArea = work_area.bottom() + 20;
  view->SetBounds(gfx::Rect(work_area.x() + 50, kBelowWorkArea, 400, 200));
  const gfx::Rect below_work_area_popup(work_area.x() + 100, kBelowWorkArea,
                                        200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(below_work_area_popup),
            gfx::Rect(work_area.x() + 100, kBelowWorkArea, 200, 0));
}

TEST_F(WebContentsImplTest, ConstrainPopupBoundsToSecondaryDisplayWorkArea) {
  class ScopedMultiDisplayScreen : public display::ScreenBase {
   public:
    ScopedMultiDisplayScreen() : original_screen_(display::Screen::Get()) {
      display::Screen::SetScreenInstance(nullptr);
      display::Screen::SetScreenInstance(this);
    }
    ~ScopedMultiDisplayScreen() override {
      display::Screen::SetScreenInstance(nullptr);
      display::Screen::SetScreenInstance(original_screen_);
    }

    void AddDisplay(const display::Display& display, bool is_primary) {
      ProcessDisplayChanged(display, is_primary);
    }

    void set_view_display(const display::Display& display) {
      view_display_ = display;
    }

    display::Display GetDisplayNearestWindow(
        gfx::NativeWindow window) const override {
      return view_display_.is_valid() ? view_display_ : GetPrimaryDisplay();
    }

   private:
    raw_ptr<display::Screen> original_screen_;
    display::Display view_display_;
  };

  ScopedMultiDisplayScreen screen;
  display::Display primary_display(1, gfx::Rect(0, 0, 1920, 1080));
  primary_display.set_work_area(gfx::Rect(0, 0, 1920, 1040));
  primary_display.set_device_scale_factor(1.0f);
  screen.AddDisplay(primary_display, /*is_primary=*/true);

  const gfx::Rect secondary_work_area(1920, 140, 1280, 640);
  display::Display secondary_display(2, gfx::Rect(1920, 100, 1280, 720));
  secondary_display.set_work_area(secondary_work_area);
  secondary_display.set_device_scale_factor(1.5f);
  screen.AddDisplay(secondary_display, /*is_primary=*/false);
  screen.set_view_display(secondary_display);

  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  const int kLineOfDeath = secondary_work_area.y() + 60;
  view->SetBounds(
      gfx::Rect(secondary_work_area.x() + 50, kLineOfDeath, 800, 500));

  // A popup overhanging left onto the primary display is shifted right into the
  // hosting secondary display's work area.
  const gfx::Rect spills_onto_primary(secondary_work_area.x() - 70,
                                      kLineOfDeath + 20, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(spills_onto_primary),
            gfx::Rect(secondary_work_area.x(), kLineOfDeath + 20, 200, 100));

  // A popup overhanging past the secondary display's right edge is shifted
  // left to fit within the secondary display's work area.
  const gfx::Rect overhangs_right(secondary_work_area.right() - 100,
                                  kLineOfDeath + 20, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(overhangs_right),
            gfx::Rect(secondary_work_area.right() - 200, kLineOfDeath + 20, 200,
                      100));

  // A popup positioned completely on the primary display is constrained into
  // the hosting secondary display's work area at or below the view top.
  const gfx::Rect on_primary_display(100, 100, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(on_primary_display),
            gfx::Rect(secondary_work_area.x(), kLineOfDeath, 200, 100));

  // When the view top is above the secondary display's work area top, the
  // popup is clamped down to `secondary_work_area.y()`.
  view->SetBounds(gfx::Rect(secondary_work_area.x() + 50,
                            secondary_work_area.y() - 20, 800, 500));
  const gfx::Rect above_work_area_top(secondary_work_area.x() + 80,
                                      secondary_work_area.y() - 20, 200, 100);
  EXPECT_EQ(contents()->ConstrainPopupBounds(above_work_area_top),
            gfx::Rect(secondary_work_area.x() + 80, secondary_work_area.y(),
                      200, 100));
}
#endif  // BUILDFLAG(IS_WIN)

TEST_F(WebContentsImplTest, SetPopupWidgetBoundsPermissionExclusionArea) {
  TestRenderWidgetHostView* view = static_cast<TestRenderWidgetHostView*>(
      contents()->GetRenderWidgetHostView());
  constexpr int kLineOfDeath = 150;
  view->SetBounds(gfx::Rect(50, kLineOfDeath, 800, 600));

  RenderFrameHostImpl* main_rfh = contents()->GetPrimaryMainFrame();
  const int32_t process_id = main_rfh->GetProcess()->GetDeprecatedID();
  auto create_self_owned_popup = [&]() -> RenderWidgetHostImpl* {
    const int32_t routing_id = main_rfh->GetProcess()->GetNextRoutingID();
    RenderWidgetHostImpl* popup_host = RenderWidgetHostFactory::CreateSelfOwned(
        &contents()->GetPrimaryFrameTree(), contents(),
        main_rfh->GetSiteInstance()->group()->GetSafeRef(), routing_id,
        /*hidden=*/false, main_rfh->GetGlobalId());
    // Self-deleting view owned by `popup_host`.
    new TestRenderWidgetHostView(popup_host);
    return popup_host;
  };

  auto* permission_controller = static_cast<PermissionControllerImpl*>(
      browser_context()->GetPermissionController());
  const gfx::Rect exclusion_area(100, kLineOfDeath, 200, 100);
  permission_controller->set_exclusion_area_bounds_for_tests(exclusion_area);

  // Bounds outside the permission exclusion area update the popup view and keep
  // the popup widget alive.
  RenderWidgetHostImpl* popup_host = create_self_owned_popup();
  const int32_t routing_id_1 = popup_host->GetRoutingID();
  const gfx::Rect safe_bounds(400, 300, 200, 100);
  contents()->SetPopupWidgetBounds(popup_host, safe_bounds);
  ASSERT_EQ(RenderWidgetHost::FromID(process_id, routing_id_1), popup_host);
  EXPECT_EQ(popup_host->GetView()->GetViewBounds(), safe_bounds);

  // Bounds above the line of death that clamp onto the permission exclusion
  // area close and destroy the self-owned popup widget.
  const gfx::Rect clamped_onto_exclusion_area(150, 50, 200, 80);
  contents()->SetPopupWidgetBounds(popup_host, clamped_onto_exclusion_area);
  EXPECT_FALSE(RenderWidgetHost::FromID(process_id, routing_id_1));

#if defined(USE_AURA)
  // On Aura, if the stored anchor's vertically flipped placement intersects the
  // exclusion area, SetPopupWidgetBounds closes and destroys the popup widget
  // even when direct bounds do not intersect.
  RenderWidgetHostImpl* anchored_popup = create_self_owned_popup();
  const int32_t routing_id_2 = anchored_popup->GetRoutingID();
  anchored_popup->set_popup_anchor_rect(gfx::Rect(100, 300, 100, 20));

  const gfx::Rect safe_short_bounds(400, 300, 200, 40);
  contents()->SetPopupWidgetBounds(anchored_popup, safe_short_bounds);
  ASSERT_EQ(RenderWidgetHost::FromID(process_id, routing_id_2), anchored_popup);
  EXPECT_EQ(anchored_popup->GetView()->GetViewBounds(), safe_short_bounds);

  const gfx::Rect tall_flipped_intersecting_bounds(400, 300, 200, 100);
  contents()->SetPopupWidgetBounds(anchored_popup,
                                   tall_flipped_intersecting_bounds);
  EXPECT_FALSE(RenderWidgetHost::FromID(process_id, routing_id_2));
#endif  // defined(USE_AURA)

  // A non-self-owned RenderWidgetHostImpl must not crash on an intersecting
  // bounds update and must not apply the new bounds.
  RenderWidgetHostImpl* main_rwh = main_rfh->GetRenderWidgetHost();
  ASSERT_FALSE(main_rwh->is_self_owned());
  const gfx::Rect main_initial_bounds = main_rwh->GetView()->GetViewBounds();
  contents()->SetPopupWidgetBounds(main_rwh, clamped_onto_exclusion_area);
  EXPECT_EQ(main_rwh->GetView()->GetViewBounds(), main_initial_bounds);

  permission_controller->set_exclusion_area_bounds_for_tests(std::nullopt);
}

TEST_F(WebContentsImplTest, DestroyWebContentsWithFrameSinkIdOwnerView) {
  std::unique_ptr<WebContents> web_contents = CreateTestWebContents();
  auto* web_contents_impl = static_cast<WebContentsImpl*>(web_contents.get());
  RenderWidgetHostImpl* rwh =
      web_contents_impl->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_TRUE(rwh);
  EXPECT_EQ(rwh->delegate(), web_contents_impl);

  RenderWidgetHostViewBase* view = rwh->GetView();
  ASSERT_TRUE(view);
  view->SetIsFrameSinkIdOwner(true);

  // Destroy WebContents. Its destructor must detach the delegate from
  // the main frame widget so that subsequent FrameTree destruction does
  // not dereference a dead delegate in DestroyOrDefer().
  web_contents.reset();
}

TEST_F(WebContentsImplTest,
       InitializesFontRendererPreferencesFromSystemSettings) {
  blink::RendererPreferences expected_prefs;
  UpdateFontRendererPreferencesFromSystemSettings(&expected_prefs);

  const blink::RendererPreferences* actual_prefs =
      contents()->GetMutableRendererPrefs();
  EXPECT_EQ(actual_prefs->should_antialias_text,
            expected_prefs.should_antialias_text);
  EXPECT_EQ(actual_prefs->use_subpixel_positioning,
            expected_prefs.use_subpixel_positioning);
  EXPECT_EQ(actual_prefs->hinting, expected_prefs.hinting);
  EXPECT_EQ(actual_prefs->use_autohinter, expected_prefs.use_autohinter);
  EXPECT_EQ(actual_prefs->use_bitmaps, expected_prefs.use_bitmaps);
  EXPECT_EQ(actual_prefs->subpixel_rendering,
            expected_prefs.subpixel_rendering);
  EXPECT_EQ(actual_prefs->text_contrast, expected_prefs.text_contrast);
  EXPECT_EQ(actual_prefs->text_gamma, expected_prefs.text_gamma);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  const float original_dsf = gfx::GetFontRenderParamsDeviceScaleFactor();
  gfx::SetFontRenderParamsDeviceScaleFactor(1.25f);

  blink::RendererPreferences updated_prefs;
  UpdateFontRendererPreferencesFromSystemSettings(&updated_prefs);
  EXPECT_TRUE(updated_prefs.use_subpixel_positioning);

  // Check that we don't update the preferences when the content client says we
  // shouldn't.
  class SkipFontPrefsBrowserClient : public TestContentBrowserClient {
   public:
    bool ShouldUpdateFontRendererPreferencesFromSystemSettings()
        const override {
      return false;
    }
  };
  SkipFontPrefsBrowserClient test_client;
  ContentBrowserClient* old_client = SetBrowserClientForTesting(&test_client);

  std::unique_ptr<WebContents> skipped_contents = CreateTestWebContents();
  const blink::RendererPreferences* skipped_prefs =
      skipped_contents->GetMutableRendererPrefs();
  blink::RendererPreferences default_prefs;
  EXPECT_FALSE(skipped_prefs->use_subpixel_positioning);
  EXPECT_EQ(skipped_prefs->use_subpixel_positioning,
            default_prefs.use_subpixel_positioning);

  SetBrowserClientForTesting(old_client);
  gfx::SetFontRenderParamsDeviceScaleFactor(original_dsf);
#endif
}

namespace {

// Like `WebContentsImplTest`, but uses mock time so tests can advance past
// `WebContentsImpl`'s load-progress update throttling delay. Also makes
// `isolated_cross_site_url()` require a dedicated process (when needed on this
// platform) so that navigating to it creates a speculative RenderFrameHost.
class WebContentsImplMockTimeTest : public RenderViewHostTestHarness {
 public:
  WebContentsImplMockTimeTest()
      : RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    RenderViewHostTestHarness::SetUp();

    if (IsIsolatedOriginRequiredToGuaranteeDedicatedProcess()) {
      ChildProcessSecurityPolicyImpl::GetInstance()->AddFutureIsolatedOrigins(
          {url::Origin::Create(isolated_cross_site_url())},
          ChildProcessSecurityPolicy::IsolatedOriginSource::TEST,
          browser_context());
      SetContents(CreateTestWebContents());
    }
  }

  TestWebContents* contents() {
    return static_cast<TestWebContents*>(web_contents());
  }

  GURL isolated_cross_site_url() const {
    return GURL("http://isolated-cross-site.com");
  }
};

class LoadProgressRecordingObserver : public WebContentsObserver {
 public:
  explicit LoadProgressRecordingObserver(WebContents* web_contents)
      : WebContentsObserver(web_contents) {}

  void LoadProgressChanged(double progress) override {
    progress_updates_.push_back(progress);
  }

  const std::vector<double>& progress_updates() const {
    return progress_updates_;
  }

 private:
  std::vector<double> progress_updates_;
};

}  // namespace

// Regression test ensuring that aborting an in-flight navigation with a
// speculative RenderFrameHost before any navigation has committed (after the
// 100ms load-progress throttling window elapses) discards the speculative
// RenderFrameHost before computing final load progress, so
// `LoadProgressChanged(1.0)` is dispatched rather than getting stuck at initial
// progress (0.1).
TEST_F(
    WebContentsImplMockTimeTest,
    AbortingInitialDocSpeculativeRFHNavigationAfterDelayReportsFinalLoadProgress) {
  std::unique_ptr<TestWebContents> initial_doc_contents(TestWebContents::Create(
      browser_context(),
      SiteInstanceImpl::CreateForTesting(browser_context(),
                                         GURL("https://a.example.com/"))));
  initial_doc_contents->GetPrimaryMainFrame()->InitializeRenderFrameIfNeeded();
  ASSERT_FALSE(initial_doc_contents->GetPrimaryMainFrame()
                   ->has_committed_any_navigation());
  LoadProgressRecordingObserver observer(initial_doc_contents.get());

  auto navigation = NavigationSimulator::CreateBrowserInitiated(
      isolated_cross_site_url(), initial_doc_contents.get());
  navigation->Start();
  ASSERT_TRUE(initial_doc_contents->GetPrimaryFrameTree()
                  .root()
                  ->render_manager()
                  ->speculative_frame_host());
  ASSERT_FALSE(observer.progress_updates().empty());
  EXPECT_LT(observer.progress_updates().back(), 1.0);

  task_environment()->FastForwardBy(base::Milliseconds(200));

  navigation->Fail(net::ERR_ABORTED);
  task_environment()->FastForwardBy(base::Seconds(1));

  EXPECT_DOUBLE_EQ(1.0, observer.progress_updates().back());
}

// Same as above, after an initial page has already committed.
TEST_F(WebContentsImplMockTimeTest,
       AbortingSpeculativeRFHNavigationAfterDelayReportsFinalLoadProgress) {
  NavigationSimulator::NavigateAndCommitFromBrowser(
      contents(), GURL("https://a.example.com/"));
  LoadProgressRecordingObserver observer(contents());

  auto navigation = NavigationSimulator::CreateBrowserInitiated(
      isolated_cross_site_url(), contents());
  navigation->Start();
  ASSERT_TRUE(contents()
                  ->GetPrimaryFrameTree()
                  .root()
                  ->render_manager()
                  ->speculative_frame_host());
  ASSERT_FALSE(observer.progress_updates().empty());
  EXPECT_LT(observer.progress_updates().back(), 1.0);

  task_environment()->FastForwardBy(base::Milliseconds(200));

  navigation->Fail(net::ERR_ABORTED);
  task_environment()->FastForwardBy(base::Seconds(1));

  EXPECT_DOUBLE_EQ(1.0, observer.progress_updates().back());
}

using WebContentsImplDeathTest = WebContentsImplTest;

// Tests that `WebContentsImpl::Init()` enforces the `SiteInstance`,
// `IsInitialWebUI()`, and V2 preconditions when `is_for_initial_webui` is true.
TEST_F(WebContentsImplDeathTest, CreateForInitialWebUIPreconditions) {
  base::test::ScopedFeatureList feature_list(features::kInitialWebUI);

  class NonV2InitialWebUIConfig : public DefaultWebUIConfig<WebUIController> {
   public:
    NonV2InitialWebUIConfig()
        : DefaultWebUIConfig(kChromeUIScheme, "non-v2-initial") {}
    bool IsInitialWebUI() const override { return true; }
  };

  ScopedWebUIConfigRegistration non_initial_registration(
      std::make_unique<DefaultWebUIConfig<WebUIController>>(kChromeUIScheme,
                                                            "non-initial"));
  ScopedWebUIConfigRegistration non_v2_initial_registration(
      std::make_unique<NonV2InitialWebUIConfig>());

  // Missing `site_instance`.
  {
    WebContents::CreateParams params(browser_context());
    params.is_for_initial_webui = true;
    EXPECT_CHECK_DEATH(WebContents::Create(params));
  }

  // Unassigned `site_instance` (`HasSite()` is false).
  {
    WebContents::CreateParams params(browser_context(),
                                     SiteInstance::Create(browser_context()));
    params.is_for_initial_webui = true;
    EXPECT_CHECK_DEATH(WebContents::Create(params));
  }

  // `site_instance` for a WebUI whose `IsInitialWebUI()` is false.
  {
    WebContents::CreateParams params(
        browser_context(),
        SiteInstance::CreateForURL(browser_context(),
                                   GURL("chrome://non-initial/")));
    params.is_for_initial_webui = true;
    EXPECT_CHECK_DEATH(WebContents::Create(params));
  }

  // `site_instance` for an initial WebUI that does not support V2.
  {
    WebContents::CreateParams params(
        browser_context(),
        SiteInstance::CreateForURL(browser_context(),
                                   GURL("chrome://non-v2-initial/")));
    params.is_for_initial_webui = true;
    EXPECT_CHECK_DEATH(WebContents::Create(params));
  }
}

}  // namespace content
