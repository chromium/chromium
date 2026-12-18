// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_side_panel_ui_android.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/unguessable_token.h"
#include "chrome/browser/glic/android/glic_helper_android.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_side_panel_coordinator.h"
#include "chrome/browser/glic/service/glic_ui_embedder.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/widget/glic_co_browse_views.h"
#include "chrome/browser/glic/widget/glic_inactive_side_panel_ui_android.h"
#include "chrome/browser/glic/widget/glic_media_permission_helper_android.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/pwc/privileged_web_contents.h"
#include "chrome/browser/pwc/pwc_component_policy.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/drop_data.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/common/page/drag_operation.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/android/view_android.h"
#include "ui/android/window_android.h"
#include "ui/base/base_window.h"
#include "ui/base/mojom/window_show_state.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

// Records StopMicrophone() requests instead of forwarding them to a web client.
class FakeHost : public Host {
 public:
  explicit FakeHost(Profile* profile)
      : Host(profile,
             /*sharing_manager_provider=*/nullptr,
             /*glic_instance=*/nullptr,
             /*instance_delegate=*/nullptr) {}

  void StopMicrophone(base::OnceClosure done) override {
    ++stop_microphone_count_;
    std::move(done).Run();
  }

  bool IsShowingNativeLoading() const override {
    return showing_native_loading_;
  }
  void set_showing_native_loading(bool showing) {
    showing_native_loading_ = showing;
  }

  int stop_microphone_count() const { return stop_microphone_count_; }

 private:
  int stop_microphone_count_ = 0;
  bool showing_native_loading_ = false;
};

class FakeGlicSidePanelCoordinator : public GlicSidePanelCoordinator {
 public:
  explicit FakeGlicSidePanelCoordinator(tabs::TabInterface* tab)
      : GlicSidePanelCoordinator(tab) {}
  ~FakeGlicSidePanelCoordinator() override = default;

  // GlicSidePanelCoordinator:
  void Show(const ShowOptions& options) override { state_ = State::kShown; }
  void Close(const CloseOptions& options) override {
    if (co_browse_views_) {
      co_browse_views_->OnPanelClosed();
    }
    state_ = State::kClosed;
  }
  bool IsShowing() const override { return state_ == State::kShown; }
  State state() override { return state_; }
  bool SupportsPeek() const override { return true; }
  base::CallbackListSubscription AddStateCallback(
      base::RepeatingCallback<void(State state)> callback) override {
    return state_callbacks_.Add(std::move(callback));
  }
  void SetCoBrowseViews(
      std::unique_ptr<GlicCoBrowseViews> co_browse_views) override {
    co_browse_views_ = std::move(co_browse_views);
  }
  GlicCoBrowseViews* GetCoBrowseViews() const override {
    return co_browse_views_.get();
  }
  int GetPreferredWidth() override { return 400; }
  bool IsGlicSidePanelActive() override { return state_ != State::kClosed; }

  bool is_loading() const {
    return co_browse_views_ ? co_browse_views_->is_loading_for_testing()
                            : false;
  }
  const content::WebContents* last_web_contents() const {
    return co_browse_views_ ? co_browse_views_->web_contents_for_testing()
                            : nullptr;
  }

  void NotifyStateChanged(State state) {
    state_ = state;
    state_callbacks_.Notify(state_);
  }

 private:
  State state_ = State::kShown;
  std::unique_ptr<GlicCoBrowseViews> co_browse_views_;
  base::RepeatingCallbackList<void(State)> state_callbacks_;
};

class FakeGlicUiEmbedderDelegate : public GlicUiEmbedder::Delegate {
 public:
  explicit FakeGlicUiEmbedderDelegate(Host& host) : host_(host) {}
  ~FakeGlicUiEmbedderDelegate() override = default;

  void OnEmbedderWindowActivationChanged(bool has_focus) override {
    activation_changes_.push_back(has_focus);
  }
  void SwitchConversation(
      const ShowOptions& options,
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::SwitchConversationCallback callback) override {}
  void DidCloseFor(EmbedderKey key, EmbedderCloseReason reason) override {}
  Host& host() override { return *host_; }
  void Show(ShowOptions options) override { ++show_count_; }
  bool IsAutomaticActivationSuppressed() const override {
    return automatic_activation_suppressed_;
  }
  void Detach(tabs::TabInterface& tab) override {}
  void Attach(tabs::TabHandle tab) override {}
  void UpdatePanelState() override {}
  void AcceptNativeFre() override { ++accept_count_; }

  int accept_count() const { return accept_count_; }
  int show_count() const { return show_count_; }
  void set_automatic_activation_suppressed(bool suppressed) {
    automatic_activation_suppressed_ = suppressed;
  }

  const std::vector<bool>& activation_changes() const {
    return activation_changes_;
  }

  // Lets a test ignore activation reported during setup and assert only on the
  // notifications triggered by the code under test.
  void ClearActivationChanges() { activation_changes_.clear(); }

 private:
  raw_ref<Host> host_;
  std::vector<bool> activation_changes_;
  int accept_count_ = 0;
  int show_count_ = 0;
  bool automatic_activation_suppressed_ = false;
};

// Minimal ui::BaseWindow stub. Only activation is meaningful here; everything
// else is inert.
class FakeBaseWindow : public ui::BaseWindow {
 public:
  void set_active(bool active) { active_ = active; }

  bool IsActive() const override { return active_; }
  bool IsMaximized() const override { return false; }
  bool IsMinimized() const override { return false; }
  bool IsFullscreen() const override { return false; }
  gfx::NativeWindow GetNativeWindow() const override { return {}; }
  gfx::Rect GetRestoredBounds() const override { return gfx::Rect(); }
  ui::mojom::WindowShowState GetRestoredState() const override {
    return ui::mojom::WindowShowState::kNormal;
  }
  gfx::Rect GetBounds() const override { return gfx::Rect(); }
  void Show() override {}
  void Hide() override {}
  bool IsVisible() const override { return true; }
  void ShowInactive() override {}
  void Close() override {}
  void Activate() override { active_ = true; }
  void Deactivate() override { active_ = false; }
  bool CanResize(ui::WindowResizePrecheckResult& result) const override {
    result = ui::WindowResizePrecheckResult::kOk;
    return true;
  }
  void Maximize() override {}
  void Minimize() override {}
  void Restore() override {}
  void SetBounds(const gfx::Rect& bounds) override {}
  void FlashFrame(bool flash) override {}
  ui::ZOrderLevel GetZOrderLevel() const override {
    return ui::ZOrderLevel::kNormal;
  }
  void SetZOrderLevel(ui::ZOrderLevel order) override {}

 private:
  bool active_ = true;
};

// Minimal MicPermissionUi that defers mic and camera prompt callbacks so tests
// can observe GlicSidePanelUi activation while a prompt is in flight.
class DeferredMicPermissionUi : public MicPermissionUi {
 public:
  void ShowMicPermissionDialog(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    pending_dialog_callback_ = std::move(callback);
  }
  bool HasMicOsPermission(ui::WindowAndroid* window_android) override {
    return false;
  }
  void RequestMicOsPermission(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    pending_os_callback_ = std::move(callback);
  }
  void ShowMicDisabledSnackbar(ui::WindowAndroid* window_android) override {}
  void ShowCameraPermissionDialog(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(CameraDialogResult)> callback) override {
    pending_camera_dialog_callback_ = std::move(callback);
  }
  bool HasCameraOsPermission(ui::WindowAndroid* window_android) override {
    return false;
  }
  bool CanRequestCameraOsPermission(
      ui::WindowAndroid* window_android) override {
    return true;
  }
  void RequestCameraOsPermission(
      ui::WindowAndroid* window_android,
      base::OnceCallback<void(bool)> callback) override {
    pending_camera_os_callback_ = std::move(callback);
  }

  base::OnceCallback<void(bool)> TakePendingDialogCallback() {
    return std::move(pending_dialog_callback_);
  }
  base::OnceCallback<void(bool)> TakePendingOsCallback() {
    return std::move(pending_os_callback_);
  }
  base::OnceCallback<void(CameraDialogResult)>
  TakePendingCameraDialogCallback() {
    return std::move(pending_camera_dialog_callback_);
  }
  base::OnceCallback<void(bool)> TakePendingCameraOsCallback() {
    return std::move(pending_camera_os_callback_);
  }

 private:
  base::OnceCallback<void(bool)> pending_dialog_callback_;
  base::OnceCallback<void(bool)> pending_os_callback_;
  base::OnceCallback<void(CameraDialogResult)> pending_camera_dialog_callback_;
  base::OnceCallback<void(bool)> pending_camera_os_callback_;
};

class NoOpFileSelectListener : public content::FileSelectListener {
 public:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {}
  void FileSelectionCanceled() override {}

 private:
  ~NoOpFileSelectListener() override = default;
};

content::MediaStreamRequest MakeAudioRequest() {
  return content::MediaStreamRequest(
      /*render_process_id=*/0, /*render_frame_id=*/0, /*page_request_id=*/0,
      url::Origin::Create(GURL("https://example.com")), /*user_gesture=*/true,
      blink::MEDIA_DEVICE_ACCESS, /*requested_audio_device_ids=*/{},
      /*requested_video_device_ids=*/{},
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE,
      blink::mojom::MediaStreamType::NO_SERVICE, /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
}

}  // namespace

class GlicSidePanelUiAndroidTest : public testing::Test {
 public:
  GlicSidePanelUiAndroidTest()
      : host_(&profile_),
        delegate_(host_),
        instance_metrics_(&profile_metrics_service_, &profile_) {
    ON_CALL(browser_window_, GetWindow())
        .WillByDefault(testing::Return(&window_));
    ON_CALL(mock_tab_, GetProfile()).WillByDefault(testing::Return(&profile_));
    // GlicVoice is off on desktop and automotive form factors. Pin both off so
    // the GlicVoice tests behave the same on desktop and automotive bots.
    base::android::device_info::set_is_desktop_for_testing(false);
    base::android::device_info::set_is_automotive_for_testing(false);
  }
  ~GlicSidePanelUiAndroidTest() override {
    // set_is_desktop_for_testing(true) also pins automotive and XR to false.
    base::android::device_info::reset_is_desktop_for_testing();
    base::android::device_info::reset_is_automotive_for_testing();
    base::android::device_info::reset_is_xr_for_testing();
  }

  TestingProfile* profile() { return &profile_; }

  void SetFreCompleted(bool completed) {
    profile()->GetPrefs()->SetInteger(
        prefs::kGlicCompletedFre,
        static_cast<int>(completed ? prefs::FreStatus::kCompleted
                                   : prefs::FreStatus::kNotStarted));
  }
  FakeHost& host() { return host_; }
  FakeGlicUiEmbedderDelegate& delegate() { return delegate_; }
  GlicInstanceMetrics& instance_metrics() { return instance_metrics_; }
  base::WeakPtr<tabs::TabInterface> tab() {
    return tab_weak_factory_.GetWeakPtr();
  }
  tabs::MockTabInterface& mock_tab() { return mock_tab_; }

 protected:
  // Makes the tab report `browser_window_` as the window it belongs to. Needed
  // by any test that exercises embedder window activation, since
  // GlicSidePanelUi reads activation off the browser window. MockTabInterface
  // reports no browser window by default, which makes the activation paths
  // unreachable.
  void AttachBrowserWindowToTab() {
    ON_CALL(mock_tab_, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&browser_window_));
  }

  std::unique_ptr<content::WebContents> CreateWebContentsWithWindow() {
    if (!window_android_) {
      window_android_ = ui::WindowAndroid::CreateForTesting();
    }
    auto web_contents =
        content::WebContentsTester::CreateTestWebContents(&profile_, nullptr);
    window_android_->get()->AddChild(web_contents->GetNativeView());
    return web_contents;
  }

  FakeBaseWindow& window() { return window_; }
  MockBrowserWindowInterface& browser_window() { return browser_window_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting>
      window_android_;
  TestingProfile profile_;
  metrics::ProfileMetricsService profile_metrics_service_;
  FakeHost host_;
  FakeGlicUiEmbedderDelegate delegate_;
  GlicInstanceMetrics instance_metrics_;
  FakeBaseWindow window_;
  testing::NiceMock<MockBrowserWindowInterface> browser_window_;
  tabs::MockTabInterface mock_tab_;
  base::WeakPtrFactory<tabs::TabInterface> tab_weak_factory_{&mock_tab_};
};

TEST_F(GlicSidePanelUiAndroidTest, CanDragEnter) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDragAndDropFileUpload,
                                 features::kGlicDragAndDropFileUploadAndroid},
                                {});
  SetFreCompleted(true);

  GlicSidePanelUi side_panel_ui(profile(), base::WeakPtr<tabs::TabInterface>(),
                                delegate(), instance_metrics());

  content::DropData drop_data;
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Empty DropData should be rejected.
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  // DropData with files should be accepted.
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  EXPECT_TRUE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  // DropData with file_system_files should be accepted.
  drop_data.filenames.clear();
  drop_data.file_system_files.emplace_back(
      GURL("filesystem:http://example.com/test.txt"), 100, "test.txt");
  EXPECT_TRUE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  // DropData with URL should be rejected (OS file drops only on Android).
  drop_data.file_system_files.clear();
  drop_data.url_infos.emplace_back(GURL("https://example.com"),
                                   std::u16string());
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  // DropData with text should be rejected.
  drop_data.url_infos.clear();
  drop_data.text = u"test text";
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  // DropData with html should be rejected.
  drop_data.text.reset();
  drop_data.html = u"<b>test html</b>";
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicSidePanelUiAndroidTest, CanDragEnter_RejectedBeforeFreCompleted) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures({features::kGlicDragAndDropFileUpload,
                                 features::kGlicDragAndDropFileUploadAndroid},
                                {});

  GlicSidePanelUi side_panel_ui(profile(), base::WeakPtr<tabs::TabInterface>(),
                                delegate(), instance_metrics());

  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  SetFreCompleted(false);
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

  SetFreCompleted(true);
  EXPECT_TRUE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicSidePanelUiAndroidTest, CanDragEnter_FeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicDragAndDropFileUpload);

  GlicSidePanelUi side_panel_ui(profile(), base::WeakPtr<tabs::TabInterface>(),
                                delegate(), instance_metrics());

  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Should be rejected because kGlicDragAndDropFileUpload is disabled.
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));
}

TEST_F(GlicSidePanelUiAndroidTest, CanDragEnter_AndroidKillSwitchDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kGlicDragAndDropFileUpload},
      /*disabled_features=*/{features::kGlicDragAndDropFileUploadAndroid});

  GlicSidePanelUi side_panel_ui(profile(), base::WeakPtr<tabs::TabInterface>(),
                                delegate(), instance_metrics());

  content::DropData drop_data;
  drop_data.filenames.emplace_back(
      base::FilePath(FILE_PATH_LITERAL("test.txt")),
      base::FilePath(FILE_PATH_LITERAL("test.txt")));
  blink::DragOperationsMask ops = blink::kDragOperationCopy;

  // Should be rejected because kGlicDragAndDropFileUploadAndroid is disabled.
  EXPECT_FALSE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));
}

// A Chrome web drag (one carrying a `drag_id`) is accepted only while
// kGlicWebDragAndDropFileUpload is enabled; OS file drags are unaffected.
TEST_F(GlicSidePanelUiAndroidTest, CanDragEnter_WebDrag) {
  SetFreCompleted(true);
  for (bool web_drag_enabled : {true, false}) {
    SCOPED_TRACE(web_drag_enabled);
    base::test::ScopedFeatureList feature_list;
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kGlicDragAndDropFileUpload,
        features::kGlicDragAndDropFileUploadAndroid};
    std::vector<base::test::FeatureRef> disabled_features;
    (web_drag_enabled ? enabled_features : disabled_features)
        .push_back(features::kGlicWebDragAndDropFileUpload);
    feature_list.InitWithFeatures(enabled_features, disabled_features);

    GlicSidePanelUi side_panel_ui(profile(),
                                  base::WeakPtr<tabs::TabInterface>(),
                                  delegate(), instance_metrics());

    content::DropData drop_data;
    drop_data.filenames.emplace_back(
        base::FilePath(FILE_PATH_LITERAL("image.png")),
        base::FilePath(FILE_PATH_LITERAL("image.png")));
    blink::DragOperationsMask ops = blink::kDragOperationCopy;

    // An OS file drag is accepted regardless of the web drag flag.
    EXPECT_TRUE(side_panel_ui.CanDragEnter(nullptr, drop_data, ops));

    // The same payload tagged as a Chrome web drag follows the web drag flag.
    drop_data.drag_id = base::UnguessableToken::Create();
    EXPECT_EQ(side_panel_ui.CanDragEnter(nullptr, drop_data, ops),
              web_drag_enabled);
  }
}

// Losing window focus with no permission prompt in flight is a genuine
// backgrounding and must reach the delegate.
TEST_F(GlicSidePanelUiAndroidTest,
       WindowDeactivatedWithoutPermissionRequestNotifiesDelegate) {
  AttachBrowserWindowToTab();
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  delegate().ClearActivationChanges();

  side_panel_ui.OnBrowserDeactivated(&browser_window());

  EXPECT_THAT(delegate().activation_changes(), testing::ElementsAre(false));
}

TEST_F(GlicSidePanelUiAndroidTest, WindowActivatedNotifiesDelegate) {
  AttachBrowserWindowToTab();
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  delegate().ClearActivationChanges();

  side_panel_ui.OnBrowserDeactivated(&browser_window());
  side_panel_ui.OnBrowserActivated(&browser_window());

  EXPECT_THAT(delegate().activation_changes(),
              testing::ElementsAre(false, true));
}

// Leaving Chrome (e.g. for an incoming call) must ask the web client to stop
// listening, since voice input is foreground only.
TEST_F(GlicSidePanelUiAndroidTest, WindowDeactivatedStopsMicrophone) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  AttachBrowserWindowToTab();
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());

  side_panel_ui.OnBrowserDeactivated(&browser_window());

  EXPECT_EQ(1, host().stop_microphone_count());
}

// A permission prompt takes focus away from the browser window, so the panel
// must not be reported as deactivated while one is showing.
TEST_F(GlicSidePanelUiAndroidTest,
       WindowDeactivatedDuringPermissionRequestIsSuppressed) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  AttachBrowserWindowToTab();
  DeferredMicPermissionUi mic_permission_ui;
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  side_panel_ui.GetMediaPermissionHelperForTesting()
      ->SetMicPermissionUiForTesting(&mic_permission_ui);
  delegate().ClearActivationChanges();

  auto web_contents = CreateWebContentsWithWindow();
  side_panel_ui.RequestMediaAccessPermission(
      web_contents.get(), MakeAudioRequest(), base::DoNothing());
  side_panel_ui.OnBrowserDeactivated(&browser_window());

  EXPECT_TRUE(delegate().activation_changes().empty());
  // The prompt is how the user turns the microphone on, so it must not stop it.
  EXPECT_EQ(0, host().stop_microphone_count());
}

// Deactivation suppressed by the prompt must be delivered once the user
// dismisses Chrome's dialog, if the window really did stay inactive.
TEST_F(GlicSidePanelUiAndroidTest,
       SuppressedDeactivationDeliveredAfterDialogDismissed) {
  AttachBrowserWindowToTab();
  DeferredMicPermissionUi mic_permission_ui;
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  side_panel_ui.GetMediaPermissionHelperForTesting()
      ->SetMicPermissionUiForTesting(&mic_permission_ui);
  delegate().ClearActivationChanges();

  auto web_contents = CreateWebContentsWithWindow();
  side_panel_ui.RequestMediaAccessPermission(
      web_contents.get(), MakeAudioRequest(), base::DoNothing());
  side_panel_ui.OnBrowserDeactivated(&browser_window());
  ASSERT_TRUE(delegate().activation_changes().empty());

  window().set_active(false);
  mic_permission_ui.TakePendingDialogCallback().Run(/*allowed=*/false);

  EXPECT_FALSE(side_panel_ui.GetMediaPermissionHelperForTesting()
                   ->IsShowingPermissionPrompt());
  EXPECT_THAT(delegate().activation_changes(), testing::ElementsAre(false));
}

// Same catch-up, but on the path where the OS prompt ran and the window never
// came back to the foreground.
TEST_F(GlicSidePanelUiAndroidTest,
       SuppressedDeactivationDeliveredAfterSystemPromptCompletes) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  AttachBrowserWindowToTab();
  DeferredMicPermissionUi mic_permission_ui;
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  side_panel_ui.GetMediaPermissionHelperForTesting()
      ->SetMicPermissionUiForTesting(&mic_permission_ui);
  delegate().ClearActivationChanges();

  auto web_contents = CreateWebContentsWithWindow();
  side_panel_ui.RequestMediaAccessPermission(
      web_contents.get(), MakeAudioRequest(), base::DoNothing());
  mic_permission_ui.TakePendingDialogCallback().Run(/*allowed=*/true);
  side_panel_ui.OnBrowserDeactivated(&browser_window());
  ASSERT_TRUE(delegate().activation_changes().empty());

  window().set_active(false);
  mic_permission_ui.TakePendingOsCallback().Run(/*granted=*/false);

  EXPECT_FALSE(side_panel_ui.GetMediaPermissionHelperForTesting()
                   ->IsShowingPermissionPrompt());
  EXPECT_THAT(delegate().activation_changes(), testing::ElementsAre(false));
  // Activation can lag the end of the OS prompt, so the catch-up sync does not
  // stop the microphone (even if the user granted it). Page visibility covers a
  // real backgrounding.
  EXPECT_EQ(0, host().stop_microphone_count());
}

// Handing off from Chrome's camera dialog to Android's camera OS prompt keeps
// window deactivation suppressed until the OS prompt finishes.
TEST_F(GlicSidePanelUiAndroidTest,
       CameraPromptHandoffKeepsDeactivationSuppressedUntilOsPromptCompletes) {
  base::test::ScopedFeatureList feature_list{features::kGlicCameraSetting};
  AttachBrowserWindowToTab();
  DeferredMicPermissionUi mic_permission_ui;
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  side_panel_ui.GetMediaPermissionHelperForTesting()
      ->SetMicPermissionUiForTesting(&mic_permission_ui);
  delegate().ClearActivationChanges();

  auto web_contents = CreateWebContentsWithWindow();
  content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  blink::mojom::FileChooserParams params;
  params.use_media_capture = true;
  params.accept_types = {u"image/*"};
  side_panel_ui.RunFileChooser(web_contents->GetPrimaryMainFrame(),
                               base::MakeRefCounted<NoOpFileSelectListener>(),
                               params);
  side_panel_ui.OnBrowserDeactivated(&browser_window());
  window().set_active(false);
  ASSERT_TRUE(delegate().activation_changes().empty());

  // Allowing Chrome's dialog starts the Android OS prompt before the dialog
  // finishes, so SyncEmbedderWindowActivation() must still suppress
  // deactivation during the handoff.
  mic_permission_ui.TakePendingCameraDialogCallback().Run(
      CameraDialogResult::kAllowed);
  EXPECT_TRUE(side_panel_ui.GetMediaPermissionHelperForTesting()
                  ->IsShowingPermissionPrompt());
  EXPECT_TRUE(delegate().activation_changes().empty());

  mic_permission_ui.TakePendingCameraOsCallback().Run(/*granted=*/false);
  EXPECT_FALSE(side_panel_ui.GetMediaPermissionHelperForTesting()
                   ->IsShowingPermissionPrompt());
  EXPECT_THAT(delegate().activation_changes(), testing::ElementsAre(false));
}

// If the window is active again once the prompt is gone, the suppressed
// deactivation was spurious and must not be replayed.
TEST_F(GlicSidePanelUiAndroidTest,
       NoDeactivationWhenWindowRegainsFocusAfterPrompt) {
  AttachBrowserWindowToTab();
  DeferredMicPermissionUi mic_permission_ui;
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  side_panel_ui.GetMediaPermissionHelperForTesting()
      ->SetMicPermissionUiForTesting(&mic_permission_ui);
  delegate().ClearActivationChanges();

  auto web_contents = CreateWebContentsWithWindow();
  side_panel_ui.RequestMediaAccessPermission(
      web_contents.get(), MakeAudioRequest(), base::DoNothing());
  side_panel_ui.OnBrowserDeactivated(&browser_window());
  ASSERT_TRUE(delegate().activation_changes().empty());

  window().set_active(true);
  mic_permission_ui.TakePendingDialogCallback().Run(/*allowed=*/false);

  EXPECT_FALSE(side_panel_ui.GetMediaPermissionHelperForTesting()
                   ->IsShowingPermissionPrompt());
  EXPECT_TRUE(delegate().activation_changes().empty());
}

// Another window losing focus says nothing about the window hosting the panel.
TEST_F(GlicSidePanelUiAndroidTest,
       DeactivationOfUnrelatedBrowserWindowIgnored) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  AttachBrowserWindowToTab();
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());
  delegate().ClearActivationChanges();

  testing::NiceMock<MockBrowserWindowInterface> other_browser_window;
  side_panel_ui.OnBrowserDeactivated(&other_browser_window);

  EXPECT_TRUE(delegate().activation_changes().empty());
  EXPECT_EQ(0, host().stop_microphone_count());
}

// Every way the sheet stops being fully shown (closed, peeked, or hidden by a
// tab switch) must stop the microphone.
TEST_F(GlicSidePanelUiAndroidTest, PanelHiddenStopsMicrophone) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  for (auto state : {GlicSidePanelCoordinator::State::kClosed,
                     GlicSidePanelCoordinator::State::kPeek,
                     GlicSidePanelCoordinator::State::kBackgrounded}) {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    int count_before = host().stop_microphone_count();

    side_panel_ui.SidePanelStateChanged(state);

    EXPECT_EQ(count_before + 1, host().stop_microphone_count())
        << "state=" << static_cast<int>(state);
  }
}

TEST_F(GlicSidePanelUiAndroidTest, PanelShownDoesNotStopMicrophone) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                instance_metrics());

  side_panel_ui.SidePanelStateChanged(GlicSidePanelCoordinator::State::kShown);

  EXPECT_EQ(0, host().stop_microphone_count());
}

// With GlicVoice disabled, neither leaving Chrome nor hiding the sheet asks the
// web client to stop the microphone.
TEST_F(GlicSidePanelUiAndroidTest, GlicVoiceDisabledDoesNotStopMicrophone) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGlicVoice);
  AttachBrowserWindowToTab();
  {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    side_panel_ui.OnBrowserDeactivated(&browser_window());
    EXPECT_THAT(delegate().activation_changes(), testing::Contains(false));
  }
  for (auto state : {GlicSidePanelCoordinator::State::kClosed,
                     GlicSidePanelCoordinator::State::kPeek,
                     GlicSidePanelCoordinator::State::kBackgrounded}) {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    side_panel_ui.SidePanelStateChanged(state);
  }

  EXPECT_EQ(0, host().stop_microphone_count());
}

// GlicVoice stays off on desktop form factors even with kGlicVoice enabled, so
// neither leaving Chrome nor hiding the sheet stops the microphone.
TEST_F(GlicSidePanelUiAndroidTest, DesktopFormFactorKeepsGlicVoiceOff) {
  base::test::ScopedFeatureList feature_list{features::kGlicVoice};
  base::android::device_info::set_is_desktop_for_testing(true);
  AttachBrowserWindowToTab();
  {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    side_panel_ui.OnBrowserDeactivated(&browser_window());
  }
  for (auto state : {GlicSidePanelCoordinator::State::kClosed,
                     GlicSidePanelCoordinator::State::kPeek,
                     GlicSidePanelCoordinator::State::kBackgrounded}) {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    side_panel_ui.SidePanelStateChanged(state);
  }

  EXPECT_EQ(0, host().stop_microphone_count());
}

TEST_F(GlicSidePanelUiAndroidTest,
       ForwardsNativeLoadingStateToSidePanelCoordinator) {
  FakeGlicSidePanelCoordinator coordinator(&mock_tab());
  host().set_showing_native_loading(true);

  {
    GlicSidePanelUi side_panel_ui(profile(), tab(), delegate(),
                                  instance_metrics());
    EXPECT_TRUE(coordinator.is_loading());

    side_panel_ui.NativeLoadingStateChanged(false);
    EXPECT_FALSE(coordinator.is_loading());

    host().set_showing_native_loading(true);
    side_panel_ui.ContentsCreated();
    EXPECT_TRUE(coordinator.is_loading());
  }

  // Destroying `GlicSidePanelUi` clears loading state on the coordinator.
  EXPECT_FALSE(coordinator.is_loading());

  // Transitioning from active to inactive side panel UI clears loading state
  // and detaches `WebContents` on the shared `GlicCoBrowseViews`.
  auto active_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  ASSERT_TRUE(coordinator.is_loading());
  auto inactive_ui =
      GlicInactiveSidePanelUi::CreateForVisibleTab(tab(), delegate());
  active_ui.reset();
  EXPECT_FALSE(coordinator.is_loading());
  EXPECT_EQ(nullptr, coordinator.last_web_contents());
}

TEST_F(GlicSidePanelUiAndroidTest, RoutesNativeFreAccept) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());

  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());

  ASSERT_TRUE(coordinator.GetCoBrowseViews());
  coordinator.GetCoBrowseViews()->OnNativeFreAccepted();
  EXPECT_EQ(delegate().accept_count(), 1);

  side_panel_ui.reset();
  if (coordinator.GetCoBrowseViews()) {
    coordinator.GetCoBrowseViews()->OnNativeFreAccepted();
  }
  EXPECT_EQ(delegate().accept_count(), 1);
}

// <webview> mode: the WebContents delegate is `GlicSidePanelUi` itself.
TEST_F(GlicSidePanelUiAndroidTest,
       ForwardsCloseSignalInterceptStatusToCoBrowseViews_Webview) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());
  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  GlicCoBrowseViews* views = coordinator.GetCoBrowseViews();
  ASSERT_TRUE(views);

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  side_panel_ui->ActiveWebContentsChanged(web_contents.get());
  ASSERT_TRUE(web_contents->GetDelegate());
  EXPECT_EQ(views->close_signal_intercept_status_change_count_for_testing(), 0);

  web_contents->GetDelegate()->DidChangeCloseSignalInterceptStatus();
  EXPECT_EQ(views->close_signal_intercept_status_change_count_for_testing(), 1);

  // Destroy the WebContents before its delegate.
  web_contents.reset();
}

// NoWebview mode: `PrivilegedWebContents` owns the WebContents delegate and
// forwards to `GlicSidePanelUi` as its embedder delegate.
TEST_F(GlicSidePanelUiAndroidTest,
       ForwardsCloseSignalInterceptStatusToCoBrowseViews_NoWebview) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());
  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  GlicCoBrowseViews* views = coordinator.GetCoBrowseViews();
  ASSERT_TRUE(views);

  const url::Origin origin =
      url::Origin::Create(GURL("https://pwc-test.example.com"));
  std::unique_ptr<pwc::PrivilegedWebContents> privileged_web_contents =
      pwc::PrivilegedWebContents::Create(
          pwc::PrivilegedComponent::kGlic, profile(),
          std::make_unique<pwc::FixedPwcPolicyDelegate>(
              std::vector<url::Origin>{origin},
              std::vector<url::Origin>{origin}));
  side_panel_ui->ActiveWebContentsChanged(
      privileged_web_contents->web_contents());
  ASSERT_EQ(privileged_web_contents->embedder_delegate(), side_panel_ui.get());
  EXPECT_EQ(views->close_signal_intercept_status_change_count_for_testing(), 0);

  privileged_web_contents->web_contents()
      ->GetDelegate()
      ->DidChangeCloseSignalInterceptStatus();
  EXPECT_EQ(views->close_signal_intercept_status_change_count_for_testing(), 1);

  // Destroy the PrivilegedWebContents before its embedder delegate.
  privileged_web_contents.reset();
}

TEST_F(GlicSidePanelUiAndroidTest,
       CoBrowseViewsPreservedAcrossActiveInactiveTransitions) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());

  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  GlicCoBrowseViews* initial_views = coordinator.GetCoBrowseViews();
  ASSERT_TRUE(initial_views);

  // Transition to inactive embedder:
  auto inactive_ui = side_panel_ui->CreateInactiveEmbedder();
  EXPECT_EQ(coordinator.GetCoBrowseViews(), initial_views);

  // Destroy active embedder; the coordinator keeps the views alive and the
  // inactive embedder's close callback remains bound.
  side_panel_ui.reset();
  EXPECT_EQ(coordinator.GetCoBrowseViews(), initial_views);

  // Requesting close from the view routes to inactive embedder's Close().
  initial_views->RequestCloseForTesting();
  EXPECT_EQ(coordinator.state(), GlicSidePanelCoordinator::State::kClosed);
}

TEST_F(GlicSidePanelUiAndroidTest, NativeFreLatchSurvivesActiveInactiveReshow) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());

  SetFreCompleted(false);

  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  ASSERT_TRUE(coordinator.GetCoBrowseViews());

  auto show_options = ShowOptions::ForSidePanel(*tab());
  show_options.fre_override = mojom::FreOverride::kNativeFre;
  side_panel_ui->Show(show_options);

  EXPECT_TRUE(coordinator.GetCoBrowseViews()->IsShowingNativeFreForTesting());

  // Transition via CreateInactiveEmbedder(), destroy the first
  // GlicSidePanelUi, construct a new GlicSidePanelUi, and call Show with
  // kUnspecified fre_override.
  auto inactive_ui = side_panel_ui->CreateInactiveEmbedder();
  side_panel_ui.reset();

  auto new_side_panel_ui = std::make_unique<GlicSidePanelUi>(
      profile(), tab(), delegate(), instance_metrics());
  inactive_ui.reset();

  new_side_panel_ui->Show(ShowOptions::ForSidePanel(*tab()));
  EXPECT_TRUE(coordinator.GetCoBrowseViews()->IsShowingNativeFreForTesting());

  // Completing FRE and showing again clears the native FRE latch.
  SetFreCompleted(true);
  new_side_panel_ui->Show(ShowOptions::ForSidePanel(*tab()));
  EXPECT_FALSE(coordinator.GetCoBrowseViews()->IsShowingNativeFreForTesting());

  // Consenting cleared the latch rather than only masking it.
  SetFreCompleted(false);
  EXPECT_FALSE(coordinator.GetCoBrowseViews()->IsShowingNativeFreForTesting());
}

TEST_F(GlicSidePanelUiAndroidTest,
       InactiveSidePanelRespectsAutomaticActivationSuppression) {
  AttachBrowserWindowToTab();
  FakeGlicSidePanelCoordinator coordinator(tab().get());

  auto inactive_ui =
      GlicInactiveSidePanelUi::CreateForBackgroundTab(tab(), delegate());

  delegate().set_automatic_activation_suppressed(true);
  coordinator.NotifyStateChanged(GlicSidePanelCoordinator::State::kShown);
  EXPECT_EQ(delegate().show_count(), 0);

  delegate().set_automatic_activation_suppressed(false);
  coordinator.NotifyStateChanged(GlicSidePanelCoordinator::State::kShown);
  EXPECT_EQ(delegate().show_count(), 1);
}

class GlicSidePanelUiAndroidConsentTest : public GlicSidePanelUiAndroidTest {
 public:
  void SetUp() override {
    GlicSidePanelUiAndroidTest::SetUp();
    ASSERT_TRUE(profile_manager_.SetUp());

    TestingProfile::TestingFactories factories =
        IdentityTestEnvironmentProfileAdaptor::
            GetIdentityTestEnvironmentFactories();
    factories.push_back(
        {GlicKeyedServiceFactory::GetInstance(),
         base::BindRepeating(
             [](ProfileManager* pm, GlicProfileManager* gpm,
                content::BrowserContext* context)
                 -> std::unique_ptr<KeyedService> {
               Profile* p = Profile::FromBrowserContext(context);
               return std::make_unique<GlicKeyedService>(
                   p, IdentityManagerFactory::GetForProfile(p), pm, gpm,
                   /*contextual_cueing_service=*/nullptr,
                   /*actor_keyed_service=*/nullptr);
             },
             profile_manager_.profile_manager(), &glic_profile_manager_)});

    keyed_profile_ =
        profile_manager_.CreateTestingProfile("user", std::move(factories));
    identity_adaptor_ =
        std::make_unique<IdentityTestEnvironmentProfileAdaptor>(keyed_profile_);
    ASSERT_TRUE(GlicKeyedServiceFactory::GetGlicKeyedService(keyed_profile_,
                                                             /*create=*/true));

    keyed_host_ = std::make_unique<FakeHost>(keyed_profile_);
    keyed_delegate_ =
        std::make_unique<FakeGlicUiEmbedderDelegate>(*keyed_host_);
    keyed_metrics_ = std::make_unique<GlicInstanceMetrics>(
        &keyed_profile_metrics_service_, keyed_profile_);

    ON_CALL(keyed_tab_, GetProfile())
        .WillByDefault(testing::Return(keyed_profile_));
    ON_CALL(keyed_tab_, GetBrowserWindowInterface())
        .WillByDefault(testing::Return(&browser_window()));
  }

  void TearDown() override {
    keyed_metrics_.reset();
    keyed_delegate_.reset();
    keyed_host_.reset();
    identity_adaptor_.reset();
    keyed_profile_ = nullptr;
    GlicSidePanelUiAndroidTest::TearDown();
  }

  TestingProfile* keyed_profile() { return keyed_profile_; }
  GlicEnabling& enabling() {
    return GlicKeyedService::Get(keyed_profile_)->enabling();
  }
  FakeHost& keyed_host() { return *keyed_host_; }
  FakeGlicUiEmbedderDelegate& keyed_delegate() { return *keyed_delegate_; }
  GlicInstanceMetrics& keyed_metrics() { return *keyed_metrics_; }
  tabs::MockTabInterface& keyed_tab() { return keyed_tab_; }
  base::WeakPtr<tabs::TabInterface> keyed_tab_weak_ptr() {
    return keyed_tab_weak_factory_.GetWeakPtr();
  }

 private:
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement_;
  GlicProfileManager glic_profile_manager_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> keyed_profile_ = nullptr;
  std::unique_ptr<IdentityTestEnvironmentProfileAdaptor> identity_adaptor_;
  metrics::ProfileMetricsService keyed_profile_metrics_service_;
  std::unique_ptr<FakeHost> keyed_host_;
  std::unique_ptr<FakeGlicUiEmbedderDelegate> keyed_delegate_;
  std::unique_ptr<GlicInstanceMetrics> keyed_metrics_;
  tabs::MockTabInterface keyed_tab_;
  base::WeakPtrFactory<tabs::TabInterface> keyed_tab_weak_factory_{&keyed_tab_};
};

TEST_F(GlicSidePanelUiAndroidConsentTest,
       ConsentInAnotherWindowClearsNativeFreAndRevealsLoadingPlaceholder) {
  keyed_host().set_showing_native_loading(true);
  FakeGlicSidePanelCoordinator coordinator(&keyed_tab());
  enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);

  auto side_panel_ui = std::make_unique<GlicSidePanelUi>(
      keyed_profile(), keyed_tab_weak_ptr(), keyed_delegate(), keyed_metrics());
  GlicCoBrowseViews* views = coordinator.GetCoBrowseViews();
  ASSERT_TRUE(views);

  auto show_options = ShowOptions::ForSidePanel(keyed_tab());
  show_options.fre_override = mojom::FreOverride::kNativeFre;
  side_panel_ui->Show(show_options);

  EXPECT_TRUE(views->IsShowingNativeFreForTesting());
  EXPECT_FALSE(views->ShouldShowLoadingPlaceholderForTesting());

  // Completing FRE on the profile (e.g. from another window) immediately clears
  // the native FRE latch and reveals the loading placeholder without a re-show.
  enabling().SetCompletedFre(prefs::FreStatus::kCompleted);

  EXPECT_FALSE(views->IsShowingNativeFreForTesting());
  EXPECT_TRUE(views->ShouldShowLoadingPlaceholderForTesting());

  // Reverting the pref confirms the latch was cleared rather than masked.
  enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  EXPECT_FALSE(views->IsShowingNativeFreForTesting());
}

}  // namespace glic
