// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_untrusted_page_handler.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_paths.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/function_ref.h"
#include "base/i18n/language_tag.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/test_future.h"
#include "base/test/values_test_util.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "chrome/browser/feedback/public/feedback_source.h"
#include "chrome/browser/pdf/pdf_extension_test_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/readaloud/read_aloud_service.h"
#include "chrome/browser/readaloud/read_aloud_service_factory.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_immersive_web_view.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/tabs/public/tab_features.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/api/toast_id.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/translate/translate_bubble_controller.h"
#include "chrome/browser/ui/webui/feedback/feedback_dialog.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/read_anything/read_anything.mojom-shared.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/test/base/chrome_test_path_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/user_education/mock_browser_user_education_interface.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/language_detection/core/constants.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/content/browser/content_translate_driver.h"
#include "components/translate/content/browser/translate_waiter.h"
#include "components/translate/content/common/translate.mojom.h"
#include "components/translate/core/browser/language_state.h"
#include "components/translate/core/browser/translate_download_manager.h"
#include "components/translate/core/browser/translate_manager.h"
#include "components/translate/core/browser/translate_script.h"
#include "components/translate/core/common/language_detection_details.h"
#include "components/translate/core/common/translate_errors.h"
#include "components/translate/core/common/translate_features.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/result_codes.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/base/filename_util.h"
#include "net/dns/mock_host_resolver.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/clipboard_sequence_number_token.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/speech/extension_api/tts_engine_extension_api.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/chrome_os_extension_wrapper.h"
#include "extensions/browser/extension_host_test_helper.h"
#include "extensions/browser/process_manager.h"
using ash::language_packs::GetPackStateCallback;
using ash::language_packs::OnInstallCompleteCallback;
using ash::language_packs::PackResult;
using read_anything::mojom::InstallationState;
#endif  // BUILDFLAG(IS_CHROMEOS)

using read_anything::mojom::ReadabilityDistillationReason;
using read_anything::mojom::ReadAnythingOpenTrigger;

namespace {

using testing::_;

constexpr std::string_view kLinkClickHistogram =
    "Accessibility.ReadAnything.RendererRequestForLinkClick.Result";

std::string GetHtmlId(const ui::AXNodeData& node) {
  return node.GetStringAttribute(ax::mojom::StringAttribute::kHtmlId);
}

std::string GetLinkRoleKey(const ui::AXNodeData& node) {
  return node.role == ax::mojom::Role::kLink ? "link" : "";
}

class MockPage : public read_anything::mojom::UntrustedPage {
 public:
  MockPage() = default;
  ~MockPage() override = default;

  mojo::PendingRemote<read_anything::mojom::UntrustedPage> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD3(AccessibilityEventReceived,
               void(const ui::AXTreeID& tree_id,
                    const std::vector<ui::AXTreeUpdate>& updates,
                    const std::vector<ui::AXEvent>& events));
  MOCK_METHOD(void,
              OnSettingsRestoredFromPrefs,
              (read_anything::mojom::LineSpacing line_spacing,
               read_anything::mojom::LetterSpacing letter_spacing,
               const std::string& font,
               double font_size,
               bool links_enabled,
               bool images_enabled,
               read_anything::mojom::Colors color,
               double speech_rate,
               base::DictValue voices,
               base::ListValue languages_enabled_in_pref,
               read_anything::mojom::HighlightGranularity granularity,
               read_anything::mojom::LineFocus last_non_disabled_line_focus,
               bool line_focus_enabled));
  MOCK_METHOD(void,
              OnImageDataDownloaded,
              (const ui::AXTreeID&, int, const SkBitmap&));
  MOCK_METHOD3(OnActiveAXTreeIDChanged,
               void(const ui::AXTreeID& tree_id,
                    ukm::SourceId ukm_source_id,
                    bool is_pdf));
  MOCK_METHOD(void, OnAXTreeDestroyed, (const ui::AXTreeID&));
  MOCK_METHOD(void, SetLanguageCode, (const std::string&));
  MOCK_METHOD(void, SetDefaultLanguageCode, (const std::string&));
  MOCK_METHOD(void, ScreenAIServiceReady, ());
  MOCK_METHOD(void,
              OnReadingModeHidden,
              (bool tab_active,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner));
  MOCK_METHOD(void, OnTabWillDetach, ());
  MOCK_METHOD(void, OnTabMuteStateChange, (bool muted));
  MOCK_METHOD(void,
              OnGetVoicePackInfo,
              (read_anything::mojom::VoicePackInfoPtr voice_pack_info));
  MOCK_METHOD(void, OnPinStatusReceived, (bool pin_state), (override));

#if BUILDFLAG(IS_CHROMEOS)
  MOCK_METHOD(void, OnDeviceLocked, ());
#else
  MOCK_METHOD(void, OnTtsEngineInstalled, ());
#endif
  MOCK_METHOD(void,
              UpdateContent,
              (const std::string& title, const std::string& content));
  MOCK_METHOD(void,
              OnReadabilityDistillationStateChanged,
              (read_anything::mojom::ReadAnythingDistillationState state),
              (override));
  MOCK_METHOD(void,
              OnMainFrameSameDocumentNavigation,
              (const GURL& url),
              (override));
  MOCK_METHOD(void,
              OnReadingModeShown,
              (read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner));
  MOCK_METHOD(void,
              OnPresentationTransitioned,
              (read_anything::mojom::ReadAnythingOpenTrigger open_trigger,
               read_anything::mojom::ReadAnythingWebUiOwner web_ui_owner),
              (override));
  MOCK_METHOD(void,
              OnTranslationStateChanged,
              (bool is_translated),
              (override));
  MOCK_METHOD(void, OnTranslationFailed, (), (override));

  mojo::Receiver<read_anything::mojom::UntrustedPage> receiver_{this};
};

#if BUILDFLAG(IS_CHROMEOS)
class MockChromeOsExtensionWrapper : public ChromeOsExtensionWrapper {
 public:
  MockChromeOsExtensionWrapper() = default;
  ~MockChromeOsExtensionWrapper() override = default;

  MOCK_METHOD(void, ActivateSpeechEngine, (Profile * profile));
  MOCK_METHOD(void, ReleaseSpeechEngine, (Profile * profile));
  MOCK_METHOD(void,
              RequestLanguageInfo,
              (const std::string& language, GetPackStateCallback callback));
  MOCK_METHOD(void,
              RequestLanguageInstall,
              (const std::string& language,
               OnInstallCompleteCallback callback));
};
#endif

class TestReadAnythingUntrustedPageHandler
    : public ReadAnythingUntrustedPageHandler {
 public:
#if BUILDFLAG(IS_CHROMEOS)
  explicit TestReadAnythingUntrustedPageHandler(
      mojo::PendingRemote<read_anything::mojom::UntrustedPage> page,
      mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandler>
          receiver,
      content::WebUI* test_web_ui,
      std::unique_ptr<ChromeOsExtensionWrapper> extension_wrapper)
      : ReadAnythingUntrustedPageHandler(std::move(page),
                                         std::move(receiver),
                                         test_web_ui,
                                         /*use_screen_ai_service=*/false,
                                         std::move(extension_wrapper)) {}
#else
  explicit TestReadAnythingUntrustedPageHandler(
      mojo::PendingRemote<read_anything::mojom::UntrustedPage> page,
      mojo::PendingReceiver<read_anything::mojom::UntrustedPageHandler>
          receiver,
      content::WebUI* test_web_ui)
      : ReadAnythingUntrustedPageHandler(std::move(page),
                                         std::move(receiver),
                                         test_web_ui,
                                         /*use_screen_ai_service=*/false) {}
#endif
  using ReadAnythingUntrustedPageHandler::OnImageDataDownloaded;
#if BUILDFLAG(ENABLE_PDF)
  using ReadAnythingUntrustedPageHandler::OnPdfImageDataReceived;
#endif  // BUILDFLAG(ENABLE_PDF)
};

class FakeTtsEngineDelegate : public content::TtsEngineDelegate {
 public:
  void Speak(content::TtsUtterance* utterance,
             const content::VoiceData& voice) override {}
  void LoadBuiltInTtsEngine(content::BrowserContext* browser_context) override {
  }
  bool IsBuiltInTtsEngineInitialized(
      content::BrowserContext* browser_context) override {
    return true;
  }
  void GetVoices(content::BrowserContext* browser_context,
                 const GURL& source_url,
                 std::vector<content::VoiceData>* out_voices) override {}
  void Stop(content::TtsUtterance* utterance) override {}
  void Pause(content::TtsUtterance* utterance) override {}
  void Resume(content::TtsUtterance* utterance) override {}

  void LanguageStatusRequest(content::BrowserContext* browser_context,
                             const std::string& lang,
                             const std::string& client_id,
                             int source) override {
    last_requested_status_ = lang;
  }
  void UninstallLanguageRequest(content::BrowserContext* browser_context,
                                const std::string& lang,
                                const std::string& client_id,
                                int source,
                                bool uninstall_immediately) override {
    last_requested_uninstall_ = lang;
  }
  void InstallLanguageRequest(content::BrowserContext* browser_context,
                              const std::string& lang,
                              const std::string& client_id,
                              int source) override {
    last_requested_install_ = lang;
  }

  std::string last_requested_status() { return last_requested_status_; }
  std::string last_requested_install() { return last_requested_install_; }
  std::string last_requested_uninstall() { return last_requested_uninstall_; }

 private:
  std::string last_requested_status_ = "";
  std::string last_requested_install_ = "";
  std::string last_requested_uninstall_ = "";
};

}  // namespace

// TODO: b/40927698 - Add more tests.
class ReadAnythingUntrustedPageHandlerTest : public InProcessBrowserTest {
 public:
  ReadAnythingUntrustedPageHandlerTest() {
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kReadAnythingImprovedUi,
        features::kPdfAccessibilityHeuristicEnhancements};
    std::vector<base::test::FeatureRef> disabled_features;
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
    // `TestReadAnythingUntrustedPageHandler` disables ScreenAI service, which
    // disables using ReadAnythingWithScreen2x and PdfOcr.
  }

  explicit ReadAnythingUntrustedPageHandlerTest(
      std::vector<base::test::FeatureRef> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features = {}) {
    scoped_feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->ClearPref(
        prefs::kAccessibilityReadAnythingLastOpenedPresentationState);
    host_resolver()->AddRule("*", "127.0.0.1");

    // Wait for both load stop and language determination so that an in-flight
    // RegisterPage IPC from the initial about:blank navigation does not arrive
    // mid-test and overwrite language or translation state set by the test.
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL(url::kAboutBlankURL),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_NO_WAIT);
    content::WebContents* contents = GetReadAnythingWebContents();
    translate::TranslateWaiter translate_waiter(
        GetChromeTranslateClient()->translate_driver(),
        translate::TranslateWaiter::WaitEvent::kLanguageDetermined);
    ASSERT_TRUE(content::WaitForLoadStop(contents));
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(contents);
    translate_waiter.Wait();

    web_contents_ = content::WebContents::Create(
        content::WebContents::CreateParams(browser()->GetProfile()));
    test_web_ui_ = std::make_unique<content::TestWebUI>();
    test_web_ui_->set_web_contents(web_contents_.get());

    // Normally GetOrCreateWebUIWrapper() creates the WebUI, sets the WebUI
    // owner, and attaches the glue, but this test skips that step.
    auto* controller =
        ReadAnythingController::From(browser()->GetActiveTabInterface());
    ReadAnythingControllerGlue::CreateForWebContents(web_contents_.get(),
                                                     controller);
    controller->set_web_ui_owner(
        ReadAnythingController::WebUiOwner::kController);
  }

  void TearDownOnMainThread() override {
#if BUILDFLAG(IS_CHROMEOS)
    extension_wrapper_ptr_ = nullptr;
#endif
    handler_remote_.reset();
    handler_.reset();
    test_web_ui_.reset();
    web_contents_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

  std::unique_ptr<TestReadAnythingUntrustedPageHandler> CreateHandler() {
    handler_remote_.reset();
#if BUILDFLAG(IS_CHROMEOS)
    std::unique_ptr<ChromeOsExtensionWrapper> extension_wrapper_mock =
        std::make_unique<testing::NiceMock<MockChromeOsExtensionWrapper>>();
    extension_wrapper_ptr_ = static_cast<MockChromeOsExtensionWrapper*>(
        extension_wrapper_mock.get());
    return std::make_unique<TestReadAnythingUntrustedPageHandler>(
        page_.BindAndGetRemote(), handler_remote_.BindNewPipeAndPassReceiver(),
        test_web_ui_.get(), std::move(extension_wrapper_mock));
#else
    return std::make_unique<TestReadAnythingUntrustedPageHandler>(
        page_.BindAndGetRemote(), handler_remote_.BindNewPipeAndPassReceiver(),
        test_web_ui_.get());
#endif
  }

  SidePanelEntry* read_anything_entry() {
    return SidePanelRegistry::From(browser()->GetActiveTabInterface())
        ->GetEntryForKey(
            SidePanelEntry::Key(SidePanelEntry::Id::kReadAnything));
  }

  content::WebContents* GetReadAnythingWebContents() {
    tabs::TabInterface* tab = browser()->GetActiveTabInterface();
    return ReadAnythingController::From(tab)->tab()->GetContents();
  }

  views::View* GetImmersiveOverlay(
      BrowserWindowInterface* browser_ptr = nullptr) {
    if (!browser_ptr) {
      browser_ptr = browser();
    }
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser_ptr);
    return browser_view->GetWidget()->GetContentsView()->GetViewByID(
        VIEW_ID_READ_ANYTHING_OVERLAY);
  }

  content::WebContents* GetImmersiveWebContents(
      BrowserWindowInterface* browser_ptr = nullptr) {
    views::View* overlay_view = GetImmersiveOverlay(browser_ptr);
    if (!overlay_view || !overlay_view->GetVisible() ||
        overlay_view->children().empty()) {
      return nullptr;
    }
    views::WebView* web_view =
        static_cast<views::WebView*>(overlay_view->children()[0]);
    return web_view->GetWebContents();
  }

  ChromeTranslateClient* GetChromeTranslateClient() {
    return ChromeTranslateClient::FromWebContents(GetReadAnythingWebContents());
  }

  void SetTranslateSourceLanguage(const std::string& language) {
    GetChromeTranslateClient()
        ->GetTranslateManager()
        ->GetLanguageState()
        ->SetSourceLanguage(language);
  }

  bool HasAudio() { return GetReadAnythingWebContents()->IsCurrentlyAudible(); }

  void OnLineSpaceChange(read_anything::mojom::LineSpacing line_spacing) {
    handler_->OnLineSpaceChange(line_spacing);
  }

  void OnLetterSpaceChange(read_anything::mojom::LetterSpacing letter_spacing) {
    handler_->OnLetterSpaceChange(letter_spacing);
  }

  void OnFontChange(const std::string& font) { handler_->OnFontChange(font); }

  void OnFontSizeChange(double font_size) {
    handler_->OnFontSizeChange(font_size);
  }

  void OnLinksEnabledChanged(bool enabled) {
    handler_->OnLinksEnabledChanged(enabled);
  }

  void OnTranslationRequested() { handler_->OnTranslationRequested(); }

  void OnImagesEnabledChanged(bool enabled) {
    handler_->OnImagesEnabledChanged(enabled);
  }

  void OnColorChange(read_anything::mojom::Colors color) {
    handler_->OnColorChange(color);
  }

  void OnHighlightGranularityChanged(
      read_anything::mojom::HighlightGranularity granularity) {
    handler_->OnHighlightGranularityChanged(granularity);
  }

  void OnVoiceChange(const std::string& voice, const std::string& lang) {
    handler_->OnVoiceChange(voice, lang);
  }

  void OnLanguagePrefChange(const std::string& lang, bool enabled) {
    handler_->OnLanguagePrefChange(lang, enabled);
  }

  void OnSpeechRateChange(double rate) { handler_->OnSpeechRateChange(rate); }

  void OnTabWillDetach() {
    handler_->OnTabWillDetach(nullptr,
                              tabs::TabInterface::DetachReason::kDelete);
  }

  void OnEntryShown(SidePanelEntry* entry) {
    ReadAnythingOpenTrigger read_anything_trigger =
        entry->last_open_trigger().has_value()
            ? read_anything::SidePanelToReadAnythingOpenTrigger(
                  entry->last_open_trigger().value())
            : ReadAnythingOpenTrigger::kUnknown;
    ReadAnythingController::From(browser()->GetActiveTabInterface())
        ->OnEntryShown(read_anything_trigger);
  }

  void OnEntryHidden(SidePanelEntry* entry) {
    ReadAnythingController::From(browser()->GetActiveTabInterface())
        ->OnEntryHidden();
  }

  void Activate(bool active, SidePanelOpenTrigger* trigger = nullptr) {
    SidePanelEntry* entry = read_anything_entry();
    if (trigger) {
      entry->set_last_open_trigger(*trigger);
    }

    if (active) {
      OnEntryShown(entry);
    } else {
      OnEntryHidden(entry);
    }
  }

  void OnImageDataRequested(const ui::AXTreeID& target_tree_id,
                            ui::AXNodeID target_node_id) {
    handler_->OnImageDataRequested(target_tree_id, target_node_id);
  }

  // Makes the tab's translate driver notify its observers that the page's
  // language has been determined, as it does when the renderer reports it.
  void OnLanguageDetermined(const std::string& code) {
    mojo::PendingRemote<translate::mojom::TranslateAgent> agent;
    translate_agent_receivers_.push_back(
        agent.InitWithNewPipeAndPassReceiver());
    translate::LanguageDetectionDetails details;
    details.adopted_language = code;
    GetChromeTranslateClient()->translate_driver()->RegisterPage(
        std::move(agent), details,
        /*page_level_translation_criteria_met=*/false);
  }

  void GetVoicePackInfo(const std::string& language) {
    handler_->GetVoicePackInfo(language);
  }

  void InstallVoicePack(const std::string& language) {
    handler_->InstallVoicePack(language);
  }

  void UninstallVoice(const std::string& language) {
    handler_->UninstallVoice(language);
  }

  void AccessibilityEventReceived(const ui::AXUpdatesAndEvents& details) {
    handler_->AccessibilityEventReceived(details);
  }

  void ClickLinkAndFlush(const ui::AXTreeID& tree_id, ui::AXNodeID node_id) {
    handler_remote_->OnLinkClicked(tree_id, node_id);
    handler_remote_.FlushForTesting();
  }

  void CrashRenderFrame(content::RenderFrameHost* rfh) {
    content::ScopedAllowRendererCrashes allow_crashes(rfh->GetProcess());
    content::RenderFrameDeletedObserver deleted_observer(rfh);
    ASSERT_TRUE(rfh->GetProcess()->Shutdown(content::RESULT_CODE_KILLED));
    ASSERT_TRUE(deleted_observer.WaitUntilDeleted());
  }

  // Runs `trigger` and waits until `expected_tree_id` reports a node for every
  // key in `keys`, where `get_key` returns a node's key. Resets the mock
  // callback before returning so later events cannot access the local map.
  base::flat_map<std::string, ui::AXNodeID> RunAndWaitForNodes(
      base::FunctionRef<void()> trigger,
      const ui::AXTreeID& expected_tree_id,
      base::span<const std::string_view> keys,
      base::FunctionRef<std::string(const ui::AXNodeData&)> get_key) {
    base::flat_map<std::string, ui::AXNodeID> node_ids;
    ON_CALL(page_, AccessibilityEventReceived)
        .WillByDefault([&](const ui::AXTreeID& tree_id,
                           const std::vector<ui::AXTreeUpdate>& updates,
                           const std::vector<ui::AXEvent>&) {
          if (tree_id != expected_tree_id) {
            return;
          }
          for (const ui::AXTreeUpdate& update : updates) {
            for (const ui::AXNodeData& node : update.nodes) {
              std::string key = get_key(node);
              if (std::ranges::contains(keys, key)) {
                node_ids[std::move(key)] = node.id;
              }
            }
          }
        });
    trigger();
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return node_ids.size() == keys.size(); }));
    ON_CALL(page_, AccessibilityEventReceived).WillByDefault(testing::Return());
    return node_ids;
  }

  base::flat_map<std::string, ui::AXNodeID> SetUpHandlerAndWaitForNodesByHtmlId(
      const ui::AXTreeID& expected_tree_id,
      base::span<const std::string_view> html_ids) {
    return RunAndWaitForNodes([this]() { SetUpHandler(); }, expected_tree_id,
                              html_ids, &GetHtmlId);
  }

  // Runs `script` in `contents` and appends a marker paragraph so we can wait
  // until the handler has received the resulting accessibility updates.
  void ExecJsAndWaitForAccessibilityUpdate(content::WebContents* contents,
                                           const ui::AXTreeID& tree_id,
                                           std::string_view script) {
    constexpr std::array<std::string_view, 1> kMarkerIds = {"ax-update-marker"};
    const base::flat_map<std::string, ui::AXNodeID> marker_ids =
        RunAndWaitForNodes(
            [&]() {
              ASSERT_TRUE(
                  content::ExecJs(contents, base::StrCat({script, R"(
                    document.getElementById('ax-update-marker')?.remove();
                    const marker = document.createElement('p');
                    marker.id = 'ax-update-marker';
                    marker.textContent = 'done';
                    document.body.appendChild(marker);
                  )"}),
                                  content::EXECUTE_SCRIPT_NO_USER_GESTURE));
            },
            tree_id, kMarkerIds, &GetHtmlId);
    ASSERT_EQ(marker_ids.size(), kMarkerIds.size());
  }

  void SetBodyHtml(const content::ToRenderFrameHost& target,
                   const std::string& html) {
    ASSERT_TRUE(content::ExecJs(
        target, content::JsReplace("document.body.innerHTML = $1;", html),
        content::EXECUTE_SCRIPT_NO_USER_GESTURE));
  }

  bool EvalBoolWithoutUserGesture(content::WebContents* contents,
                                  std::string_view script) {
    return content::EvalJs(contents, script,
                           content::EXECUTE_SCRIPT_NO_USER_GESTURE)
        .ExtractBool();
  }

  void OnImageDataDownloaded(const ui::AXTreeID& target_tree_id,
                             ui::AXNodeID node_id,
                             int id,
                             int http_status_code,
                             const GURL& image_url,
                             const std::vector<SkBitmap>& bitmaps,
                             const std::vector<gfx::Size>& sizes) {
    static_cast<TestReadAnythingUntrustedPageHandler*>(handler_.get())
        ->OnImageDataDownloaded(target_tree_id, node_id, id, http_status_code,
                                image_url, bitmaps, sizes);
  }

#if BUILDFLAG(ENABLE_PDF)
  void OnPdfImageDataReceived(const ui::AXTreeID& target_tree_id,
                              ui::AXNodeID node_id,
                              const SkBitmap& bitmap) {
    static_cast<TestReadAnythingUntrustedPageHandler*>(handler_.get())
        ->OnPdfImageDataReceived(target_tree_id, node_id, bitmap);
  }

  // Sets up the handler and waits for the first node with `role` in
  // `pdf_tree_id` to be received via AccessibilityEventReceived().
  ui::AXNodeID SetUpHandlerAndFindPdfNodeWithRole(
      const ui::AXTreeID& pdf_tree_id,
      ax::mojom::Role role) {
    ui::AXNodeID found_node_id = ui::kInvalidAXNodeID;
    EXPECT_CALL(page_, AccessibilityEventReceived)
        .WillRepeatedly([&](const ui::AXTreeID& tree_id,
                            const std::vector<ui::AXTreeUpdate>& updates,
                            const std::vector<ui::AXEvent>&) {
          if (tree_id != pdf_tree_id || found_node_id != ui::kInvalidAXNodeID) {
            return;
          }
          for (const auto& update : updates) {
            for (const auto& node : update.nodes) {
              if (node.role == role) {
                found_node_id = node.id;
                return;
              }
            }
          }
        });
    SetUpHandler();
    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return found_node_id != ui::kInvalidAXNodeID; }));
    // Clear the expectation before returning: the lambda above captures local
    // variables (`found_node_id` and `role`) by reference, so leaving it
    // active would access destroyed stack memory on later accessibility events.
    testing::Mock::VerifyAndClearExpectations(&page_);
    return found_node_id;
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  void OnActiveAXTreeIDChanged() { handler_->OnActiveAXTreeIDChanged(); }

  void SetUpHandler() {
    ASSERT_TRUE(
        content::NavigateToURL(web_contents_.get(), GURL(url::kAboutBlankURL)));
    test_web_ui_->set_render_frame_host(web_contents_->GetPrimaryMainFrame());
    handler_ = CreateHandler();
  }

  void GrantUserActivation(content::RenderFrameHost* rfh) {
    handler_remote_.FlushForTesting();
    page_.receiver_.FlushForTesting();
    content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents_.get());
    content::SimulateMouseClick(web_contents_.get(), 0,
                                blink::WebMouseEvent::Button::kLeft);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return rfh->HasTransientUserActivation(); }));
    EXPECT_TRUE(rfh->HasTransientUserActivation());
  }

  content::RenderFrameHost* LoadPdf(const GURL& url) {
    content::WebContents* web_contents =
        browser()->tab_strip_model()->GetActiveWebContents();
    if (!ui_test_utils::NavigateToURL(browser(), url)) {
      return nullptr;
    }
    if (!pdf_extension_test_util::EnsurePDFHasLoaded(web_contents)) {
      return nullptr;
    }
    return pdf_extension_test_util::GetOnlyPdfExtensionHost(web_contents);
  }

  // Returns the PDF content frame, unlike LoadPdf() which returns the PDF
  // extension host. Returns nullptr if the PDF fails to load.
  content::RenderFrameHost* LoadPdfAndGetContentFrame(const GURL& url) {
    if (!LoadPdf(url)) {
      return nullptr;
    }
    return pdf_extension_test_util::GetOnlyPdfPluginFrame(
        browser()->tab_strip_model()->GetActiveWebContents());
  }

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  raw_ptr<MockChromeOsExtensionWrapper> extension_wrapper_ptr_ = nullptr;
#endif
  testing::NiceMock<MockPage> page_;
  FakeTtsEngineDelegate engine_delegate_;
  mojo::Remote<read_anything::mojom::UntrustedPageHandler> handler_remote_;
  std::unique_ptr<ReadAnythingUntrustedPageHandler> handler_;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::TestWebUI> test_web_ui_;
  base::test::ScopedFeatureList scoped_feature_list_;

 private:
  std::vector<mojo::PendingReceiver<translate::mojom::TranslateAgent>>
      translate_agent_receivers_;
};

namespace {

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnHandlerConstructed_SendsStoredPrefs) {
  read_anything::mojom::LineSpacing expected_line_spacing =
      read_anything::mojom::LineSpacing::kVeryLoose;
  read_anything::mojom::LetterSpacing expected_letter_spacing =
      read_anything::mojom::LetterSpacing::kWide;
  std::string expected_font_name = "Google Sans";
  double expected_font_scale = 3.5;
  bool expected_links_enabled = false;
  bool expected_images_enabled = true;
  read_anything::mojom::Colors expected_color =
      read_anything::mojom::Colors::kBlue;
  double expected_speech_rate = 1.0;
  read_anything::mojom::HighlightGranularity expected_highlight_granularity =
      read_anything::mojom::HighlightGranularity::kDefaultValue;
  auto expected_line_focus = read_anything::mojom::LineFocus::kDefaultValue;
  bool expected_line_focus_enabled = false;
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(prefs::kAccessibilityReadAnythingLineSpacing, 3);
  prefs->SetInteger(prefs::kAccessibilityReadAnythingLetterSpacing, 2);
  prefs->SetString(prefs::kAccessibilityReadAnythingFontName,
                   expected_font_name);
  prefs->SetDouble(prefs::kAccessibilityReadAnythingFontScale,
                   expected_font_scale);
  prefs->SetBoolean(prefs::kAccessibilityReadAnythingLinksEnabled,
                    expected_links_enabled);
  prefs->SetBoolean(prefs::kAccessibilityReadAnythingImagesEnabled,
                    expected_images_enabled);
  prefs->SetInteger(prefs::kAccessibilityReadAnythingColorInfo, 4);

  EXPECT_CALL(
      page_,
      OnSettingsRestoredFromPrefs(
          expected_line_spacing, expected_letter_spacing, expected_font_name,
          expected_font_scale, expected_links_enabled, expected_images_enabled,
          expected_color, expected_speech_rate, testing::IsEmpty(),
          testing::IsEmpty(), expected_highlight_granularity,
          expected_line_focus, expected_line_focus_enabled))
      .Times(1);

  handler_ = CreateHandler();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Destructor_LogsLineFocus) {
  base::HistogramTester histogram_tester;
  const read_anything::mojom::LineFocus kLineFocus =
      read_anything::mojom::LineFocus::kSmallCursorWindow;
  handler_ = CreateHandler();
  handler_->OnLineFocusChanged(kLineFocus, kLineFocus);

#if BUILDFLAG(IS_CHROMEOS)
  extension_wrapper_ptr_ = nullptr;
#endif
  handler_.reset();

  histogram_tester.ExpectUniqueSample("Accessibility.ReadAnything.LineFocus",
                                      kLineFocus, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Destructor_LogsImages) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  handler_->OnImagesEnabledChanged(false);

#if BUILDFLAG(IS_CHROMEOS)
  extension_wrapper_ptr_ = nullptr;
#endif
  handler_.reset();

  histogram_tester.ExpectUniqueSample("Accessibility.ReadAnything.Images",
                                      false, 1);

  handler_ = CreateHandler();
  handler_->OnImagesEnabledChanged(true);

#if BUILDFLAG(IS_CHROMEOS)
  extension_wrapper_ptr_ = nullptr;
#endif
  handler_.reset();

  histogram_tester.ExpectBucketCount("Accessibility.ReadAnything.Images", false,
                                     1);
  histogram_tester.ExpectBucketCount("Accessibility.ReadAnything.Images", true,
                                     1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Destructor_LogsLinks) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  handler_->OnLinksEnabledChanged(false);

#if BUILDFLAG(IS_CHROMEOS)
  extension_wrapper_ptr_ = nullptr;
#endif
  handler_.reset();

  histogram_tester.ExpectUniqueSample("Accessibility.ReadAnything.Links", false,
                                      1);

  handler_ = CreateHandler();
  handler_->OnLinksEnabledChanged(true);

#if BUILDFLAG(IS_CHROMEOS)
  extension_wrapper_ptr_ = nullptr;
#endif
  handler_.reset();

  histogram_tester.ExpectBucketCount("Accessibility.ReadAnything.Links", false,
                                     1);
  histogram_tester.ExpectBucketCount("Accessibility.ReadAnything.Links", true,
                                     1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       NavigateToPdfAfterHandlerCreated_NotifiesOfPdfChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(_, _, /*is_pdf=*/false)).Times(1);
  ui::AXTreeID notified_pdf_tree_id;
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(_, _, /*is_pdf=*/true))
      .WillOnce(testing::SaveArg<0>(&notified_pdf_tree_id));

  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return notified_pdf_tree_id == pdf_rfh->GetAXTreeID(); }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       NavigateToPdfBeforeHandlerCreated_NotifiesOfPdfChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);

  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(pdf_rfh->GetAXTreeID(), _,
                                             /*is_pdf=*/true))
      .Times(1);
  // PDFs never use Readability.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  handler_ = CreateHandler();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnActiveAXTreeIDChanged_NotifiesOfPdfChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);

  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(pdf_rfh->GetAXTreeID(), _,
                                             /*is_pdf=*/true))
      .Times(2);
  // PDFs never use Readability.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);

  handler_ = CreateHandler();
  handler_->OnActiveAXTreeIDChanged();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       HtmlWithIframePdf_NotTreatedAsPdf) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/pdf/test-iframe.html")));
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* iframe = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(iframe);
  ASSERT_TRUE(pdf_extension_test_util::EnsurePDFHasLoaded(iframe));

  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(main_frame->GetAXTreeID(), _,
                                             /*is_pdf=*/false))
      .Times(1);
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(_, _, /*is_pdf=*/true)).Times(0);
  handler_ = CreateHandler();
}

// Deleting the PDF content frame must clear the cached "found a PDF frame"
// state, otherwise the handler stops looking for a content frame and never
// notifies of the PDF again.
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       PdfContentFrameDeleted_ChecksForPdfContentAgain) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);
  // Once on construction, then again after the content frame is deleted.
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(pdf_rfh->GetAXTreeID(), _,
                                             /*is_pdf=*/true))
      .Times(2);

  handler_ = CreateHandler();
  handler_->RenderFrameDeleted(pdf_rfh);
  handler_->DidStopLoading();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLineSpaceChange) {
  const read_anything::mojom::LineSpacing kSpacing1 =
      read_anything::mojom::LineSpacing::kLoose;
  const read_anything::mojom::LineSpacing kSpacing2 =
      read_anything::mojom::LineSpacing::kStandard;
  handler_ = CreateHandler();

  OnLineSpaceChange(kSpacing1);
  int spacing1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLineSpacing);
  ASSERT_EQ(spacing1, static_cast<int>(kSpacing1));

  OnLineSpaceChange(kSpacing2);
  int spacing2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLineSpacing);
  ASSERT_EQ(spacing2, static_cast<int>(kSpacing2));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLetterSpaceChange) {
  const read_anything::mojom::LetterSpacing kSpacing1 =
      read_anything::mojom::LetterSpacing::kVeryWide;
  const read_anything::mojom::LetterSpacing kSpacing2 =
      read_anything::mojom::LetterSpacing::kStandard;
  handler_ = CreateHandler();

  OnLetterSpaceChange(kSpacing1);
  const int spacing1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLetterSpacing);
  ASSERT_EQ(spacing1, static_cast<int>(kSpacing1));

  OnLetterSpaceChange(kSpacing2);
  const int spacing2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLetterSpacing);
  ASSERT_EQ(spacing2, static_cast<int>(kSpacing2));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, OnColorChange) {
  const read_anything::mojom::Colors kColor1 =
      read_anything::mojom::Colors::kBlue;
  const read_anything::mojom::Colors kColor2 =
      read_anything::mojom::Colors::kDark;
  handler_ = CreateHandler();

  OnColorChange(kColor1);
  const int spacing1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingColorInfo);
  ASSERT_EQ(spacing1, static_cast<int>(kColor1));

  OnColorChange(kColor2);
  const int spacing2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingColorInfo);
  ASSERT_EQ(spacing2, static_cast<int>(kColor2));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnHighlightGranularityChanged) {
  const read_anything::mojom::HighlightGranularity kGranularity1 =
      read_anything::mojom::HighlightGranularity::kPhrase;
  const read_anything::mojom::HighlightGranularity kGranularity2 =
      read_anything::mojom::HighlightGranularity::kOff;
  handler_ = CreateHandler();

  OnHighlightGranularityChanged(kGranularity1);
  const int granularity1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingHighlightGranularity);
  ASSERT_EQ(granularity1, static_cast<int>(kGranularity1));

  OnHighlightGranularityChanged(kGranularity2);
  const int granularity2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingHighlightGranularity);
  ASSERT_EQ(granularity2, static_cast<int>(kGranularity2));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLineFocusChanged) {
  const read_anything::mojom::LineFocus kLineFocus1 =
      read_anything::mojom::LineFocus::kSmallCursorWindow;
  const read_anything::mojom::LineFocus kLineFocus2 =
      read_anything::mojom::LineFocus::kOff;
  handler_ = CreateHandler();

  handler_->OnLineFocusChanged(kLineFocus1, kLineFocus1);
  const int LineFocus1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLineFocus);
  ASSERT_EQ(LineFocus1, static_cast<int>(kLineFocus1));

  handler_->OnLineFocusChanged(kLineFocus2, kLineFocus1);
  const int LineFocus2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLineFocus);
  ASSERT_EQ(LineFocus2, static_cast<int>(kLineFocus2));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLineFocusChanged_UpdatesEnabledMode) {
  const read_anything::mojom::LineFocus kLineFocus1 =
      read_anything::mojom::LineFocus::kSmallCursorWindow;
  const read_anything::mojom::LineFocus kLineFocus2 =
      read_anything::mojom::LineFocus::kOff;
  handler_ = CreateHandler();

  handler_->OnLineFocusChanged(kLineFocus1, kLineFocus1);
  const int LineFocus1 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLastNonDisabledLineFocus);
  ASSERT_EQ(LineFocus1, static_cast<int>(kLineFocus1));

  // When line focus changes to off, enabled mode should not change
  handler_->OnLineFocusChanged(kLineFocus2, kLineFocus1);
  const int LineFocus2 = browser()->GetProfile()->GetPrefs()->GetInteger(
      prefs::kAccessibilityReadAnythingLastNonDisabledLineFocus);
  ASSERT_EQ(LineFocus2, static_cast<int>(kLineFocus1));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, OnFontChange) {
  const char kFont1[] = "Atkinson Hyperlegible Next";
  const char kFont2[] = "Arial";
  handler_ = CreateHandler();

  OnFontChange(kFont1);
  const std::string font1 = browser()->GetProfile()->GetPrefs()->GetString(
      prefs::kAccessibilityReadAnythingFontName);
  ASSERT_EQ(font1, kFont1);

  OnFontChange(kFont2);
  const std::string font2 = browser()->GetProfile()->GetPrefs()->GetString(
      prefs::kAccessibilityReadAnythingFontName);
  ASSERT_EQ(font2, kFont2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       TogglePinStateChangesState) {
  handler_ = CreateHandler();
  const bool pin_state = handler_->immersive_read_anything_pin_state();
  handler_->TogglePinState();
  EXPECT_NE(pin_state, handler_->immersive_read_anything_pin_state());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       TogglePinStatePropagatesChangetoToolbar) {
  handler_ = CreateHandler();
  handler_->TogglePinState();
  EXPECT_TRUE(PinnedToolbarActionsModel::Get(GetProfile())
                  ->Contains(kActionSidePanelShowReadAnything));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       UpdatesStateWhenToolbarModifiesPinStatus) {
  handler_ = CreateHandler();
  const bool pin_state = handler_->immersive_read_anything_pin_state();
  EXPECT_FALSE(pin_state);
  auto* pinned_toolbar = PinnedToolbarActionsModel::Get(GetProfile());
  pinned_toolbar->UpdatePinnedState(kActionSidePanelShowReadAnything, true);
  EXPECT_TRUE(handler_->immersive_read_anything_pin_state());
  EXPECT_CALL(page_, OnPinStatusReceived(true)).Times(1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       TestPinStatusIsCorrectAtStartup) {
  auto* pinned_toolbar = PinnedToolbarActionsModel::Get(GetProfile());
  pinned_toolbar->UpdatePinnedState(kActionSidePanelShowReadAnything, true);
  handler_ = CreateHandler();
  EXPECT_TRUE(handler_->immersive_read_anything_pin_state());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       TestDontUpdateRendererIfPinStatusDoesntChange) {
  handler_ = CreateHandler();
  auto* pinned_toolbar = PinnedToolbarActionsModel::Get(GetProfile());
  pinned_toolbar->UpdatePinnedState(kActionSidePanelShowReadAnything, false);
  EXPECT_CALL(page_, OnPinStatusReceived(_)).Times(0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, SendPinState) {
  handler_ = CreateHandler();
  EXPECT_CALL(page_, OnPinStatusReceived(false)).Times(1);
  handler_->SendPinStateRequest();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, OnFontSizeChange) {
  const double kFontSize1 = 2;
  const double kFontSize2 = .5;
  handler_ = CreateHandler();

  OnFontSizeChange(kFontSize1);
  const double fontSize1 = browser()->GetProfile()->GetPrefs()->GetDouble(
      prefs::kAccessibilityReadAnythingFontScale);
  ASSERT_EQ(fontSize1, kFontSize1);

  OnFontSizeChange(kFontSize2);
  const double fontSize2 = browser()->GetProfile()->GetPrefs()->GetDouble(
      prefs::kAccessibilityReadAnythingFontScale);
  ASSERT_EQ(fontSize2, kFontSize2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinksEnabledChanged) {
  handler_ = CreateHandler();

  OnLinksEnabledChanged(true);
  const double fontSize1 = browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kAccessibilityReadAnythingLinksEnabled);
  ASSERT_TRUE(fontSize1);

  OnLinksEnabledChanged(false);
  const double fontSize2 = browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kAccessibilityReadAnythingLinksEnabled);
  ASSERT_FALSE(fontSize2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnImagesEnabledChanged) {
  handler_ = CreateHandler();

  OnImagesEnabledChanged(true);
  const double fontSize1 = browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kAccessibilityReadAnythingImagesEnabled);
  ASSERT_TRUE(fontSize1);

  OnImagesEnabledChanged(false);
  const double fontSize2 = browser()->GetProfile()->GetPrefs()->GetBoolean(
      prefs::kAccessibilityReadAnythingImagesEnabled);
  ASSERT_FALSE(fontSize2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnSpeechRateChange) {
  const double kRate1 = 1.5;
  const double kRate2 = .8;
  handler_ = CreateHandler();

  OnSpeechRateChange(kRate1);
  const double rate1 = browser()->GetProfile()->GetPrefs()->GetDouble(
      prefs::kAccessibilityReadAnythingSpeechRate);
  ASSERT_EQ(rate1, kRate1);

  OnSpeechRateChange(kRate2);
  const double rate2 = browser()->GetProfile()->GetPrefs()->GetDouble(
      prefs::kAccessibilityReadAnythingSpeechRate);
  ASSERT_EQ(rate2, kRate2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguagePrefChange_StoresEnabledLangsInPrefs) {
  const char kLang1[] = "en-au";
  const char kLang2[] = "en-gb";
  const char kDisabledLang[] = "en-us";
  handler_ = CreateHandler();

  OnLanguagePrefChange(kLang1, true);
  OnLanguagePrefChange(kLang2, true);
  OnLanguagePrefChange(kDisabledLang, false);

  const base::ListValue* langs = &browser()->GetProfile()->GetPrefs()->GetList(
      prefs::kAccessibilityReadAnythingLanguagesEnabled);
  ASSERT_EQ(langs->size(), 2u);
  ASSERT_EQ((*langs)[0].GetString(), kLang1);
  ASSERT_EQ((*langs)[1].GetString(), kLang2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguagePrefChange_SameLang_StoresLatestInPrefs) {
  const char kLang[] = "bn";
  handler_ = CreateHandler();
  PrefService* prefs = browser()->GetProfile()->GetPrefs();

  OnLanguagePrefChange(kLang, true);
  ASSERT_EQ(
      prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled).size(),
      1u);

  OnLanguagePrefChange(kLang, false);
  ASSERT_TRUE(prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled)
                  .empty());

  OnLanguagePrefChange(kLang, true);
  ASSERT_EQ(
      prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled).size(),
      1u);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguagePrefChange_SameLang_StoresOnce) {
  const char kLang[] = "bn";
  handler_ = CreateHandler();
  PrefService* prefs = browser()->GetProfile()->GetPrefs();

  OnLanguagePrefChange(kLang, true);
  ASSERT_EQ(
      prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled).size(),
      1u);

  OnLanguagePrefChange(kLang, true);
  ASSERT_EQ(
      prefs->GetList(prefs::kAccessibilityReadAnythingLanguagesEnabled).size(),
      1u);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    OnHandlerConstructed_WithReadAloud_SendsStoredReadAloudInfo) {
  // Build the voice and lang info.
  const char kLang1[] = "en";
  const char kLang2[] = "fr";
  const char kLang3[] = "it";
  const char kVoice1[] = "Rapunzel";
  const char kVoice2[] = "Eugene";
  const char kVoice3[] = "Cassandra";
  base::DictValue voices = base::DictValue()
                               .Set(kLang1, kVoice1)
                               .Set(kLang2, kVoice2)
                               .Set(kLang3, kVoice3);
  base::ListValue langs;
  langs.Append(kLang1);
  langs.Append(kLang2);
  langs.Append(kLang3);

  // Set the values in prefs.
  double expected_speech_rate = 1.2;
  read_anything::mojom::HighlightGranularity expected_highlight_granularity =
      read_anything::mojom::HighlightGranularity::kOff;
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetDouble(prefs::kAccessibilityReadAnythingSpeechRate,
                   expected_speech_rate);
  prefs->SetDict(prefs::kAccessibilityReadAnythingVoiceName, std::move(voices));
  prefs->SetList(prefs::kAccessibilityReadAnythingLanguagesEnabled,
                 std::move(langs));
  prefs->SetInteger(prefs::kAccessibilityReadAnythingHighlightGranularity, 1);

  // Verify the values passed to the page are correct.
  EXPECT_CALL(page_, OnSettingsRestoredFromPrefs(
                         _, _, _, _, _, _, _, expected_speech_rate, _, _,
                         expected_highlight_granularity, _, _))
      .Times(1)
      .WillOnce(testing::WithArgs<8, 9>([&](base::DictValue voices,
                                            base::ListValue langs) {
        EXPECT_THAT(voices,
                    base::test::DictionaryHasValues(base::DictValue()
                                                        .Set(kLang1, kVoice1)
                                                        .Set(kLang2, kVoice2)
                                                        .Set(kLang3, kVoice3)));
        EXPECT_EQ(3u, langs.size());
        EXPECT_EQ(langs[0].GetString(), kLang1);
        EXPECT_EQ(langs[1].GetString(), kLang2);
        EXPECT_EQ(langs[2].GetString(), kLang3);
      }));

  handler_ = CreateHandler();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Activate_RestoresSettingsFromPrefs) {
  handler_ = CreateHandler();
  page_.receiver_.FlushForTesting();

  // Change a preference.
  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  prefs->SetInteger(prefs::kAccessibilityReadAnythingColorInfo,
                    static_cast<int>(read_anything::mojom::Colors::kDark));

  // Re-activating the handler should restore settings.
  EXPECT_CALL(page_, OnSettingsRestoredFromPrefs(
                         _, _, _, _, _, _, read_anything::mojom::Colors::kDark,
                         _, _, _, _, _, _))
      .Times(1);

  Activate(true);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnVoiceChange_StoresInPrefs) {
  const char kLang1[] = "hi";
  const char kLang2[] = "ja";
  const char kVoice1[] = "Ariel";
  const char kVoice2[] = "Sebastian";
  handler_ = CreateHandler();

  OnVoiceChange(kVoice1, kLang1);
  OnVoiceChange(kVoice2, kLang2);

  const base::DictValue* voices = &browser()->GetProfile()->GetPrefs()->GetDict(
      prefs::kAccessibilityReadAnythingVoiceName);
  ASSERT_EQ(voices->size(), 2u);
  EXPECT_THAT(*voices,
              base::test::DictionaryHasValues(
                  base::DictValue().Set(kLang1, kVoice1).Set(kLang2, kVoice2)));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnVoiceChange_SameLang_StoresLatestInPrefs) {
  const char kLang[] = "es-es";
  const char kVoice1[] = "Simba";
  const char kVoice2[] = "Nala";
  handler_ = CreateHandler();

  OnVoiceChange(kVoice1, kLang);
  OnVoiceChange(kVoice2, kLang);

  const base::DictValue* voices = &browser()->GetProfile()->GetPrefs()->GetDict(
      prefs::kAccessibilityReadAnythingVoiceName);
  ASSERT_EQ(voices->size(), 1u);
  EXPECT_THAT(*voices,
              base::test::DictionaryHasValue(kLang, base::Value(kVoice2)));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnVoiceChange_SameVoiceDifferentLang_StoresBothInPrefs) {
  const char kLang1[] = "pt-pt";
  const char kLang2[] = "pt-br";
  const char kVoice[] = "Peter Parker";
  handler_ = CreateHandler();

  OnVoiceChange(kVoice, kLang1);
  OnVoiceChange(kVoice, kLang2);

  const base::DictValue* voices = &browser()->GetProfile()->GetPrefs()->GetDict(
      prefs::kAccessibilityReadAnythingVoiceName);
  ASSERT_EQ(voices->size(), 2u);
  EXPECT_THAT(*voices,
              base::test::DictionaryHasValues(
                  base::DictValue().Set(kLang1, kVoice).Set(kLang2, kVoice)));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnImageDataRequested_IgnoresBadTreeId) {
  base::HistogramTester histogram_tester;

  // In order to test the bad tree id, first ensure that reading mode is not
  // on a privileged page.
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/downloads/large_image.html")));

  handler_ = CreateHandler();
  auto tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXNodeID node_id = 1;

  OnImageDataRequested(tree_id, node_id);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnImageDataRequested_WithGoodTreeId) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("/downloads/large_image.html")));
  handler_ = CreateHandler();
  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  auto tree_id = web_contents->GetPrimaryMainFrame()->GetAXTreeID();

  OnImageDataRequested(tree_id, 1);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguageDetermined_SendsCodeToPage) {
  const char kLang1[] = "id-id";
  const char kLang2[] = "es-us";
  handler_ = CreateHandler();
  EXPECT_CALL(page_, SetLanguageCode("en")).Times(1);

  OnLanguageDetermined(kLang1);
  OnLanguageDetermined(kLang2);

  EXPECT_CALL(page_, SetLanguageCode(kLang1)).Times(1);
  EXPECT_CALL(page_, SetLanguageCode(kLang2)).Times(1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguageDetermined_SameCodeOnlySentOnce) {
  const char kLang1[] = "id-id";
  handler_ = CreateHandler();
  EXPECT_CALL(page_, SetLanguageCode("en")).Times(1);

  OnLanguageDetermined(kLang1);
  OnLanguageDetermined(kLang1);
  OnLanguageDetermined(kLang1);

  EXPECT_CALL(page_, SetLanguageCode(kLang1)).Times(1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLanguageDetermined_UnknownLanguageSendsEmpty) {
  handler_ = CreateHandler();
  EXPECT_CALL(page_, SetLanguageCode).Times(1);

  OnLanguageDetermined(language_detection::kUnknownLanguageCode);

  EXPECT_CALL(page_, SetLanguageCode("")).Times(1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    OnLanguageDetermined_UnknownLanguageSendsEmptyEveryTime) {
  handler_ = CreateHandler();
  EXPECT_CALL(page_, SetLanguageCode).Times(1);

  OnLanguageDetermined(language_detection::kUnknownLanguageCode);
  OnLanguageDetermined(language_detection::kUnknownLanguageCode);
  OnLanguageDetermined(language_detection::kUnknownLanguageCode);

  EXPECT_CALL(page_, SetLanguageCode("")).Times(3);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived) {
  handler_ = CreateHandler();
  content::RenderFrameHost* main_frame = browser()
                                             ->tab_strip_model()
                                             ->GetActiveWebContents()
                                             ->GetPrimaryMainFrame();

  ui::AXUpdatesAndEvents details;
  details.events = {};
  details.updates = {};
  details.ax_tree_id = main_frame->GetAXTreeID();

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  EXPECT_CALL(page_, AccessibilityEventReceived(details.ax_tree_id, _, _))
      .Times(testing::AtLeast(1));
  AccessibilityEventReceived(details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived_UnknownTreeNotForwarded) {
  handler_ = CreateHandler();

  ui::AXUpdatesAndEvents details;
  details.events = {};
  details.updates = {};
  details.ax_tree_id = ui::AXTreeID::CreateNewAXTreeID();

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  EXPECT_CALL(page_, AccessibilityEventReceived(details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived_OtherTabNotForwarded) {
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  content::RenderFrameHost* second_tab_main_frame = browser()
                                                        ->tab_strip_model()
                                                        ->GetActiveWebContents()
                                                        ->GetPrimaryMainFrame();

  ui::AXUpdatesAndEvents details;
  details.events = {};
  details.updates = {};
  details.ax_tree_id = second_tab_main_frame->GetAXTreeID();

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  EXPECT_CALL(page_, AccessibilityEventReceived(details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived_CrossSiteIframeNotForwarded) {
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  handler_ = CreateHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectations below are checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  ui::AXUpdatesAndEvents main_details;
  main_details.ax_tree_id = main_frame->GetAXTreeID();
  EXPECT_CALL(page_, AccessibilityEventReceived(main_details.ax_tree_id, _, _))
      .Times(testing::AtLeast(1));
  AccessibilityEventReceived(main_details);
  page_.receiver_.FlushForTesting();

  ui::AXUpdatesAndEvents child_details;
  child_details.ax_tree_id = child_frame->GetAXTreeID();
  EXPECT_CALL(page_, AccessibilityEventReceived(child_details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(child_details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    AccessibilityEventReceived_SameSiteCrossOriginIframeNotForwarded) {
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a.com(sub.a.com)");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  handler_ = CreateHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  ui::AXUpdatesAndEvents child_details;
  child_details.ax_tree_id = child_frame->GetAXTreeID();
  EXPECT_CALL(page_, AccessibilityEventReceived(child_details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(child_details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived_SameOriginIframeForwarded) {
  base::HistogramTester histogram_tester;
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  SetBodyHtml(child_frame, R"(<a id="link" href="#clicked">Link</a>)");

  // The child frame's link node is forwarded and can be clicked.
  const ui::AXTreeID child_tree_id = child_frame->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kHtmlIds = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(child_tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  ClickLinkAndFlush(child_tree_id, node_ids.at("link"));
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       CrossSiteIframe_ActionsRejected) {
  base::HistogramTester histogram_tester;
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetUpHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  GrantUserActivation(rfh);

  const ui::AXTreeID child_tree_id = child_frame->GetAXTreeID();

  handler_remote_->OnLinkClicked(child_tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree,
      /*expected_bucket_count=*/1);

  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(child_tree_id, /*anchor_node_id=*/1, 0,
                                     /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree,
      /*expected_bucket_count=*/1);

  handler_remote_->OnImageDataRequested(child_tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    AccessibilityEventReceived_OpaqueMainFrameSubframeNotForwarded) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html,<iframe srcdoc='hello'></iframe>")));

  handler_ = CreateHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  ui::AXUpdatesAndEvents child_details;
  child_details.ax_tree_id = child_frame->GetAXTreeID();
  EXPECT_CALL(page_, AccessibilityEventReceived(child_details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(child_details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    AccessibilityEventReceived_FileSchemeSubframeNotForwarded) {
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());

  base::FilePath b_html = temp_dir.GetPath().AppendASCII("b.html");
  ASSERT_TRUE(base::WriteFile(b_html, "<html><body>Subframe</body></html>"));

  base::FilePath a_html = temp_dir.GetPath().AppendASCII("a.html");
  std::string a_content = base::StringPrintf(
      "<html><body><iframe src=\"%s\"></iframe></body></html>",
      net::FilePathToFileURL(b_html).spec().c_str());
  ASSERT_TRUE(base::WriteFile(a_html, a_content));

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), net::FilePathToFileURL(a_html)));

  handler_ = CreateHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectation below is checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  ui::AXUpdatesAndEvents child_details;
  child_details.ax_tree_id = child_frame->GetAXTreeID();
  EXPECT_CALL(page_, AccessibilityEventReceived(child_details.ax_tree_id, _, _))
      .Times(0);
  AccessibilityEventReceived(child_details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       AccessibilityEventReceived_PdfFramesForwarded) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_plugin_frame = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_plugin_frame);

  handler_ = CreateHandler();

  // The observed tab also sends its own accessibility events while the test
  // runs; allow those so only the expectations below are checked.
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());

  ui::AXUpdatesAndEvents plugin_details;
  plugin_details.ax_tree_id = pdf_plugin_frame->GetAXTreeID();
  EXPECT_CALL(page_,
              AccessibilityEventReceived(plugin_details.ax_tree_id, _, _))
      .Times(testing::AtLeast(1));
  AccessibilityEventReceived(plugin_details);
  page_.receiver_.FlushForTesting();

  content::RenderFrameHost* pdf_extension_host =
      pdf_frame_util::FindFullPagePdfExtensionHost(
          browser()->tab_strip_model()->GetActiveWebContents());
  ASSERT_TRUE(pdf_extension_host);

  ui::AXUpdatesAndEvents extension_details;
  extension_details.ax_tree_id = pdf_extension_host->GetAXTreeID();
  EXPECT_CALL(page_,
              AccessibilityEventReceived(extension_details.ax_tree_id, _, _))
      .Times(testing::AtLeast(1));
  AccessibilityEventReceived(extension_details);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       TreeRemoved_OnlyForwardsSentTrees) {
  handler_ = CreateHandler();
  auto* registry = ui::AXActionHandlerRegistry::GetInstance();

  // Unknown/unsent tree ID is not forwarded.
  ui::AXTreeID random_id = ui::AXTreeID::CreateNewAXTreeID();
  EXPECT_CALL(page_, OnAXTreeDestroyed(random_id)).Times(0);
  registry->RemoveAXTreeID(random_id);
  page_.receiver_.FlushForTesting();

  // Main frame tree sent during construction is forwarded.
  content::RenderFrameHost* main_frame = browser()
                                             ->tab_strip_model()
                                             ->GetActiveWebContents()
                                             ->GetPrimaryMainFrame();
  ui::AXTreeID main_tree_id = main_frame->GetAXTreeID();
  EXPECT_CALL(page_, OnAXTreeDestroyed(main_tree_id)).Times(1);
  registry->RemoveAXTreeID(main_tree_id);
  page_.receiver_.FlushForTesting();

  // Removing the same tree ID again produces no call.
  EXPECT_CALL(page_, OnAXTreeDestroyed(main_tree_id)).Times(0);
  registry->RemoveAXTreeID(main_tree_id);
  page_.receiver_.FlushForTesting();

  // Tree for an event that was dropped is not forwarded.
  ui::AXTreeID dropped_tree_id = ui::AXTreeID::CreateNewAXTreeID();
  ui::AXUpdatesAndEvents dropped_details;
  dropped_details.ax_tree_id = dropped_tree_id;
  AccessibilityEventReceived(dropped_details);
  page_.receiver_.FlushForTesting();

  EXPECT_CALL(page_, OnAXTreeDestroyed(dropped_tree_id)).Times(0);
  registry->RemoveAXTreeID(dropped_tree_id);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnImageDataDownloaded_FrameGone_NoCrash) {
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());

  GURL url = embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(a)");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  SetUpHandler();

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);

  const ui::AXTreeID child_tree_id = child_frame->GetAXTreeID();

  // Remove the iframe so the frame is no longer part of the page.
  ASSERT_TRUE(content::ExecJs(web_contents,
                              "document.querySelector('iframe').remove();"));

  // Completing the download after the frame is gone should safely return
  // without crashing or forwarding to page_.
  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  std::vector<SkBitmap> bitmaps = {bitmap};
  std::vector<gfx::Size> sizes = {gfx::Size(10, 10)};

  EXPECT_CALL(page_, OnImageDataDownloaded(_, _, _)).Times(0);
  OnImageDataDownloaded(child_tree_id, /*node_id=*/1, /*id=*/0,
                        /*http_status_code=*/200, GURL(), bitmaps, sizes);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnActiveAXTreeIDChanged) {
  handler_ = CreateHandler();

  OnActiveAXTreeIDChanged();

  // This is called once during construction, so we check for 2 calls here.
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged).Times(2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnActiveAXTreeIDChanged_SendsExistingLanguageCode) {
  const char kLang[] = "pt-br";
  SetTranslateSourceLanguage(kLang);

  handler_ = CreateHandler();

  // Sets the default language code.
  EXPECT_CALL(page_, SetLanguageCode).Times(1);
  // Sends the detected language code.
  EXPECT_CALL(page_, SetLanguageCode(kLang)).Times(1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnActiveAXTreeIDChanged_SendsNewLanguageCode) {
  handler_ = CreateHandler();
  // The default language code.
  EXPECT_CALL(page_, SetLanguageCode).Times(1);
  const char kLang1[] = "pt-br";
  const char kLang2[] = "bd";

  // Send a new language code.
  SetTranslateSourceLanguage(kLang1);
  OnActiveAXTreeIDChanged();

  EXPECT_CALL(page_, SetLanguageCode(kLang1)).Times(1);

  // Send another language code.
  SetTranslateSourceLanguage(kLang2);
  OnActiveAXTreeIDChanged();

  EXPECT_CALL(page_, SetLanguageCode(kLang2)).Times(1);
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, GetVoicePackInfo) {
  const char kLang1[] = "id-id";
  const char kLang2[] = "en-gb";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  GetVoicePackInfo(kLang1);
  ASSERT_EQ(kLang1, engine_delegate_.last_requested_status());

  GetVoicePackInfo(kLang2);
  ASSERT_EQ(kLang2, engine_delegate_.last_requested_status());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, InstallVoicePack) {
  const char kLang1[] = "fr-fr";
  const char kLang2[] = "en-us";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  InstallVoicePack(kLang1);
  ASSERT_EQ(kLang1, engine_delegate_.last_requested_install());

  InstallVoicePack(kLang2);
  ASSERT_EQ(kLang2, engine_delegate_.last_requested_install());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, UninstallVoice) {
  const char kLang1[] = "it-it";
  const char kLang2[] = "en-au";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  UninstallVoice(kLang1);
  ASSERT_EQ(kLang1, engine_delegate_.last_requested_uninstall());

  UninstallVoice(kLang2);
  ASSERT_EQ(kLang2, engine_delegate_.last_requested_uninstall());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_NotInstalled) {
  const char kLang[] = "it-it";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      GetProfile(), kLang, content::LanguageInstallStatus::NOT_INSTALLED, "");

  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kNotInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_Installing) {
  const char kLang[] = "it-it";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      GetProfile(), kLang, content::LanguageInstallStatus::INSTALLING, "");

  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kInstalling,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_Installed) {
  const char kLang[] = "it-it";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      GetProfile(), kLang, content::LanguageInstallStatus::INSTALLED, "");

  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_Failed) {
  const char kLang[] = "it-it";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      GetProfile(), kLang, content::LanguageInstallStatus::FAILED, "");

  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kUnknown,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_Unknown) {
  const char kLang[] = "it-it";
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      GetProfile(), kLang, content::LanguageInstallStatus::UNKNOWN, "");

  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kUnknown,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_DifferentProfiles) {
  const char kLang[] = "it-it";
  Profile* profile1 = GetProfile();
  Profile* profile2 =
      InProcessBrowserTest::CreateIncognitoBrowser()->GetProfile();
  Profile* profile3 = InProcessBrowserTest::CreateGuestBrowser()->GetProfile();
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile1, kLang, content::LanguageInstallStatus::NOT_INSTALLED, "");
  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile2, kLang, content::LanguageInstallStatus::INSTALLED, "");
  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile3, kLang, content::LanguageInstallStatus::FAILED, "");

  // Only forward the language status received for this profile.
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kNotInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_IncognitoProfile) {
  const char kLang[] = "en-au";
  Profile* profile1 = GetProfile();
  Profile* profile2 =
      InProcessBrowserTest::CreateIncognitoBrowser()->GetProfile();
  // Assign the incognito contents to be the contents for this handler.
  web_contents_.reset();
  web_contents_ = content::WebContents::Create(
      content::WebContents::CreateParams(profile2));
  test_web_ui_->set_web_contents(web_contents_.get());
  ReadAnythingControllerGlue::CreateForWebContents(
      web_contents_.get(),
      ReadAnythingController::From(browser()->GetActiveTabInterface()));
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile1, kLang, content::LanguageInstallStatus::NOT_INSTALLED, "");
  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile2, kLang, content::LanguageInstallStatus::INSTALLED, "");

  // Forward both statuses since this handler is for an incognito profile.
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .Times(2)
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kNotInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnUpdateLanguageStatus_GuestProfile) {
  const char kLang[] = "en-au";
  Profile* profile1 = GetProfile();
  Profile* profile2 = InProcessBrowserTest::CreateGuestBrowser()->GetProfile();
  // Assign the guest contents to be the contents for this handler.
  web_contents_.reset();
  web_contents_ = content::WebContents::Create(
      content::WebContents::CreateParams(profile2));
  test_web_ui_->set_web_contents(web_contents_.get());
  ReadAnythingControllerGlue::CreateForWebContents(
      web_contents_.get(),
      ReadAnythingController::From(browser()->GetActiveTabInterface()));
  content::TtsController::GetInstance()->SetTtsEngineDelegate(
      &engine_delegate_);
  handler_ = CreateHandler();

  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile1, kLang, content::LanguageInstallStatus::NOT_INSTALLED, "");
  content::TtsController::GetInstance()->UpdateLanguageStatus(
      profile2, kLang, content::LanguageInstallStatus::INSTALLED, "");

  // Only the status sent on the guest profile should be sent.
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce(
          testing::WithArg<0>([&](read_anything::mojom::VoicePackInfoPtr info) {
            EXPECT_EQ(read_anything::mojom::InstallationState::kInstalled,
                      info->pack_state->get_installation_state());
            EXPECT_EQ(kLang, info->language);
          }));
}
#else
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Constructor_ActivatesSpeechEngine) {
  auto extension_wrapper_mock =
      std::make_unique<testing::NiceMock<MockChromeOsExtensionWrapper>>();

  extension_wrapper_ptr_ =
      static_cast<MockChromeOsExtensionWrapper*>(extension_wrapper_mock.get());

  EXPECT_CALL(*extension_wrapper_ptr_, ActivateSpeechEngine).Times(1);

  handler_ = std::make_unique<TestReadAnythingUntrustedPageHandler>(
      page_.BindAndGetRemote(), handler_remote_.BindNewPipeAndPassReceiver(),
      test_web_ui_.get(), std::move(extension_wrapper_mock));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Destructor_ReleasesSpeechEngine) {
  handler_ = CreateHandler();

  EXPECT_CALL(*extension_wrapper_ptr_, ReleaseSpeechEngine).Times(1);
  extension_wrapper_ptr_ = nullptr;
  handler_.reset();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, GetVoicePackInfo) {
  const char kLang[] = "en-us";
  PackResult result;
  result.pack_state = PackResult::StatusCode::kInProgress;
  result.operation_error = PackResult::ErrorCode::kNone;
  result.language_code = kLang;

  base::RunLoop run_loop;
  handler_ = CreateHandler();

  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(kLang, language);
            std::move(callback).Run(result);
          });
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang, info->language);
        EXPECT_EQ(InstallationState::kInstalling,
                  info->pack_state->get_installation_state());
        run_loop.Quit();
      });

  GetVoicePackInfo(kLang);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       GetVoicePackInfo_SendsErrorResult) {
  const char kLang[] = "en-us";
  PackResult result;
  result.pack_state = PackResult::StatusCode::kUnknown;
  result.operation_error = PackResult::ErrorCode::kWrongId;
  result.language_code = kLang;

  base::RunLoop run_loop;
  handler_ = CreateHandler();

  ON_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillByDefault(
          [&](const std::string& language, GetPackStateCallback callback) {
            std::move(callback).Run(result);
          });
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang, info->language);
        EXPECT_EQ(read_anything::mojom::ErrorCode::kWrongId,
                  info->pack_state->get_error_code());
        run_loop.Quit();
      });

  GetVoicePackInfo(kLang);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, InstallVoicePack) {
  const char kLang[] = "en-us";
  PackResult result;
  result.pack_state = PackResult::StatusCode::kInstalled;
  result.operation_error = PackResult::ErrorCode::kNone;
  result.language_code = kLang;

  base::RunLoop run_loop;
  handler_ = CreateHandler();

  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInstall)
      .WillOnce(
          [&](const std::string& language, OnInstallCompleteCallback callback) {
            EXPECT_EQ(language, kLang);
            std::move(callback).Run(result);
          });
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(language, kLang);
            std::move(callback).Run(result);
          });
  EXPECT_CALL(page_, OnGetVoicePackInfo(_))
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang, info->language);
        EXPECT_EQ(InstallationState::kInstalled,
                  info->pack_state->get_installation_state());
        run_loop.Quit();
      });

  InstallVoicePack(kLang);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       InstallVoicePack_SendsErrorResult) {
  const char kLang[] = "en-us";
  PackResult result;
  result.pack_state = PackResult::StatusCode::kUnknown;
  result.operation_error = PackResult::ErrorCode::kWrongId;
  result.language_code = kLang;

  base::RunLoop run_loop;
  handler_ = CreateHandler();

  ON_CALL(*extension_wrapper_ptr_, RequestLanguageInstall)
      .WillByDefault(
          [&](const std::string& language, OnInstallCompleteCallback callback) {
            std::move(callback).Run(result);
          });
  EXPECT_CALL(page_, OnGetVoicePackInfo)
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang, info->language);
        EXPECT_EQ(read_anything::mojom::ErrorCode::kWrongId,
                  info->pack_state->get_error_code());
        run_loop.Quit();
      });

  InstallVoicePack(kLang);
  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       GetVoicePackInfo_RequestsAreQueued) {
  base::RunLoop run_loop;
  const char kLang1[] = "en-us";
  const char kLang2[] = "fr-fr";
  PackResult result1;
  result1.pack_state = PackResult::StatusCode::kInstalled;
  result1.operation_error = PackResult::ErrorCode::kNone;
  result1.language_code = kLang1;
  PackResult result2;
  result2.pack_state = PackResult::StatusCode::kNotInstalled;
  result2.operation_error = PackResult::ErrorCode::kNone;
  result2.language_code = kLang2;
  handler_ = CreateHandler();

  // Send two info requests. Only the first should be processed.
  GetPackStateCallback callback1;
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(language, kLang1);
            callback1 = std::move(callback);
          });
  GetVoicePackInfo(kLang1);
  GetVoicePackInfo(kLang2);

  // After we get the result from the first request, then send the second one.
  GetPackStateCallback callback2;
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(language, kLang2);
            callback2 = std::move(callback);
          });
  std::move(callback1).Run(result1);

  EXPECT_CALL(page_, OnGetVoicePackInfo)
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang1, info->language);
        EXPECT_EQ(InstallationState::kInstalled,
                  info->pack_state->get_installation_state());
      })
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang2, info->language);
        EXPECT_EQ(InstallationState::kNotInstalled,
                  info->pack_state->get_installation_state());
        run_loop.Quit();
      });
  std::move(callback2).Run(result2);

  run_loop.Run();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       InstallVoicePack_RequestsAreQueued) {
  base::RunLoop run_loop;
  const char kLang1[] = "en-us";
  const char kLang2[] = "fr-fr";
  PackResult result1;
  result1.pack_state = PackResult::StatusCode::kInstalled;
  result1.operation_error = PackResult::ErrorCode::kNone;
  result1.language_code = kLang1;
  PackResult result2;
  result2.pack_state = PackResult::StatusCode::kNotInstalled;
  result2.operation_error = PackResult::ErrorCode::kNone;
  result2.language_code = kLang2;
  handler_ = CreateHandler();

  // Send two requests. Only the first install request should be processed.
  OnInstallCompleteCallback installCallback;
  GetPackStateCallback infoCallback;
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInstall)
      .WillOnce(
          [&](const std::string& language, OnInstallCompleteCallback callback) {
            EXPECT_EQ(language, kLang1);
            installCallback = std::move(callback);
          });
  InstallVoicePack(kLang1);
  InstallVoicePack(kLang2);

  // After getting the install callback, we first request info for that
  // language, and that request should go through right away.
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(language, kLang1);
            infoCallback = std::move(callback);
          });
  std::move(installCallback).Run(result1);

  // After getting the info callback, move to the next language in the queue.
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInstall)
      .WillOnce(
          [&](const std::string& language, OnInstallCompleteCallback callback) {
            EXPECT_EQ(language, kLang2);
            installCallback = std::move(callback);
          });
  std::move(infoCallback).Run(result1);

  // After receiving the install callback for lang2, we should request the
  // status for that.
  EXPECT_CALL(*extension_wrapper_ptr_, RequestLanguageInfo)
      .WillOnce(
          [&](const std::string& language, GetPackStateCallback callback) {
            EXPECT_EQ(language, kLang2);
            infoCallback = std::move(callback);
          });
  std::move(installCallback).Run(result2);

  EXPECT_CALL(page_, OnGetVoicePackInfo)
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang1, info->language);
        EXPECT_EQ(InstallationState::kInstalled,
                  info->pack_state->get_installation_state());
      })
      .WillOnce([&](read_anything::mojom::VoicePackInfoPtr info) {
        EXPECT_EQ(kLang2, info->language);
        EXPECT_EQ(InstallationState::kNotInstalled,
                  info->pack_state->get_installation_state());
        run_loop.Quit();
      });
  std::move(infoCallback).Run(result2);

  run_loop.Run();
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest, OnTabWillDetach) {
  handler_ = CreateHandler();

  OnTabWillDetach();
  EXPECT_CALL(page_, OnTabWillDetach).Times(1);
  EXPECT_CALL(page_, OnReadingModeHidden).Times(0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnTabWillDetach_SendsOnce) {
  handler_ = CreateHandler();

  OnTabWillDetach();
  OnTabWillDetach();
  OnTabWillDetach();
  EXPECT_CALL(page_, OnTabWillDetach).Times(1);
  EXPECT_CALL(page_, OnReadingModeHidden).Times(0);
}
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnTabWillDetach_ResetsAudio) {
  handler_ = CreateHandler();
  handler_->OnReadAloudAudioStateChange(true);

  OnTabWillDetach();

  EXPECT_TRUE(base::test::RunUntil([&]() { return !HasAudio(); }));
  ASSERT_FALSE(HasAudio());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Activate_OnCloseReadingMode_NotifiesPage) {
  handler_ = CreateHandler();
  auto* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  ReadAnythingContentsWrapper web_ui = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);
  Activate(true);
  page_.receiver_.FlushForTesting();
  // A closing side panel returns the WebUI before the session ends.
  controller->TransferWebUiOwnership(
      std::move(web_ui), ReadAnythingController::WebUiOwner::kSidePanel);

  EXPECT_CALL(page_, OnReadingModeHidden(
                         true, ReadAnythingController::WebUiOwner::kController))
      .Times(1);
  Activate(false);
  page_.receiver_.FlushForTesting();
}

// TODO(crbug.com/474702670): high failure rates on Mac bots.
// Activate_OnCloseReadingMode_ListensForPageAck/All.1
#if BUILDFLAG(IS_MAC)
#define MAYBE_Activate_OnCloseReadingMode_ListensForPageAck \
  DISABLED_Activate_OnCloseReadingMode_ListensForPageAck
#else
#define MAYBE_Activate_OnCloseReadingMode_ListensForPageAck \
  Activate_OnCloseReadingMode_ListensForPageAck
#endif
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       MAYBE_Activate_OnCloseReadingMode_ListensForPageAck) {
  handler_ = CreateHandler();

  // Open reading mode and getting the starting web contents.
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu);
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  views::View* overlay_view =
      browser_view->GetWidget()->GetContentsView()->GetViewByID(
          VIEW_ID_READ_ANYTHING_OVERLAY);
  ASSERT_TRUE(overlay_view);
  ReadAnythingImmersiveWebView* web_view =
      static_cast<ReadAnythingImmersiveWebView*>(overlay_view->children()[0]);
  web_view->ShowUI();
  auto* original_contents = GetImmersiveWebContents();
  ASSERT_NE(original_contents, nullptr);

  // Close reading mode without acknowledging it.
  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->ack_timed_out_for_testing(); }));

  // After showing RM again, the web contents should be new
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu);
  auto* new_contents = GetImmersiveWebContents();
  ASSERT_NE(new_contents, original_contents);

  // Close reading mode again and now acknowledge it.
  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu);
  handler_->AckReadingModeHidden();
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !handler_->ack_timed_out_for_testing(); }));

  // After showing RM again, the web contents should be the same.
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kAppMenu);
  ASSERT_EQ(GetImmersiveWebContents(), new_contents);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Activate_OnDeactivateTab_NotifiesPage) {
  handler_ = CreateHandler();
  ASSERT_TRUE(embedded_test_server()->Start());

  // Store the controller since it is per-tab, and a new tab will be activated
  // below.
  auto* original_controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  // The side panel keeps the WebUI while its tab is in the background.
  ReadAnythingContentsWrapper web_ui =
      original_controller->GetOrCreateWebUIWrapper(
          ReadAnythingController::WebUiOwner::kSidePanel);

  // Open a new tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  EXPECT_CALL(page_, OnReadingModeHidden(
                         false, ReadAnythingController::WebUiOwner::kSidePanel))
      .Times(1);
  // Indicate the original tab is now hidden.
  original_controller->OnEntryHidden();
  page_.receiver_.FlushForTesting();

  ASSERT_FALSE(original_controller->tab()->IsActivated());
  ASSERT_NE(original_controller,
            ReadAnythingController::From(browser()->GetActiveTabInterface()));

  original_controller->TransferWebUiOwnership(
      std::move(web_ui), ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Activate_OnActivateTab_DoesNotNotifyPage) {
  handler_ = CreateHandler();

  Activate(true);
  EXPECT_CALL(page_, OnReadingModeHidden).Times(0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnDistillationStatus_AfterOmniboxOpen_LogsResultOnce) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kReadAnythingOmniboxChip;
  Activate(true, &trigger);

  // A still running distillation has no result yet, so it isn't logged.
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kStillRunning, 10);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.DistillationStatusAfterOmnibox", 0);

  // The result is only logged once per omnibox open, even after closing.
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kSuccess, 3001);
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kFailure, 3002);
  Activate(false);
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kFailure, 3003);

  // The result is still logged if Reading Mode is closed before it arrives.
  Activate(true, &trigger);
  Activate(false);
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kSuccess, 20);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.DistillationStatusAfterOmnibox",
      read_anything::mojom::DistillationStatus::kSuccess, 2);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", 2);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", 3001, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", 20, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnDistillationStatus_AfterOtherOpenTrigger_DoesNotLog) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kReadAnythingContextMenu;
  Activate(true, &trigger);

  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kSuccess, 3001);

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.DistillationStatusAfterOmnibox", 0);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       CreationUpdatesMutingState) {
  handler_ = CreateHandler();
  EXPECT_CALL(page_, OnTabMuteStateChange(_)).Times(1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       DidUpdateAudioMutingState) {
  handler_ = CreateHandler();

  handler_->DidUpdateAudioMutingState(true);
  EXPECT_CALL(page_, OnTabMuteStateChange(true)).Times(1);
  handler_->DidUpdateAudioMutingState(false);
  EXPECT_CALL(page_, OnTabMuteStateChange(false)).Times(2);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnReadAloudAudioStateChange) {
  handler_ = CreateHandler();

  ASSERT_FALSE(HasAudio());
  handler_->OnReadAloudAudioStateChange(true);
  ASSERT_TRUE(HasAudio());

  handler_->OnReadAloudAudioStateChange(false);

  EXPECT_TRUE(base::test::RunUntil([&]() { return !HasAudio(); }));
  ASSERT_FALSE(HasAudio());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    OnDistillationStateChanged_EmptyContentTogglesPresentation) {
  handler_ = CreateHandler();
  ReadAnythingController* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);

  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);

  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    OnDistillationStateChanged_WithContentDoesNotTogglePresentation) {
  handler_ = CreateHandler();
  ReadAnythingController* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);

  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  EXPECT_EQ(controller->GetWebUiOwner(),
            ReadAnythingController::WebUiOwner::kImmersiveOverlay);
}

class ReadAnythingUntrustedPageHandlerTranslateEntryPointTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerTranslateEntryPointTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingTranslateEntryPoint}) {}
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTranslateEntryPointTest,
                       OnTranslationRequested_TranslatesMainPage) {
  // Navigate to a simple page and set up the handler.
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  translate::TranslateManager::SetIgnoreMissingKeyForTesting(true);

  handler_ = CreateHandler();
  TranslateController* controller = TranslateController::From(browser());
  EXPECT_TRUE(!controller || !controller->GetTranslateBubble());

  OnTranslationRequested();

  // Translation is requested on the tab, which also covers the reading mode
  // content. See ContentTranslateDriver::GetTranslateAgents().
  ChromeTranslateClient* main_translate_client = GetChromeTranslateClient();
  ASSERT_NE(main_translate_client, nullptr);
  EXPECT_TRUE(main_translate_client->GetLanguageState().translate_enabled());

  // The side panel's WebContents is not itself a translation target, so it has
  // no ChromeTranslateClient of its own.
  EXPECT_EQ(ChromeTranslateClient::FromWebContents(web_contents_.get()),
            nullptr);

  controller = TranslateController::From(browser());
  ASSERT_NE(controller, nullptr);
  EXPECT_NE(controller->GetTranslateBubble(), nullptr);
}

class ReadAnythingUntrustedPageHandlerSendFeedbackTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  ReadAnythingUntrustedPageHandlerSendFeedbackTest()
      : ReadAnythingUntrustedPageHandlerTest(
            /*enabled_features=*/{features::kReadAnythingSendFeedback},
            /*disabled_features=*/{features::kFeedbackDisabledDialog}) {}
#else
  ReadAnythingUntrustedPageHandlerSendFeedbackTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingSendFeedback}) {}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
  const std::string* FindExtraDiagnostics(const base::ListValue& sys_info) {
    auto it = std::ranges::find_if(sys_info, [](const base::Value& entry) {
      const base::DictValue* dict = entry.GetIfDict();
      const std::string* key = dict ? dict->FindString("key") : nullptr;
      return key && *key == "EXTRA_DIAGNOSTICS";
    });
    return it != sys_info.end() ? it->GetDict().FindString("value") : nullptr;
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerSendFeedbackTest,
                       OnSendFeedback_RecordsFeedbackSource) {
  base::HistogramTester histogram_tester;
  SetUpHandler();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Without transient user activation, OnSendFeedback should be ignored.
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  handler_remote_->OnSendFeedback();
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectTotalCount("Feedback.RequestSource", 0);

  // With transient user activation, OnSendFeedback should open feedback.
  GrantUserActivation(rfh);
  handler_remote_->OnSendFeedback();
  handler_remote_.FlushForTesting();

  histogram_tester.ExpectUniqueSample("Feedback.RequestSource",
                                      feedback::kFeedbackSourceReadingMode, 1);
}

#if !BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerSendFeedbackTest,
                       OnSendFeedback_AttachesReadingModeMetadata) {
  SetUpHandler();
  read_anything::ReadAnythingEntryPointController::ShowUI(
      browser(), ReadAnythingOpenTrigger::kOmniboxChip);
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  const std::string expected_font = "Serif";
  const double expected_font_scale = 1.5;
  const auto expected_color = read_anything::mojom::Colors::kDark;
  const auto expected_line_spacing =
      read_anything::mojom::LineSpacing::kVeryLoose;
  const auto expected_letter_spacing =
      read_anything::mojom::LetterSpacing::kWide;
  const bool expected_links_enabled = false;
  const bool expected_images_enabled = false;
  const auto expected_line_focus = read_anything::mojom::LineFocus::kLineStatic;
  const double expected_speech_rate = 1.5;
  const auto expected_highlight_granularity =
      read_anything::mojom::HighlightGranularity::kWord;
  const auto expected_distillation_state = read_anything::mojom::
      ReadAnythingDistillationState::kDistillationWithContent;

  OnFontChange(expected_font);
  OnFontSizeChange(expected_font_scale);
  OnColorChange(expected_color);
  OnLineSpaceChange(expected_line_spacing);
  OnLetterSpaceChange(expected_letter_spacing);
  OnLinksEnabledChanged(expected_links_enabled);
  OnImagesEnabledChanged(expected_images_enabled);
  handler_->OnLineFocusChanged(expected_line_focus, expected_line_focus);
  OnSpeechRateChange(expected_speech_rate);
  OnHighlightGranularityChanged(expected_highlight_granularity);
  handler_->OnDistillationStateChanged(expected_distillation_state);

  GrantUserActivation(rfh);
  handler_->OnSendFeedback();

  ASSERT_NE(FeedbackDialog::GetInstanceForTest(), nullptr);
  base::DictValue dialog_args = base::test::ParseJsonDict(
      FeedbackDialog::GetInstanceForTest()->GetDialogArgs());
  EXPECT_EQ(*dialog_args.FindString("categoryTag"), "reading_mode");

  const base::ListValue* sys_info = dialog_args.FindList("systemInformation");
  ASSERT_NE(sys_info, nullptr);

  const std::string* extra_diagnostics_str = FindExtraDiagnostics(*sys_info);
  ASSERT_NE(extra_diagnostics_str, nullptr);

  base::DictValue diagnostics =
      base::test::ParseJsonDict(*extra_diagnostics_str);
  EXPECT_EQ(diagnostics.FindInt("presentation_state"),
            std::to_underlying(
                ReadAnythingController::WebUiOwner::kImmersiveOverlay));
  EXPECT_EQ(diagnostics.FindInt("distillation_state"),
            std::to_underlying(expected_distillation_state));
  EXPECT_EQ(diagnostics.FindBool("is_pdf"), false);
  EXPECT_EQ(*diagnostics.FindString("font_name"), expected_font);
  EXPECT_EQ(diagnostics.FindDouble("font_scale"), expected_font_scale);
  EXPECT_EQ(diagnostics.FindInt("color_theme"),
            std::to_underlying(expected_color));
  EXPECT_EQ(diagnostics.FindInt("line_spacing"),
            std::to_underlying(expected_line_spacing));
  EXPECT_EQ(diagnostics.FindInt("letter_spacing"),
            std::to_underlying(expected_letter_spacing));
  EXPECT_EQ(diagnostics.FindBool("links_enabled"), expected_links_enabled);
  EXPECT_EQ(diagnostics.FindBool("images_enabled"), expected_images_enabled);
  EXPECT_EQ(diagnostics.FindInt("line_focus"),
            std::to_underlying(expected_line_focus));
  EXPECT_EQ(diagnostics.FindDouble("speech_rate"), expected_speech_rate);
  EXPECT_EQ(diagnostics.FindInt("highlight_granularity"),
            std::to_underlying(expected_highlight_granularity));
  EXPECT_EQ(diagnostics.FindInt("tts_engine_state"),
            std::to_underlying(EngineInstallationState::kUnknown));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerSendFeedbackTest,
                       OnSendFeedback_IgnoresWhenCannotShowFeedback) {
  base::HistogramTester histogram_tester;
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed,
                                                  false);
  SetUpHandler();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  GrantUserActivation(rfh);
  handler_remote_->OnSendFeedback();
  handler_remote_.FlushForTesting();

  histogram_tester.ExpectTotalCount("Feedback.RequestSource", 0);
  histogram_tester.ExpectTotalCount("Feedback.NotAllowed.RequestSource", 0);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerSendFeedbackTest,
                       OnSendFeedback_IgnoresWhenTabNotActive) {
  base::HistogramTester histogram_tester;
  SetUpHandler();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Open a new foreground tab so the handler's tab is no longer active.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  GrantUserActivation(rfh);
  handler_remote_->OnSendFeedback();
  handler_remote_.FlushForTesting();

  histogram_tester.ExpectTotalCount("Feedback.RequestSource", 0);
}

class ReadAnythingUntrustedPageHandlerSendFeedbackDisabledTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerSendFeedbackDisabledTest()
      : ReadAnythingUntrustedPageHandlerTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{features::kReadAnythingSendFeedback}) {}
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerSendFeedbackDisabledTest,
                       OnSendFeedback_ReportsBadMessageWhenFlagDisabled) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();

  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote_->OnSendFeedback();
  EXPECT_EQ("Send feedback entry point not enabled",
            bad_message_observer.WaitForBadMessage());
  histogram_tester.ExpectTotalCount("Feedback.RequestSource", 0);
}

class ReadAnythingUntrustedPageHandlerPdfTranslationStateTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerPdfTranslationStateTest()
      : ReadAnythingUntrustedPageHandlerTest({translate::kEnableTranslatePdf}) {
  }

 protected:
  ReadAnythingUntrustedPageHandlerPdfTranslationStateTest(
      std::vector<base::test::FeatureRef> enabled_features,
      std::vector<base::test::FeatureRef> disabled_features)
      : ReadAnythingUntrustedPageHandlerTest(std::move(enabled_features),
                                             std::move(disabled_features)) {}

  translate::LanguageState* GetLanguageState(content::WebContents* contents) {
    return ChromeTranslateClient::FromWebContents(contents)
        ->GetTranslateManager()
        ->GetLanguageState();
  }

  translate::LanguageState* GetTabLanguageState() {
    return GetLanguageState(GetReadAnythingWebContents());
  }

  // Makes the language state of `contents` report that it's translated.
  void Translate(content::WebContents* contents) {
    translate::LanguageState* language_state = GetLanguageState(contents);
    language_state->LanguageDetermined(
        "fr", /*page_level_translation_criteria_met=*/true);
    language_state->SetCurrentLanguage("en");
  }

  // Makes the tab's language state report that the tab is translated.
  void TranslateTab() { Translate(GetReadAnythingWebContents()); }

  // Makes the tab's translate driver report that a translation finished with
  // `error`, as it does when the translate agents report the result.
  void FinishTabTranslation(translate::TranslateErrors error) {
    ChromeTranslateClient::FromWebContents(GetReadAnythingWebContents())
        ->translate_driver()
        ->OnPageTranslated(/*cancelled=*/false, "fr", "en", error);
  }

  // Dispatches the messages sent to `page_` so far, then verifies and clears
  // its expectations.
  void FlushAndVerifyPage() {
    page_.receiver_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&page_);
  }
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       OnHandlerConstructed_SendsNotTranslated) {
  EXPECT_CALL(page_, OnTranslationStateChanged(false)).Times(1);

  handler_ = CreateHandler();
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       OnHandlerConstructed_TabTranslated_SendsTranslated) {
  TranslateTab();
  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);

  handler_ = CreateHandler();
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabTranslationStateChanged_SendsTranslationState) {
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);
  TranslateTab();
  FlushAndVerifyPage();

  // Reverting to the original language, e.g. via "Show original".
  EXPECT_CALL(page_, OnTranslationStateChanged(false)).Times(1);
  GetTabLanguageState()->SetCurrentLanguage("fr");
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabTranslationFailed_SendsTranslationFailed) {
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  EXPECT_CALL(page_, OnTranslationFailed()).Times(1);
  EXPECT_CALL(page_, OnTranslationStateChanged).Times(0);
  FinishTabTranslation(translate::TranslateErrors::TRANSLATION_ERROR);
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabTranslationSucceeded_DoesNotSendTranslationFailed) {
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  EXPECT_CALL(page_, OnTranslationFailed()).Times(0);
  // Reported both when the page becomes translated and when the translation
  // finishes.
  EXPECT_CALL(page_, OnTranslationStateChanged(true))
      .Times(testing::AtLeast(1));
  FinishTabTranslation(translate::TranslateErrors::NONE);
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabRetranslationSucceeded_SendsTranslatedAgain) {
  TranslateTab();
  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  // Finishing a translation of an already-translated tab (e.g. after Reading
  // Mode redistills a translated PDF) still notifies the page so it exits
  // kAwaiting.
  EXPECT_CALL(page_, OnTranslationFailed()).Times(0);
  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);
  FinishTabTranslation(translate::TranslateErrors::NONE);
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabNavigatedAfterTranslation_SendsNotTranslated) {
  ASSERT_TRUE(embedded_test_server()->Start());
  TranslateTab();
  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  // Navigating resets the tab's translation state. The observation is kept, so
  // the state is only sent once.
  EXPECT_CALL(page_, OnTranslationStateChanged(false)).Times(1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  FlushAndVerifyPage();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerPdfTranslationStateTest,
                       TabDiscarded_ObservesNewContents) {
  tabs::TabInterface* tab = browser()->GetActiveTabInterface();
  handler_ = CreateHandler();
  FlushAndVerifyPage();

  // Move the tab to the background, then discard it. This replaces its contents
  // and destroys the old contents, which must no longer be observed.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_NE(browser()->GetActiveTabInterface(), tab);
  std::unique_ptr<content::WebContents> new_contents =
      content::WebContents::Create(
          content::WebContents::CreateParams(browser()->GetProfile()));
  content::WebContents* new_contents_ptr = new_contents.get();
  // The new contents isn't translated either, so the unchanged state isn't sent
  // again.
  EXPECT_CALL(page_, OnTranslationStateChanged).Times(0);
  browser()->tab_strip_model()->DiscardWebContents(tab->GetContents(),
                                                   std::move(new_contents));
  FlushAndVerifyPage();

  // The translation state of the new contents is observed.
  EXPECT_CALL(page_, OnTranslationStateChanged(true)).Times(1);
  Translate(new_contents_ptr);
  FlushAndVerifyPage();
}

class ReadAnythingUntrustedPageHandlerPdfTranslationStateDisabledTest
    : public ReadAnythingUntrustedPageHandlerPdfTranslationStateTest {
 public:
  ReadAnythingUntrustedPageHandlerPdfTranslationStateDisabledTest()
      : ReadAnythingUntrustedPageHandlerPdfTranslationStateTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{translate::kEnableTranslatePdf}) {}
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPdfTranslationStateDisabledTest,
    DoesNotSendTranslationState) {
  EXPECT_CALL(page_, OnTranslationStateChanged).Times(0);
  EXPECT_CALL(page_, OnTranslationFailed).Times(0);

  handler_ = CreateHandler();
  TranslateTab();
  FinishTabTranslation(translate::TranslateErrors::TRANSLATION_ERROR);
  FlushAndVerifyPage();
}

class FakeTranslateAgent : public translate::mojom::TranslateAgent {
 public:
  mojo::PendingRemote<translate::mojom::TranslateAgent> BindToNewRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  void TranslateFrame(const std::string& translate_script,
                      const std::string& source_lang,
                      const std::string& target_lang,
                      TranslateFrameCallback callback) override {
    translate_count_++;
    std::move(callback).Run(/*cancelled=*/false, source_lang, target_lang,
                            translate::TranslateErrors::NONE);
  }

  void RevertTranslation() override { revert_count_++; }

#if BUILDFLAG(ENABLE_PDF)
  void PdfPageCaptured(const std::u16string& contents,
                       const std::string& pdf_lang,
                       const GURL& url) override {}
#endif

  void FlushForTesting() { receiver_.FlushForTesting(); }

  int translate_count() const { return translate_count_; }
  int revert_count() const { return revert_count_; }
  void ResetCounts() {
    translate_count_ = 0;
    revert_count_ = 0;
  }

 private:
  int translate_count_ = 0;
  int revert_count_ = 0;
  mojo::Receiver<translate::mojom::TranslateAgent> receiver_{this};
};

class ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingTranslateEntryPoint,
             translate::kEnableTranslatePdf}) {}

  void TearDownOnMainThread() override {
    translate::TranslateDownloadManager::GetInstance()->ResetForTesting();
    ReadAnythingUntrustedPageHandlerTest::TearDownOnMainThread();
  }

 protected:
  // Loads a PDF in the tab, registers a side panel translate agent with the
  // tab's driver, creates the handler, and sets pending translation languages
  // on the tab's language state. Returns the language state.
  translate::LanguageState* LoadPdfWithPendingTranslation() {
    EXPECT_TRUE(embedded_test_server()->Start());
    // Load a PDF so IsPdfTranslation() returns true.
    EXPECT_TRUE(LoadPdf(embedded_test_server()->GetURL("/pdf/test.pdf")));

    ChromeTranslateClient* chrome_translate_client = GetChromeTranslateClient();
    EXPECT_NE(chrome_translate_client, nullptr);
    if (!chrome_translate_client) {
      return nullptr;
    }

    // Reading Mode's page isn't loaded in these tests, so register a side panel
    // agent so that ContentTranslateDriver::MaybeTriggerPendingPdfTranslation()
    // can translate.
    translate::LanguageDetectionDetails side_panel_details;
    side_panel_details.url =
        GURL("chrome-untrusted://read-anything-side-panel.top-chrome/");
    side_panel_details.adopted_language = "en";
    side_panel_details.is_model_reliable = true;
    chrome_translate_client->translate_driver()->RegisterPage(
        side_panel_agent_.BindToNewRemote(), side_panel_details, true);

    handler_ = CreateHandler();

    translate::LanguageState* language_state =
        chrome_translate_client->GetTranslateManager()->GetLanguageState();
    language_state->SetPendingTranslationLanguages(
        base::i18n::GetKnownLanguageTag("la"),
        base::i18n::GetKnownLanguageTag("en"));

    // Verify that they are initially set.
    EXPECT_TRUE(language_state->pending_source_language().has_value());
    EXPECT_TRUE(language_state->pending_target_language().has_value());
    return language_state;
  }

  // Loads a PDF, translates it once via Reading Mode, and resets the fake
  // translate agent's counters.
  void LoadTranslatedPdf() {
    translate::TranslateDownloadManager::GetInstance()->set_url_loader_factory(
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_));
    test_url_loader_factory_.SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& request) {
          test_url_loader_factory_.AddResponse(request.url.spec(),
                                               "dummy_script_content");
        }));

    translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
    ASSERT_TRUE(language_state);
    // Re-translating goes through TranslateManager::TranslatePage(), which
    // needs the translate script and a translatable PDF. Fetch the script up
    // front, as a real translation would have, so that the re-translation is
    // dispatched synchronously when the content is redistilled.
    language_state->set_pdf_translatability_status(
        translate::LanguageState::PdfTranslatabilityStatus::kTranslatable);
    base::test::TestFuture<bool> script_fetched;
    translate::TranslateDownloadManager::GetInstance()->script()->Request(
        script_fetched.GetCallback(), /*is_incognito=*/false,
        browser()->GetProfile()->GetPrefs());
    ASSERT_TRUE(script_fetched.Get());

    Activate(true);
    handler_->OnDistillationStateChanged(
        read_anything::mojom::ReadAnythingDistillationState::
            kDistillationWithContent);
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return language_state->IsPageTranslated(); }));
    side_panel_agent_.FlushForTesting();
    side_panel_agent_.ResetCounts();
  }

  network::TestURLLoaderFactory test_url_loader_factory_;
  FakeTranslateAgent side_panel_agent_;
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    DistilledWithContent_AfterShown_TriggersTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);

  // The content isn't distilled yet, so the translation isn't triggered.
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);
  EXPECT_TRUE(language_state->pending_source_language().has_value());
  EXPECT_TRUE(language_state->pending_target_language().has_value());

  // Once the content is distilled, the translation is triggered, which clears
  // the pending languages.
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  EXPECT_FALSE(language_state->pending_source_language().has_value());
  EXPECT_FALSE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    DistilledEmpty_DoesNotTriggerTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);

  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::kDistillationEmpty);

  EXPECT_TRUE(language_state->pending_source_language().has_value());
  EXPECT_TRUE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    DistilledWithContent_AfterTabSwitch_TriggersTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);

  // Switching tabs away and back before the content is distilled shows Reading
  // Mode again with a different trigger.
  Activate(false);
  trigger = SidePanelOpenTrigger::kTabChanged;
  Activate(true, &trigger);

  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  EXPECT_FALSE(language_state->pending_source_language().has_value());
  EXPECT_FALSE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    Shown_AlreadyDistilled_TriggersTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);

  // The content is distilled before the translation is requested, e.g. while
  // Reading Mode was open earlier on this page.
  language_state->ClearPendingTranslationLanguages();
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  // Requesting the translation leaves it pending until Reading Mode is shown.
  language_state->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("la"),
      base::i18n::GetKnownLanguageTag("en"));

  // The distillation state won't change again, so showing Reading Mode
  // triggers the translation.
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);
  EXPECT_FALSE(language_state->pending_source_language().has_value());
  EXPECT_FALSE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    Transitioned_AlreadyDistilled_TriggersTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);

  // Reading Mode is shown, and its content distilled, before the translation
  // is requested.
  language_state->ClearPendingTranslationLanguages();
  Activate(true);
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  page_.receiver_.FlushForTesting();
  language_state->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("la"),
      base::i18n::GetKnownLanguageTag("en"));

  // Requesting it moves Reading Mode to the other presentation. The page gets
  // the trigger, which keeps the content behind the loading screen, and the
  // already distilled content is translated.
  EXPECT_CALL(page_, OnPresentationTransitioned(
                         ReadAnythingOpenTrigger::kPdfTranslation, _));
  handler_->OnPresentationTransitioned(
      ReadAnythingOpenTrigger::kPdfTranslation);
  EXPECT_FALSE(language_state->pending_source_language().has_value());
  EXPECT_FALSE(language_state->pending_target_language().has_value());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    Shown_DistilledBeforePageChanged_WaitsForNewDistillation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);

  // The previous page's content was distilled, e.g. while Reading Mode was
  // open on it earlier.
  language_state->ClearPendingTranslationLanguages();
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  // The page changes, and a translation is requested on the new page.
  handler_->OnActiveAXTreeIDChanged();
  language_state->SetPendingTranslationLanguages(
      base::i18n::GetKnownLanguageTag("la"),
      base::i18n::GetKnownLanguageTag("en"));

  // The previous page's distillation doesn't apply to the new page, so showing
  // Reading Mode doesn't trigger the translation yet.
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);
  EXPECT_TRUE(language_state->pending_source_language().has_value());
  EXPECT_TRUE(language_state->pending_target_language().has_value());

  // Once the new page's content is distilled, the translation is triggered.
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);
  EXPECT_FALSE(language_state->pending_source_language().has_value());
  EXPECT_FALSE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    DistillationStatusSuccess_DoesNotTriggerTranslation) {
  translate::LanguageState* language_state = LoadPdfWithPendingTranslation();
  ASSERT_TRUE(language_state);
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kPdfTranslation;
  Activate(true, &trigger);

  // The distillation status is only a metric signal, so it doesn't trigger
  // the translation.
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kSuccess, 100);

  EXPECT_TRUE(language_state->pending_source_language().has_value());
  EXPECT_TRUE(language_state->pending_target_language().has_value());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    DistilledWithContent_AlreadyTranslated_RetranslatesPdf) {
  LoadTranslatedPdf();

  // Redistilling a translated PDF (e.g. after rotating it) re-translates the
  // newly drawn content in Reading Mode.
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationInProgress);
  handler_->OnDistillationStateChanged(
      read_anything::mojom::ReadAnythingDistillationState::
          kDistillationWithContent);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return side_panel_agent_.translate_count() == 1; }));
  side_panel_agent_.FlushForTesting();
  EXPECT_EQ(1, side_panel_agent_.revert_count());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerPendingPdfTranslationTest,
    ShownAndTransitioned_AlreadyTranslated_DoesNotRetranslatePdf) {
  LoadTranslatedPdf();

  // Switching tabs away and back does not redraw Reading Mode's DOM, so it
  // should not revert or re-translate the PDF.
  Activate(false);
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kTabChanged;
  Activate(true, &trigger);

  // Toggling between side panel and immersive mode also preserves the DOM and
  // should not re-translate.
  handler_->OnPresentationTransitioned(
      ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton);

  base::RunLoop().RunUntilIdle();
  side_panel_agent_.FlushForTesting();
  EXPECT_EQ(0, side_panel_agent_.revert_count());
  EXPECT_EQ(0, side_panel_agent_.translate_count());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnActiveAXTreeIDChanged_ResetsWaitingForPdfFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);
  handler_ = CreateHandler();
  page_.receiver_.FlushForTesting();

  // Crash the PDF content frame's process, so the page is identified as a PDF
  // that is still waiting for its content frame.
  CrashRenderFrame(pdf_rfh);

  // Verify that navigating to a normal page correctly resets the PDF waiting
  // state. If the state isn't reset, we would return early and be stuck in a
  // waiting state.
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(_, _, /*is_pdf=*/false)).Times(1);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), GURL("about:blank")));
}

// TODO(crbug.com/571979322): Remove this fixture and its tests once
// kReadAnythingDistillerRefactor is fully launched and the legacy path is
// removed.
class ReadAnythingUntrustedPageHandlerDistillerTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerDistillerTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingWithReadability},
            {features::kReadAnythingDistillerRefactor}) {}
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerTest,
                       NavigateToPdfAfterHandlerCreated_NotifiesOfPdfChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // Regression test for crbug.com/487308693. RM receives 3 sequential signals
  // about the current page when it's a pdf.
  // 1) Page is not a pdf
  // 2) Page is a pdf but the frame is not loaded
  // 3) Page is a pdf with the frame loaded
  // OnReadabilityDistillationStateChanged should only be called on non-pdfs.
  // Previously we were calling it in step 2 above, but we know it's a pdf at
  // that point, so we shouldn't be. Now, Chrome
  // detects the PDF frame immediately via MimeHandlerStreamManager which
  // triggers an early return in `OnActiveAXTreeIDChanged`, bypassing the
  // Readability distillation block entirely. The 2 expected calls come solely
  // from the initial test setup on `about:blank` (once for
  // kDistillationInProgress, once for kDistillationEmpty).
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(2);

  ASSERT_TRUE(LoadPdf(embedded_test_server()->GetURL("/pdf/test.pdf")));
  page_.receiver_.FlushForTesting();
}

// TODO(crbug.com/531483974): Failing on ChromiumOS Msan.
#if BUILDFLAG(IS_CHROMEOS) && defined(MEMORY_SANITIZER)
#define MAYBE_DistillationPopulatesContent DISABLED_DistillationPopulatesContent
#else
#define MAYBE_DistillationPopulatesContent DistillationPopulatesContent
#endif
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerTest,
                       MAYBE_DistillationPopulatesContent) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // Navigation automatically triggers OnActiveAXTreeIDChanged and starts
  // distillation.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_title().has_value(); }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_content().has_value(); }));

  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromTreeChangedToDistillationComplete",
      1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerTest,
                       RecordNonHttpDistillationAttempt) {
  const std::string_view histogram =
      "Accessibility.ReadAnything.DistillationScheme";
  base::HistogramTester histogram_tester;

  histogram_tester.ExpectTotalCount(histogram, 0);

  ASSERT_TRUE(embedded_test_server()->Start());

  // It will start at about/blank.
  handler_ = CreateHandler();

  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kAbout, 1);

  // Http/https.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  histogram_tester.ExpectBucketCount(
      histogram, ReadAnythingDistillationScheme::kHttpOrHttps, 1);

  // Data.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("data:text/html,<html><body>Main content</body></html>"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kData, 1);

  // File.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), content::GetTestUrl(".", "simple_page.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kFile, 1);

  // Blob.
  // new Blob(["This is a test for Reading Mode."], {type: 'text/plain'});
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("blob:null/5e556357-49b2-4749-b18d-1bd57a1be47f"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kBlob, 1);

  // Extension.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("chrome-extension://test/options.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));

  histogram_tester.ExpectBucketCount(
      histogram, ReadAnythingDistillationScheme::kExtension, 1);

  histogram_tester.ExpectTotalCount(histogram, 6);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    Activate_ListenTrigger_CallsReadingModeShownWithListenTrigger) {
  handler_ = CreateHandler();
  page_.receiver_.FlushForTesting();

  EXPECT_CALL(page_,
              OnReadingModeShown(read_anything::mojom::ReadAnythingOpenTrigger::
                                     kListenToThisPageContextMenu,
                                 _))
      .Times(1);

  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    Activate_OtherTrigger_CallsReadingModeShownWithOtherTrigger) {
  handler_ = CreateHandler();
  page_.receiver_.FlushForTesting();
  auto* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  // The side panel takes the WebUI before Reading Mode is shown in it.
  ReadAnythingContentsWrapper web_ui = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);

  EXPECT_CALL(
      page_, OnReadingModeShown(ReadAnythingOpenTrigger::kOmniboxChip,
                                ReadAnythingController::WebUiOwner::kSidePanel))
      .Times(1);

  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kReadAnythingOmniboxChip;
  Activate(true, &trigger);
  page_.receiver_.FlushForTesting();

  controller->TransferWebUiOwnership(
      std::move(web_ui), ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnPresentationTransitioned_SendsStateWithTrigger) {
  handler_ = CreateHandler();
  auto* controller =
      ReadAnythingController::From(browser()->GetActiveTabInterface());
  Activate(true);
  page_.receiver_.FlushForTesting();
  // The other host takes the WebUI when the session moves to it.
  ReadAnythingContentsWrapper web_ui = controller->GetOrCreateWebUIWrapper(
      ReadAnythingController::WebUiOwner::kSidePanel);

  // The session moves to the other presentation without being hidden or
  // shown again.
  EXPECT_CALL(page_, OnReadingModeHidden).Times(0);
  EXPECT_CALL(page_, OnReadingModeShown).Times(0);
  EXPECT_CALL(page_, OnPresentationTransitioned(
                         ReadAnythingOpenTrigger::kAppMenu,
                         ReadAnythingController::WebUiOwner::kSidePanel))
      .Times(1);
  handler_->OnPresentationTransitioned(ReadAnythingOpenTrigger::kAppMenu);
  page_.receiver_.FlushForTesting();

  controller->TransferWebUiOwnership(
      std::move(web_ui), ReadAnythingController::WebUiOwner::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       ListenToThisPage_Transitioned_WaitsForAudio) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);

  // Switching presentations before the audio starts keeps waiting for it.
  handler_->OnPresentationTransitioned(
      ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton);
  handler_->OnReadAloudAudioStateChange(true);
  handler_->RecordListenToThisPagePlaybackMetricForTesting(
      /*successful_playback=*/true);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      true, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    OnDistillationStatus_AfterOmniboxOpenAndTransition_LogsResult) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger = SidePanelOpenTrigger::kReadAnythingOmniboxChip;
  Activate(true, &trigger);

  // Switching presentations keeps the omnibox open, so its result is still
  // recorded.
  handler_->OnPresentationTransitioned(
      ReadAnythingOpenTrigger::kReadAnythingTogglePresentationButton);
  handler_->OnDistillationStatus(
      read_anything::mojom::DistillationStatus::kSuccess, 100);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.DistillationStatusAfterOmnibox",
      read_anything::mojom::DistillationStatus::kSuccess, 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.WordsDistilledAfterOmnibox", 100, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    ListenToThisPage_AudioStartsWithin5SecondsAndSustained_LogsTrue) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);

  // Phase 1: Audio starts before timeout.
  handler_->OnReadAloudAudioStateChange(true);

  // Metric is not logged immediately; waiting for sustained 2s playback.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      0);

  // Phase 2: Sustained timer expires (simulating 2 seconds continuous
  // playback).
  handler_->RecordListenToThisPagePlaybackMetricForTesting(
      /*successful_playback=*/true);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      true, 1);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    ListenToThisPage_AudioStartsWithin5Seconds_NotSustained_LogsFalse) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);

  // Phase 1: Audio starts.
  handler_->OnReadAloudAudioStateChange(true);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      0);

  // Phase 2: Audio stops before 2 seconds sustained duration.
  handler_->OnReadAloudAudioStateChange(false);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      false, 1);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerTest,
    ListenToThisPage_AudioStartsAfterTimeout_LogsFalseAndIgnoresLateAudio) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);

  // Simulate timeout (5 seconds elapsed without audio playback).
  handler_->RecordListenToThisPagePlaybackMetricForTesting(
      /*successful_playback=*/false);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      false, 1);

  // Late audio arrives after timeout has concluded.
  handler_->OnReadAloudAudioStateChange(true);

  // Verifies that late audio does not log a redundant true sample.
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       ListenToThisPage_ClosedBeforeAudioStarts_LogsFalse) {
  base::HistogramTester histogram_tester;
  handler_ = CreateHandler();
  SidePanelOpenTrigger trigger =
      SidePanelOpenTrigger::kReadAnythingListenToThisPageContextMenu;
  Activate(true, &trigger);

  // User closes reading mode before audio begins.
  Activate(false);

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.ListenToThisPage."
      "AudioPlaybackStartedWithin5Seconds",
      false, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerTest,
                       RequestReadabilityDistillation_TriggersDistillation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Wait for the initial distillation triggered by navigation to complete.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_content().has_value(); }));

  // Setup expectations for RequestReadabilityDistillation.
  base::RunLoop run_loop;
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged(
                         read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationInProgress))
      .Times(testing::AtLeast(1));
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged(
                         read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationWithContent))
      .WillOnce([&]() { run_loop.Quit(); });

  base::HistogramTester histogram_tester;

  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, base::DoNothing());
  run_loop.Run();

  // After distillation by RequestReadabilityDistillation, ensure the
  // tree-changed distillation latency metric isn't logged as it should only be
  // triggered by ActiveTreeIdChanged events.
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromTreeChangedToDistillationComplete",
      0);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerTest,
    RequestReadabilityDistillation_LegacyPathSendsContentToPage) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Wait for the initial distillation triggered by navigation to complete.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_content().has_value(); }));

  // The distilled content still reaches the renderer through UpdateContent,
  // even though the request itself discards the callback.
  base::RunLoop run_loop;
  std::string received_title;
  std::string received_content;
  EXPECT_CALL(page_, UpdateContent(testing::_, testing::_))
      .WillOnce([&](const std::string& title, const std::string& content) {
        received_title = title;
        received_content = content;
        run_loop.Quit();
      });

  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, base::DoNothing());
  run_loop.Run();

  EXPECT_FALSE(received_title.empty());
  EXPECT_FALSE(received_content.empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerTest,
                       NavigationToGoogleDocs_ClearsCachedDistilledContent) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // Navigate to an article page and wait for distillation to complete.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_title().has_value(); }));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_content().has_value(); }));

  // Navigate to Google Docs where use_readability is false.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://docs.google.com/document/d/123")));

  // Verify that cached Readability state (title, content, and distillation
  // start time) was cleared.
  EXPECT_FALSE(handler_->readability_title().has_value());
  EXPECT_FALSE(handler_->readability_content().has_value());
  EXPECT_TRUE(
      handler_->readability_distillation_tree_change_start_time().is_null());
}

// Phrase highlighting used to force Screen2x. Verifies that Readability
// distillation still runs end to end when phrase highlighting is enabled.
// TODO(crbug.com/571979322): Remove this fixture and its tests once
// kReadAnythingDistillerRefactor is fully launched.
class ReadAnythingUntrustedPageHandlerDistillerPhraseHighlightingTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerDistillerPhraseHighlightingTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingWithReadability,
             features::kReadAnythingReadAloudPhraseHighlighting},
            {features::kReadAnythingDistillerRefactor}) {}
};

// Covers MaybeStartReadabilityDistillation and ProcessDistilledArticle, which
// previously required phrase highlighting to be disabled.
IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerPhraseHighlightingTest,
    RequestReadabilityDistillation_SendsContentToPage) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Wait for the initial distillation triggered by navigation to complete.
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return handler_->readability_content().has_value(); }));

  // The distilled content still reaches the renderer through UpdateContent,
  // even though the request itself discards the callback.
  base::RunLoop run_loop;
  std::string received_title;
  std::string received_content;
  EXPECT_CALL(page_, UpdateContent(testing::_, testing::_))
      .WillOnce([&](const std::string& title, const std::string& content) {
        received_title = title;
        received_content = content;
        run_loop.Quit();
      });

  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, base::DoNothing());
  run_loop.Run();

  EXPECT_FALSE(received_title.empty());
  EXPECT_FALSE(received_content.empty());
}

class ReadAnythingUntrustedPageHandlerDistillerRefactorTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerDistillerRefactorTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingWithReadability,
             features::kReadAnythingDistillerRefactor},
            {}) {}
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       OnActiveAXTreeIDChanged_CancelsInFlightDistillation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));

  // Start distillation and assert it is in flight: the request can only be
  // resolved by a posted task, so the callback has not run yet.
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());
  ASSERT_FALSE(future.IsReady());

  // Calling OnActiveAXTreeIDChanged immediately without yielding to the
  // message loop guarantees that the asynchronous distillation is in flight.
  OnActiveAXTreeIDChanged();

  // Verify the in-flight request was cancelled immediately: the pending
  // request resolves synchronously with kCancelled and empty content rather
  // than with stale content from the previous tree.
  ASSERT_TRUE(future.IsReady());
  auto [result, title, content] = future.Take();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kCancelled);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       RequestReadabilityDistillation_WaitingForPdfFrame) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);
  handler_ = CreateHandler();

  // Crash the PDF content frame's process, so the page is identified as a PDF
  // that is still waiting for its content frame.
  CrashRenderFrame(pdf_rfh);

  // Attempt to make a readability distillation. With the refactor, the renderer
  // owns distillation state transitions.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  // Because we are waiting for a PDF frame, the request resolves immediately
  // with kIneligible and empty content, and no distillation is started, so the
  // renderer falls back to Screen2x for the PDF.
  ASSERT_TRUE(future.IsReady());
  auto [result, title, content] = future.Take();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kIneligible);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
  EXPECT_FALSE(handler_->readability_content().has_value());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_Success_RunsCallbackWithContent) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // With the refactor, distillation state is owned by the renderer and content
  // is returned via the callback only.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  EXPECT_CALL(page_, UpdateContent).Times(0);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  EXPECT_FALSE(title.empty());
  EXPECT_FALSE(content.empty());
  page_.receiver_.FlushForTesting();
}

// Phrase highlighting used to force Screen2x. Verifies that Readability
// distillation still runs end to end when phrase highlighting is enabled.
class ReadAnythingUntrustedPageHandlerDistillerRefactorPhraseHighlightingTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerDistillerRefactorPhraseHighlightingTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingWithReadability,
             features::kReadAnythingDistillerRefactor,
             features::kReadAnythingReadAloudPhraseHighlighting},
            {}) {}
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorPhraseHighlightingTest,
    RequestReadabilityDistillation_Success_RunsCallbackWithContent) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // With the refactor, distillation state is owned by the renderer and content
  // is returned via the callback only.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  EXPECT_CALL(page_, UpdateContent).Times(0);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  EXPECT_FALSE(title.empty());
  EXPECT_FALSE(content.empty());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       TreeChangedRequest_RecordsTreeChangedLatency) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // Navigation triggers OnActiveAXTreeIDChanged(), which starts the timer and
  // leaves starting distillation to the renderer.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  ASSERT_FALSE(
      handler_->readability_distillation_tree_change_start_time().is_null());

  // Simulate the renderer reacting to the tree change.
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kTreeChanged, future.GetCallback());

  EXPECT_EQ(future.Get<0>(),
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromTreeChangedToDistillationComplete",
      1);
  // The timer is cleared once distillation completes.
  EXPECT_TRUE(
      handler_->readability_distillation_tree_change_start_time().is_null());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       RedistillRequest_DoesNotRecordTreeChangedLatency) {
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  // A tree change timer must be pending for this test to be meaningful.
  ASSERT_FALSE(
      handler_->readability_distillation_tree_change_start_time().is_null());

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  EXPECT_EQ(future.Get<0>(),
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  histogram_tester.ExpectTotalCount(
      "Accessibility.ReadAnything.TimeFromTreeChangedToDistillationComplete",
      0);
  EXPECT_TRUE(
      handler_->readability_distillation_tree_change_start_time().is_null());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_EmptyPage_RunsCallbackWithEmptyResult) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/empty.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // With the refactor, distillation state is owned by the renderer and content
  // is returned via the callback only.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  EXPECT_CALL(page_, UpdateContent).Times(0);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kEmpty);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_NonHttpUrl_RunsCallbackWithIneligibleResult) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("about:blank"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kIneligible);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_OverwrittenCallbackAbortsFirst) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future1;
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future2;

  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future1.GetCallback());
  // Immediately issue a second request, superseding the first.
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future2.GetCallback());

  auto [result1, title1, content1] = future1.Get();
  EXPECT_EQ(result1,
            read_anything::mojom::ReadabilityDistillationResult::kCancelled);
  EXPECT_TRUE(title1.empty());
  EXPECT_TRUE(content1.empty());

  auto [result2, title2, content2] = future2.Get();
  EXPECT_EQ(result2,
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  EXPECT_FALSE(title2.empty());
  EXPECT_FALSE(content2.empty());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_UnstartedRequestAbortsPrevious) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future1;
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future2;

  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future1.GetCallback());

  // Issue a second request that can't start a distillation. The first request
  // is superseded even though the second one never runs.
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableAutomation);
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future2.GetCallback());

  auto [result1, title1, content1] = future1.Get();
  EXPECT_EQ(result1,
            read_anything::mojom::ReadabilityDistillationResult::kCancelled);
  EXPECT_TRUE(title1.empty());
  EXPECT_TRUE(content1.empty());

  auto [result2, title2, content2] = future2.Get();
  EXPECT_EQ(result2,
            read_anything::mojom::ReadabilityDistillationResult::kIneligible);
  EXPECT_TRUE(title2.empty());
  EXPECT_TRUE(content2.empty());
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
    RequestReadabilityDistillation_NavigationAbortsInFlightRequest) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kRedistill, future.GetCallback());

  // Simulate PrimaryPageChanged while distillation is in flight.
  handler_->PrimaryPageChanged(handler_->web_contents()->GetPrimaryPage());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kCancelled);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       NavigateToPdfAfterHandlerCreated_NotifiesOfPdfChange) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // The renderer starts Readability distillation, so the browser never
  // sends distillation state changes on its own.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);

  ASSERT_TRUE(LoadPdf(embedded_test_server()->GetURL("/pdf/test.pdf")));
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       RecordNonHttpDistillationAttempt) {
  const std::string_view histogram =
      "Accessibility.ReadAnything.DistillationScheme";
  base::HistogramTester histogram_tester;
  ASSERT_TRUE(embedded_test_server()->Start());

  // Simulates the renderer requesting distillation for the current page.
  auto request_distillation = [&]() {
    base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                           const std::string&, const std::string&>
        future;
    handler_->RequestReadabilityDistillation(
        ReadabilityDistillationReason::kTreeChanged, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  };

  // It will start at about:blank. Tree changes alone don't record the
  // histogram; only renderer requests do.
  handler_ = CreateHandler();
  histogram_tester.ExpectTotalCount(histogram, 0);
  request_distillation();
  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kAbout, 1);

  // Http/https.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(embedded_test_server()->GetURL("/simple.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  request_distillation();
  histogram_tester.ExpectBucketCount(
      histogram, ReadAnythingDistillationScheme::kHttpOrHttps, 1);

  // Data.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("data:text/html,<html><body>Main content</body></html>"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  request_distillation();
  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kData, 1);

  // File.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), content::GetTestUrl(".", "simple_page.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  request_distillation();
  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kFile, 1);

  // Blob.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("blob:null/5e556357-49b2-4749-b18d-1bd57a1be47f"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  request_distillation();
  histogram_tester.ExpectBucketCount(histogram,
                                     ReadAnythingDistillationScheme::kBlob, 1);

  // Extension.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL("chrome-extension://test/options.html"),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  request_distillation();
  histogram_tester.ExpectBucketCount(
      histogram, ReadAnythingDistillationScheme::kExtension, 1);

  // Exactly one sample per renderer request.
  histogram_tester.ExpectTotalCount(histogram, 6);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       NavigationToGoogleDocs_ClearsCachedDistilledContent) {
  ASSERT_TRUE(embedded_test_server()->Start());
  handler_ = CreateHandler();

  // Navigate to an article page and distill it on behalf of the renderer.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kTreeChanged, future.GetCallback());
  ASSERT_EQ(future.Get<0>(),
            read_anything::mojom::ReadabilityDistillationResult::kSuccess);
  ASSERT_TRUE(handler_->readability_title().has_value());
  ASSERT_TRUE(handler_->readability_content().has_value());

  // Navigate to Google Docs where use_readability is false.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("https://docs.google.com/document/d/123")));

  // Verify that cached Readability state (title, content, and distillation
  // start time) was cleared.
  EXPECT_FALSE(handler_->readability_title().has_value());
  EXPECT_FALSE(handler_->readability_content().has_value());
  EXPECT_TRUE(
      handler_->readability_distillation_tree_change_start_time().is_null());
}

// In order to test that Readability isn't used in automated tests,
// an embedded_test_server needs to be set up in SetUpOnMainThread.
// Since this isn't needed for the rest of the tests, this is handled
// in a separate test subclass.
// TODO(crbug.com/571979322): Remove this fixture and its tests once
// kReadAnythingDistillerRefactor is fully launched and the legacy path is
// removed.
class ReadAnythingUntrustedPageHandlerAutomationTest
    : public ReadAnythingUntrustedPageHandlerDistillerTest {
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(switches::kEnableAutomation);
  }

  void SetUpOnMainThread() override {
    ReadAnythingUntrustedPageHandlerDistillerTest::SetUpOnMainThread();
    embedded_test_server()->ServeFilesFromSourceDirectory(
        "components/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerAutomationTest,
                       AutomationFlag_SkipsDistillation) {
  ui_test_utils::NavigateToURLWithDisposition(
      browser(),
      GURL(
          embedded_test_server()->GetURL("/web_distiller/simple_article.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged(
                         read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationInProgress));
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged(
                         read_anything::mojom::ReadAnythingDistillationState::
                             kDistillationEmpty));
  EXPECT_CALL(page_, UpdateContent("", ""));

  handler_ = CreateHandler();

  // The call happens inside CreateHandler. Let's make sure it's processed.
  page_.receiver_.FlushForTesting();

  // Ensure that no distillation occurs.
  EXPECT_FALSE(handler_->readability_title().has_value());
  EXPECT_FALSE(handler_->readability_content().has_value());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerDistillerRefactorTest,
                       AutomationFlag_SkipsDistillation) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kEnableAutomation);
  embedded_test_server()->ServeFilesFromSourceDirectory("components/test/data");
  ASSERT_TRUE(embedded_test_server()->Start());
  ui_test_utils::NavigateToURLWithDisposition(
      browser(),
      GURL(
          embedded_test_server()->GetURL("/web_distiller/simple_article.html")),
      ui::mojom::WindowOpenDisposition::kCurrentTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // With the refactor, the renderer owns distillation state transitions.
  EXPECT_CALL(page_, OnReadabilityDistillationStateChanged).Times(0);
  EXPECT_CALL(page_, UpdateContent).Times(0);

  handler_ = CreateHandler();

  // Simulate the renderer requesting distillation for the new tree.
  base::test::TestFuture<read_anything::mojom::ReadabilityDistillationResult,
                         const std::string&, const std::string&>
      future;
  handler_->RequestReadabilityDistillation(
      ReadabilityDistillationReason::kTreeChanged, future.GetCallback());

  auto [result, title, content] = future.Get();
  EXPECT_EQ(result,
            read_anything::mojom::ReadabilityDistillationResult::kIneligible);
  EXPECT_TRUE(title.empty());
  EXPECT_TRUE(content.empty());
  page_.receiver_.FlushForTesting();

  // Ensure that no distillation occurs.
  EXPECT_FALSE(handler_->readability_title().has_value());
  EXPECT_FALSE(handler_->readability_content().has_value());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_RequiresTransientUserActivation) {
  const std::string histogram_name =
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result";
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  SetBodyHtml(main_rfh, R"(<a id="link" href="#clicked">Link</a>)");
  const ui::AXTreeID tree_id = main_rfh->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kHtmlIds = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());
  const ui::AXNodeID link_id = node_ids.at("link");

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Initial state with no transient user activation
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  handler_remote_->OnLinkClicked(tree_id, link_id);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectTotalCount(histogram_name, 0);

  // Grant User Activation via simulated mouse click.
  GrantUserActivation(rfh);
  handler_remote_->OnLinkClicked(tree_id, link_id);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      histogram_name, ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_RejectsNonLinkNodes) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));

  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::ExecJs(main_contents,
                              R"(
    document.body.innerHTML = `
      <button id="danger" onclick="window.buttonClicked = true">Transfer</button>
      <div id="aria-link" role="link" onclick="window.ariaLinkClicked = true">
        Aria Link
      </div>
      <a id="js-link" href="javascript:window.jsLinkClicked = true">JS Link</a>
      <a id="safe" href="#clicked" onclick="window.linkClicked = true">Safe</a>
    `;
  )",
                              content::EXECUTE_SCRIPT_NO_USER_GESTURE));

  const ui::AXTreeID main_tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 4> kHtmlIds = {"danger", "aria-link",
                                                        "js-link", "safe"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(main_tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());

  // Buttons, non-anchor ARIA links, and javascript: links must be rejected
  // without clicking or granting user activation to the observed page.
  ClickLinkAndFlush(main_tree_id, node_ids.at("danger"));
  ClickLinkAndFlush(main_tree_id, node_ids.at("aria-link"));
  ClickLinkAndFlush(main_tree_id, node_ids.at("js-link"));

  EXPECT_FALSE(
      EvalBoolWithoutUserGesture(main_contents, "!!window.buttonClicked"));
  EXPECT_FALSE(
      EvalBoolWithoutUserGesture(main_contents, "!!window.ariaLinkClicked"));
  EXPECT_FALSE(
      EvalBoolWithoutUserGesture(main_contents, "!!window.jsLinkClicked"));
  EXPECT_FALSE(EvalBoolWithoutUserGesture(main_contents,
                                          "navigator.userActivation.isActive"));
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      /*expected_bucket_count=*/3);

  // A real HTTP(S) link is allowed and clicked.
  ClickLinkAndFlush(main_tree_id, node_ids.at("safe"));
  EXPECT_TRUE(base::test::RunUntil([&]() {
    return EvalBoolWithoutUserGesture(main_contents, "!!window.linkClicked");
  }));
  histogram_tester.ExpectBucketCount(
      kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_RejectsLinkMutatedToNonLink) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  SetBodyHtml(main_contents, R"(
      <a id="link" href="#link" onclick="window.clicked = true">Link</a>
  )");

  const ui::AXTreeID tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kHtmlIds = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());
  const ui::AXNodeID link_id = node_ids.at("link");

  ExecJsAndWaitForAccessibilityUpdate(
      main_contents, tree_id,
      "document.getElementById('link').setAttribute('role', 'button');");

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  base::HistogramTester histogram_tester;
  ClickLinkAndFlush(tree_id, link_id);
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);
  EXPECT_FALSE(EvalBoolWithoutUserGesture(main_contents, "!!window.clicked"));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_RejectsRemovedOrHiddenLinks) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  SetBodyHtml(main_contents, R"(
      <a id="removed" href="#removed" onclick="window.clicked = true">A</a>
      <a id="aria-hidden" href="#hidden" onclick="window.clicked = true">B</a>
      <a id="invisible" href="#invisible" onclick="window.clicked = true">C</a>
      <div id="inert-container">
        <a id="inert" href="#inert" onclick="window.clicked = true">D</a>
      </div>
      <a id="surviving" href="#surviving">E</a>
  )");

  const ui::AXTreeID tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 5> kHtmlIds = {
      "removed", "aria-hidden", "invisible", "inert", "surviving"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());

  // These changes can drop a link from its parent's children without sending
  // the link node again.
  ExecJsAndWaitForAccessibilityUpdate(main_contents, tree_id, R"(
      document.getElementById('removed').remove();
      const hidden = document.getElementById('aria-hidden');
      hidden.removeAttribute('href');
      hidden.setAttribute('aria-hidden', 'true');
      document.getElementById('invisible').style.visibility = 'hidden';
      document.getElementById('inert-container').inert = true;
      document.getElementById('inert').setAttribute('role', 'button');
  )");

  constexpr std::array<std::string_view, 4> kRejectedHtmlIds = {
      "removed", "aria-hidden", "invisible", "inert"};
  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  base::HistogramTester histogram_tester;
  for (std::string_view html_id : kRejectedHtmlIds) {
    ClickLinkAndFlush(tree_id, node_ids.at(std::string(html_id)));
  }
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      kRejectedHtmlIds.size());
  EXPECT_FALSE(EvalBoolWithoutUserGesture(main_contents, "!!window.clicked"));

  ClickLinkAndFlush(tree_id, node_ids.at("surviving"));
  histogram_tester.ExpectBucketCount(
      kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_RejectsLinksInClearedOrRemovedTree) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  SetBodyHtml(main_contents, R"(
      <p id="container"><a id="nested" href="#nested">Nested</a></p>
      <a id="surviving" href="#surviving">Surviving</a>
  )");

  const ui::AXTreeID tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 3> kHtmlIds = {"container", "nested",
                                                        "surviving"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());
  const ui::AXNodeID nested_id = node_ids.at("nested");
  const ui::AXNodeID surviving_id = node_ids.at("surviving");

  // Clearing the container removes its descendants, even though the update
  // only sends the container itself again.
  ui::AXUpdatesAndEvents details;
  details.ax_tree_id = tree_id;
  ui::AXTreeUpdate& update = details.updates.emplace_back();
  update.node_id_to_clear = node_ids.at("container");
  ui::AXNodeData& container = update.nodes.emplace_back();
  container.id = node_ids.at("container");
  container.role = ax::mojom::Role::kParagraph;
  AccessibilityEventReceived(details);

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  {
    base::HistogramTester histogram_tester;
    ClickLinkAndFlush(tree_id, nested_id);
    histogram_tester.ExpectUniqueSample(
        kLinkClickHistogram,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);

    ClickLinkAndFlush(tree_id, surviving_id);
    histogram_tester.ExpectBucketCount(
        kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
  }

  // TreeRemoved() drops the removed tree.
  static_cast<ui::AXActionHandlerObserver*>(handler_.get())
      ->TreeRemoved(tree_id);
  {
    base::HistogramTester histogram_tester;
    ClickLinkAndFlush(tree_id, surviving_id);
    histogram_tester.ExpectUniqueSample(
        kLinkClickHistogram,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);
  }
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_AllowsLinksAfterAccessibilityReset) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  SetBodyHtml(main_contents, R"(
      <a id="removed" href="#removed">Removed</a>
      <a id="link" href="#link">Link</a>
  )");

  const ui::AXTreeID tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 2> kHtmlIds = {"removed", "link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());
  ExecJsAndWaitForAccessibilityUpdate(
      main_contents, tree_id, "document.getElementById('removed').remove();");

  // Resetting accessibility sends the whole tree again, which replaces the
  // handler's copy of it.
  constexpr std::array<std::string_view, 1> kLinkHtmlId = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> reset_node_ids =
      RunAndWaitForNodes([&]() { main_contents->ResetAccessibility(); },
                         tree_id, kLinkHtmlId, &GetHtmlId);
  ASSERT_EQ(reset_node_ids.size(), kLinkHtmlId.size());

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  base::HistogramTester histogram_tester;
  ClickLinkAndFlush(tree_id, reset_node_ids.at("link"));
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);

  ClickLinkAndFlush(tree_id, node_ids.at("removed"));
  histogram_tester.ExpectBucketCount(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_PdfAllowsHttpLink) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test-link.pdf"));
  ASSERT_TRUE(pdf_content_rfh);

  const ui::AXTreeID pdf_tree_id = pdf_content_rfh->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kKeys = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids = RunAndWaitForNodes(
      [this]() { SetUpHandler(); }, pdf_tree_id, kKeys, &GetLinkRoleKey);
  ASSERT_EQ(node_ids.size(), kKeys.size());

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  ClickLinkAndFlush(pdf_tree_id, node_ids.at("link"));
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_PdfRejectsInternalLink) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test-internal-link.pdf"));
  ASSERT_TRUE(pdf_content_rfh);

  const ui::AXTreeID pdf_tree_id = pdf_content_rfh->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kKeys = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids = RunAndWaitForNodes(
      [this]() { SetUpHandler(); }, pdf_tree_id, kKeys, &GetLinkRoleKey);
  ASSERT_EQ(node_ids.size(), kKeys.size());

  // Internal links have no HTTP(S) URL.
  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  ClickLinkAndFlush(pdf_tree_id, node_ids.at("link"));
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnLinkClicked_SkipsRootlessUpdateOnEmptyTree) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  SetBodyHtml(main_contents, R"(<a id="link" href="#link">Link</a>)");

  const ui::AXTreeID tree_id =
      main_contents->GetPrimaryMainFrame()->GetAXTreeID();
  constexpr std::array<std::string_view, 1> kHtmlIds = {"link"};
  const base::flat_map<std::string, ui::AXNodeID> node_ids =
      SetUpHandlerAndWaitForNodesByHtmlId(tree_id, kHtmlIds);
  ASSERT_EQ(node_ids.size(), kHtmlIds.size());

  static_cast<ui::AXActionHandlerObserver*>(handler_.get())
      ->TreeRemoved(tree_id);

  constexpr ui::AXNodeID kSyntheticRootId = 100001;
  constexpr ui::AXNodeID kSyntheticLinkId = 100002;
  ui::AXNodeData link;
  link.id = kSyntheticLinkId;
  link.role = ax::mojom::Role::kLink;
  link.AddStringAttribute(ax::mojom::StringAttribute::kUrl,
                          "https://example.test/#link");

  ui::AXTreeUpdate rootless_update;
  rootless_update.nodes.push_back(link);

  // A rootless incremental update for an uninitialized tree is skipped without
  // crashing or recreating the tree, while still forwarded to the renderer.
  ui::AXUpdatesAndEvents rootless_details;
  rootless_details.ax_tree_id = tree_id;
  rootless_details.updates.push_back(rootless_update);
  EXPECT_CALL(page_, AccessibilityEventReceived).Times(testing::AnyNumber());
  EXPECT_CALL(page_, AccessibilityEventReceived(
                         tree_id,
                         testing::ElementsAre(testing::Field(
                             &ui::AXTreeUpdate::root_id, ui::kInvalidAXNodeID)),
                         _))
      .Times(testing::AtLeast(1));
  AccessibilityEventReceived(rootless_details);
  page_.receiver_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&page_);

  GrantUserActivation(web_contents_->GetPrimaryMainFrame());
  base::HistogramTester histogram_tester;
  ClickLinkAndFlush(tree_id, kSyntheticLinkId);
  histogram_tester.ExpectUniqueSample(
      kLinkClickHistogram,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode, 1);

  // A later rooted update in the same batch still initializes the tree.
  ui::AXTreeUpdate rooted_update;
  rooted_update.has_tree_data = true;
  rooted_update.tree_data.tree_id = tree_id;
  rooted_update.root_id = kSyntheticRootId;
  ui::AXNodeData& root = rooted_update.nodes.emplace_back();
  root.id = kSyntheticRootId;
  root.role = ax::mojom::Role::kRootWebArea;
  root.child_ids = {kSyntheticLinkId};
  rooted_update.nodes.push_back(std::move(link));

  ui::AXUpdatesAndEvents batch_details;
  batch_details.ax_tree_id = tree_id;
  batch_details.updates.push_back(std::move(rootless_update));
  batch_details.updates.push_back(std::move(rooted_update));
  AccessibilityEventReceived(batch_details);

  ClickLinkAndFlush(tree_id, kSyntheticLinkId);
  histogram_tester.ExpectBucketCount(
      kLinkClickHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnSelectionChange_RequiresTransientUserActivation) {
  const std::string histogram_name =
      "Accessibility.ReadAnything.RendererRequestForSelection.Result";
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  ui::AXTreeID tree_id = main_rfh->GetAXTreeID();

  // Initial state with no transient user activation
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                     /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Take());
  histogram_tester.ExpectTotalCount(histogram_name, 0);

  // Grant User Activation via simulated mouse click.
  GrantUserActivation(rfh);
  handler_remote_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                     /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_TRUE(selection_applied.Take());
  histogram_tester.ExpectUniqueSample(
      histogram_name, ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnSelectionChange_InvalidNodeIdsNotApplied) {
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/simple.html")));
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  ui::AXTreeID tree_id = main_rfh->GetAXTreeID();
  GrantUserActivation(rfh);

  // Browser-generated IDs are invalid in renderer requests.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(tree_id, ui::kFirstGeneratedBrowserNodeID,
                                     0, /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Take());

  handler_remote_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                     ui::kFirstGeneratedBrowserNodeID, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Take());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       NullRenderFrameHost_ReturnsSafely) {
  test_web_ui_->set_render_frame_host(nullptr);
  handler_ = CreateHandler();

  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  ui::AXTreeID tree_id = main_rfh->GetAXTreeID();

  base::test::TestFuture<bool> selection_applied;
  base::test::TestFuture<bool> collapse_applied;
  handler_remote_->OnCopy();
  handler_remote_->OnLinkClicked(tree_id, 1);
  handler_remote_->OnSelectionChange(tree_id, 1, 0, 1, 1,
                                     selection_applied.GetCallback());
  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  handler_remote_.FlushForTesting();
  EXPECT_FALSE(selection_applied.Get());
  EXPECT_FALSE(collapse_applied.Get());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnCopy_RequiresTransientUserActivation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::NavigateToURL(
      main_contents, embedded_test_server()->GetURL("/simple.html")));
  main_contents->Focus();
  main_contents->SelectAll();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::RenderWidgetHostView* view =
        main_contents->GetRenderWidgetHostView();
    return view && !view->GetSelectedText().empty();
  }));

  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  const ui::ClipboardSequenceNumberToken initial_seq =
      clipboard->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste);

  // Initial state with no transient user activation
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  handler_remote_->OnCopy();
  handler_remote_.FlushForTesting();
  EXPECT_EQ(clipboard->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste),
            initial_seq);

  // Grant User Activation via simulated mouse click.
  GrantUserActivation(rfh);

  handler_remote_->OnCopy();
  handler_remote_.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return clipboard->GetSequenceNumber(ui::ClipboardBuffer::kCopyPaste) !=
           initial_seq;
  }));
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnCollapseSelection_RequiresTransientUserActivation) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  ASSERT_TRUE(content::NavigateToURL(
      main_contents, embedded_test_server()->GetURL("/simple.html")));
  main_contents->Focus();
  main_contents->SelectAll();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::RenderWidgetHostView* view =
        main_contents->GetRenderWidgetHostView();
    return view && !view->GetSelectedText().empty();
  }));

  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Initial state with no transient user activation
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  base::test::TestFuture<bool> collapse_applied;
  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  EXPECT_FALSE(collapse_applied.Take());
  EXPECT_FALSE(
      main_contents->GetRenderWidgetHostView()->GetSelectedText().empty());

  // Grant User Activation via simulated mouse click.
  GrantUserActivation(rfh);

  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  EXPECT_TRUE(collapse_applied.Take());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::RenderWidgetHostView* view =
        main_contents->GetRenderWidgetHostView();
    return view && view->GetSelectedText().empty();
  }));
}

// Copy and collapse-selection act on the tab's focused frame, so they are
// refused while that frame is one Reading Mode may not act on.
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnCopyAndCollapseSelection_FocusedCrossSiteIframe) {
  base::FilePath test_data_dir;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &test_data_dir));
  embedded_test_server()->ServeFilesFromDirectory(
      test_data_dir.AppendASCII("content/test/data/"));
  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL(
                     "a.com", "/cross_site_iframe_factory.html?a(b)")));

  content::WebContents* main_contents =
      browser()->GetActiveTabInterface()->GetContents();
  content::RenderFrameHost* main_frame = main_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = content::ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  main_contents->Focus();
  auto focus = [&](content::RenderFrameHost* frame) {
    ASSERT_TRUE(content::ExecJs(frame, "window.focus();"));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return main_contents->GetFocusedFrame() == frame; }));
  };

  SetUpHandler();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  base::HistogramTester histogram_tester;
  // WebContents::Copy() records this action when it sends the command on.
  base::UserActionTester user_action_tester;
  base::test::TestFuture<bool> collapse_applied;

  focus(child_frame);
  GrantUserActivation(rfh);
  handler_remote_->OnCopy();
  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  EXPECT_FALSE(collapse_applied.Take());
  EXPECT_EQ(user_action_tester.GetActionCount("Copy"), 0);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCopy.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result",
      ReadAnythingRendererRequestResult::kNotObservedTree,
      /*expected_bucket_count=*/1);

  // With focus in the main frame instead, both go through.
  focus(main_frame);
  GrantUserActivation(rfh);
  handler_remote_->OnCopy();
  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  EXPECT_TRUE(collapse_applied.Take());
  EXPECT_EQ(user_action_tester.GetActionCount("Copy"), 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.RendererRequestForCopy.Result",
      ReadAnythingRendererRequestResult::kAllowed, 1);
  histogram_tester.ExpectBucketCount(
      "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result",
      ReadAnythingRendererRequestResult::kAllowed, 1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       PrivilegedScheme_DisallowsActions) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL("chrome://version/")));
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  ui::AXTreeID tree_id = main_rfh->GetAXTreeID();

  GrantUserActivation(rfh);

  // Link clicks are dropped without error.
  handler_remote_->OnLinkClicked(tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);

  // Image data requests are dropped without error.
  handler_remote_->OnImageDataRequested(tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);

  // Selection change requests are dropped without error.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                     /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);

  // Copy and collapse-selection requests are dropped: they act on the tab's
  // focused frame, here the chrome:// main frame.
  GrantUserActivation(rfh);
  base::test::TestFuture<bool> collapse_applied;
  handler_remote_->OnCopy();
  handler_remote_->OnCollapseSelection(collapse_applied.GetCallback());
  EXPECT_FALSE(collapse_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCopy.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       ErrorDocument_DisallowsActions) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("/close-socket")));
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  content::RenderFrameHost* main_rfh =
      browser()->GetActiveTabInterface()->GetContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(main_rfh->GetLastCommittedURL().SchemeIsHTTPOrHTTPS());
  ASSERT_TRUE(main_rfh->IsErrorDocument());
  ui::AXTreeID tree_id = main_rfh->GetAXTreeID();

  GrantUserActivation(rfh);

  // Link clicks are dropped on error documents even with an HTTP/HTTPS URL.
  handler_remote_->OnLinkClicked(tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);

  // Image data requests are dropped on error documents.
  handler_remote_->OnImageDataRequested(tree_id, /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);

  // Selection change requests are dropped on error documents.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                     /*focus_node_id=*/2, 5,
                                     selection_applied.GetCallback());
  EXPECT_FALSE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       Pdf_AllowsActions) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_rfh =
      LoadPdf(embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_rfh);
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  GrantUserActivation(rfh);

  // Link clicks pass the tree checks, but node 1 isn't a link.
  handler_remote_->OnLinkClicked(pdf_rfh->GetAXTreeID(), /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      /*expected_bucket_count=*/1);

  // Image data requests succeed for PDF tree.
  handler_remote_->OnImageDataRequested(pdf_rfh->GetAXTreeID(),
                                        /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Selection change requests succeed for PDF tree.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(
      pdf_rfh->GetAXTreeID(), /*anchor_node_id=*/1, 0,
      /*focus_node_id=*/2, 5, selection_applied.GetCallback());
  EXPECT_TRUE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Copy requests succeed: the tab's focused frame is a PDF frame.
  GrantUserActivation(rfh);
  base::UserActionTester user_action_tester;
  handler_remote_->OnCopy();
  handler_remote_.FlushForTesting();
  EXPECT_EQ(user_action_tester.GetActionCount("Copy"), 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCopy.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       LocalPdf_AllowsActions) {
  base::HistogramTester histogram_tester;

  content::RenderFrameHost* pdf_rfh = LoadPdf(chrome_test_utils::GetTestUrl(
      base::FilePath(FILE_PATH_LITERAL("pdf")),
      base::FilePath(FILE_PATH_LITERAL("test.pdf"))));
  ASSERT_TRUE(pdf_rfh);
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  GrantUserActivation(rfh);

  // Link clicks pass the tree checks, but node 1 isn't a link.
  handler_remote_->OnLinkClicked(pdf_rfh->GetAXTreeID(), /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      /*expected_bucket_count=*/1);

  // Image data requests succeed for local PDF tree.
  handler_remote_->OnImageDataRequested(pdf_rfh->GetAXTreeID(),
                                        /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Selection change requests succeed for local PDF tree.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(
      pdf_rfh->GetAXTreeID(), /*anchor_node_id=*/1, 0,
      /*focus_node_id=*/2, 5, selection_applied.GetCallback());
  EXPECT_TRUE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Copy succeeds on a local PDF: the tab's focused frame is a PDF frame.
  GrantUserActivation(rfh);
  base::UserActionTester user_action_tester;
  handler_remote_->OnCopy();
  handler_remote_.FlushForTesting();
  EXPECT_EQ(user_action_tester.GetActionCount("Copy"), 1);
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForCopy.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       PdfContentFrame_AllowsActions) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_content_rfh);
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  GrantUserActivation(rfh);

  // Link clicks pass the tree checks, but node 1 isn't a link.
  handler_remote_->OnLinkClicked(pdf_content_rfh->GetAXTreeID(),
                                 /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      /*expected_bucket_count=*/1);

  // Image data requests succeed for PDF content frame tree.
  handler_remote_->OnImageDataRequested(pdf_content_rfh->GetAXTreeID(),
                                        /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Selection change requests succeed for PDF content frame tree.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(
      pdf_content_rfh->GetAXTreeID(), /*anchor_node_id=*/1, 0,
      /*focus_node_id=*/2, 5, selection_applied.GetCallback());
  EXPECT_TRUE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       LocalPdfContentFrame_AllowsActions) {
  base::HistogramTester histogram_tester;

  content::RenderFrameHost* pdf_content_rfh =
      LoadPdfAndGetContentFrame(chrome_test_utils::GetTestUrl(
          base::FilePath(FILE_PATH_LITERAL("pdf")),
          base::FilePath(FILE_PATH_LITERAL("test.pdf"))));
  ASSERT_TRUE(pdf_content_rfh);
  SetUpHandler();

  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  GrantUserActivation(rfh);

  // Link clicks pass the tree checks, but node 1 isn't a link.
  handler_remote_->OnLinkClicked(pdf_content_rfh->GetAXTreeID(),
                                 /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForLinkClick.Result",
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode,
      /*expected_bucket_count=*/1);

  // Image data requests succeed for local PDF content frame tree.
  handler_remote_->OnImageDataRequested(pdf_content_rfh->GetAXTreeID(),
                                        /*target_node_id=*/1);
  handler_remote_.FlushForTesting();
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);

  // Selection change requests succeed for local PDF content frame tree.
  base::test::TestFuture<bool> selection_applied;
  handler_remote_->OnSelectionChange(
      pdf_content_rfh->GetAXTreeID(), /*anchor_node_id=*/1, 0,
      /*focus_node_id=*/2, 5, selection_applied.GetCallback());
  EXPECT_TRUE(selection_applied.Get());
  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForSelection.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

#if BUILDFLAG(ENABLE_PDF)
IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnImageDataRequested_Pdf_ForwardsImageBitmap) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/accessibility/image_alt_text.pdf"));
  ASSERT_TRUE(pdf_content_rfh);
  const ui::AXTreeID pdf_tree_id = pdf_content_rfh->GetAXTreeID();

  const ui::AXNodeID image_node_id =
      SetUpHandlerAndFindPdfNodeWithRole(pdf_tree_id, ax::mojom::Role::kImage);
  ASSERT_NE(image_node_id, ui::kInvalidAXNodeID);

  base::test::TestFuture<ui::AXTreeID, int, SkBitmap> bitmap_future;
  EXPECT_CALL(page_, OnImageDataDownloaded(pdf_tree_id, image_node_id, _))
      .WillOnce(base::test::InvokeFuture(bitmap_future));

  handler_remote_->OnImageDataRequested(pdf_tree_id, image_node_id);
  EXPECT_FALSE(bitmap_future.Get<2>().drawsNothing());

  histogram_tester.ExpectUniqueSample(
      "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result",
      ReadAnythingRendererRequestResult::kAllowed,
      /*expected_bucket_count=*/1);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnPdfImageDataReceived_EmptyBitmap_DoesNotForward) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_content_rfh);
  const ui::AXTreeID pdf_tree_id = pdf_content_rfh->GetAXTreeID();
  SetUpHandler();

  SkBitmap valid_bitmap;
  valid_bitmap.allocN32Pixels(10, 10);
  base::test::TestFuture<ui::AXTreeID, int, SkBitmap> bitmap_future;
  EXPECT_CALL(page_, OnImageDataDownloaded(pdf_tree_id, /*node_id=*/1, _))
      .WillOnce(base::test::InvokeFuture(bitmap_future));
  OnPdfImageDataReceived(pdf_tree_id, /*node_id=*/1, valid_bitmap);
  EXPECT_FALSE(bitmap_future.Get<2>().drawsNothing());

  EXPECT_CALL(page_, OnImageDataDownloaded(_, _, _)).Times(0);
  OnPdfImageDataReceived(pdf_tree_id, /*node_id=*/1, SkBitmap());
  page_.receiver_.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerTest,
                       OnPdfImageDataReceived_FrameGone_NoCrash) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::RenderFrameHost* pdf_content_rfh = LoadPdfAndGetContentFrame(
      embedded_test_server()->GetURL("/pdf/test.pdf"));
  ASSERT_TRUE(pdf_content_rfh);
  const ui::AXTreeID pdf_tree_id = pdf_content_rfh->GetAXTreeID();
  SetUpHandler();

  ASSERT_TRUE(
      ui_test_utils::NavigateToURL(browser(), GURL(url::kAboutBlankURL)));

  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);

  EXPECT_CALL(page_, OnImageDataDownloaded(_, _, _)).Times(0);
  OnPdfImageDataReceived(pdf_tree_id, /*node_id=*/1, bitmap);
  page_.receiver_.FlushForTesting();
}
#endif  // BUILDFLAG(ENABLE_PDF)

class ReadAnythingUntrustedPageHandlerUserEducationTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    ReadAnythingUntrustedPageHandlerTest::SetUpInProcessBrowserTestFixture();
    user_ed_override_ =
        BrowserWindowFeatures::GetUserDataFactoryForTesting()
            .AddOverrideForTesting(
                base::BindRepeating([](BrowserWindowInterface& window) {
                  return std::make_unique<
                      testing::NiceMock<MockBrowserUserEducationInterface>>(
                      &window);
                }));
  }

  MockBrowserUserEducationInterface* mock_user_education_interface() {
    return static_cast<MockBrowserUserEducationInterface*>(
        BrowserUserEducationInterface::From(browser()));
  }

 protected:
  ui::UserDataFactory::ScopedOverride user_ed_override_;
};

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerUserEducationTest,
                       OnLineFocusChanged_NotifiesFeatureUsed) {
  handler_ = CreateHandler();

  // Setting line focus to kOff should not mark the feature as used.
  EXPECT_CALL(
      *mock_user_education_interface(),
      NotifyFeaturePromoFeatureUsed(
          testing::Ref(feature_engagement::kIPHReadingModeLineFocusFeature),
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent))
      .Times(0);
  handler_->OnLineFocusChanged(read_anything::mojom::LineFocus::kOff,
                               read_anything::mojom::LineFocus::kLineStatic);

  // Setting line focus to an active mode marks the feature as used.
  EXPECT_CALL(
      *mock_user_education_interface(),
      NotifyFeaturePromoFeatureUsed(
          testing::Ref(feature_engagement::kIPHReadingModeLineFocusFeature),
          FeaturePromoFeatureUsedAction::kClosePromoIfPresent))
      .Times(1);
  handler_->OnLineFocusChanged(read_anything::mojom::LineFocus::kLineStatic,
                               read_anything::mojom::LineFocus::kLineStatic);
}

class MockReadAloudService : public readaloud::ReadAloudService {
 public:
  explicit MockReadAloudService(Profile* profile)
      : readaloud::ReadAloudService(profile) {}
  ~MockReadAloudService() override = default;
  MOCK_METHOD(bool,
              SendAiPlaybackFeedback,
              (content::WebContents*,
               AiPlaybackFeedbackSurface,
               FeedbackType,
               NegativeFeedbackReasons),
              (override));
};

class ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest
    : public ReadAnythingUntrustedPageHandlerTest {
 public:
  ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest()
      : ReadAnythingUntrustedPageHandlerTest(
            {features::kReadAnythingReadAloudExperimentalPlaybackUi}) {}

  void SetUpBrowserContextKeyedServices(
      content::BrowserContext* context) override {
    ReadAnythingUntrustedPageHandlerTest::SetUpBrowserContextKeyedServices(
        context);
    readaloud::ReadAloudServiceFactory::GetInstance()->SetTestingFactory(
        context, base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
          return std::make_unique<testing::StrictMock<MockReadAloudService>>(
              Profile::FromBrowserContext(context));
        }));
  }

  void SetUpOnMainThread() override {
    ReadAnythingUntrustedPageHandlerTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed,
                                                    true);
  }

  MockReadAloudService* GetOrCreateMockService() {
    return static_cast<MockReadAloudService*>(
        readaloud::ReadAloudServiceFactory::GetForProfile(
            browser()->GetProfile()));
  }

  MockReadAloudService* SetUpService() {
    SetUpHandler();
    return GetOrCreateMockService();
  }

  void SendPositiveFeedback() {
    handler_remote_->OnAiPlaybackFeedback(
        read_anything::mojom::AiPlaybackFeedback::NewPositive({}));
    handler_remote_.FlushForTesting();
  }

  void SendNegativeFeedback(
      read_anything::mojom::AiPlaybackNegativeFeedbackReasonsPtr reasons) {
    handler_remote_->OnAiPlaybackFeedback(
        read_anything::mojom::AiPlaybackFeedback::NewNegative(
            std::move(reasons)));
    handler_remote_.FlushForTesting();
  }
};

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest,
    OnAiPlaybackFeedback_IgnoredWhenDisallowedOrNoActiveService) {
  SetUpHandler();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Dropped without consuming activation when no service exists.
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_EQ(readaloud::ReadAloudServiceFactory::GetForProfileIfExists(
                browser()->GetProfile()),
            nullptr);
  EXPECT_TRUE(rfh->HasTransientUserActivation());

  // Dropped without consuming activation when disallowed by policy.
  MockReadAloudService* service = GetOrCreateMockService();
  browser()->GetProfile()->GetPrefs()->SetBoolean(prefs::kUserFeedbackAllowed,
                                                  false);
  EXPECT_CALL(*service, SendAiPlaybackFeedback).Times(0);
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_TRUE(rfh->HasTransientUserActivation());
  testing::Mock::VerifyAndClearExpectations(service);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest,
                       OnAiPlaybackFeedback_ForwardsPositiveAndNegative) {
  using Service = readaloud::ReadAloudService;
  MockReadAloudService* service = SetUpService();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();

  // Ignored without user activation.
  EXPECT_CALL(*service, SendAiPlaybackFeedback).Times(0);
  SendPositiveFeedback();
  testing::Mock::VerifyAndClearExpectations(service);

  // Positive feedback consumes activation so a replay is ignored.
  EXPECT_CALL(
      *service,
      SendAiPlaybackFeedback(
          GetReadAnythingWebContents(),
          Service::AiPlaybackFeedbackSurface::kDesktopReadingMode,
          Service::FeedbackType::kPositive, Service::NegativeFeedbackReasons()))
      .Times(1);
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_FALSE(rfh->HasTransientUserActivation());
  SendPositiveFeedback();
  testing::Mock::VerifyAndClearExpectations(service);

  EXPECT_CALL(*service,
              SendAiPlaybackFeedback(
                  GetReadAnythingWebContents(),
                  Service::AiPlaybackFeedbackSurface::kDesktopReadingMode,
                  Service::FeedbackType::kNegative,
                  Service::NegativeFeedbackReasons(
                      {Service::NegativeFeedbackReason::kNotFactuallyCorrect,
                       Service::NegativeFeedbackReason::kBadVoice,
                       Service::NegativeFeedbackReason::kNotEngaging,
                       Service::NegativeFeedbackReason::kOffensiveContent,
                       Service::NegativeFeedbackReason::kTechnicalIssue})))
      .Times(1);
  GrantUserActivation(rfh);
  SendNegativeFeedback(
      read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New(
          /*not_factually_correct=*/true, /*bad_voice=*/true,
          /*not_engaging=*/true, /*offensive_content=*/true,
          /*technical_issue=*/true));
  testing::Mock::VerifyAndClearExpectations(service);
}

IN_PROC_BROWSER_TEST_F(
    ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest,
    OnAiPlaybackFeedback_ReportsBadMessageWhenNoReasons) {
  SetUpService();
  GrantUserActivation(web_contents_->GetPrimaryMainFrame());

  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote_->OnAiPlaybackFeedback(
      read_anything::mojom::AiPlaybackFeedback::NewNegative(
          read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New()));
  EXPECT_EQ("AI Playback feedback has no reasons",
            bad_message_observer.WaitForBadMessage());
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest,
                       OnAiPlaybackFeedback_ShowsToastOnlyWhenAccepted) {
  MockReadAloudService* service = SetUpService();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);

  // Rejected feedback should not show a confirmation toast.
  EXPECT_CALL(*service, SendAiPlaybackFeedback)
      .WillOnce(testing::Return(false));
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_FALSE(toast_controller->IsShowingToast());
  testing::Mock::VerifyAndClearExpectations(service);

  // Accepted positive feedback shows the confirmation toast.
  EXPECT_CALL(*service, SendAiPlaybackFeedback).WillOnce(testing::Return(true));
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kReadAnythingAiPlaybackFeedback);
  testing::Mock::VerifyAndClearExpectations(service);

  // Accepted negative feedback also shows the confirmation toast.
  toast_controller->ClearTabScopedToastsForTesting(/*is_navigation=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !toast_controller->IsShowingToast(); }));
  EXPECT_CALL(*service, SendAiPlaybackFeedback).WillOnce(testing::Return(true));
  GrantUserActivation(rfh);
  read_anything::mojom::AiPlaybackNegativeFeedbackReasonsPtr reasons =
      read_anything::mojom::AiPlaybackNegativeFeedbackReasons::New();
  reasons->not_factually_correct = true;
  SendNegativeFeedback(std::move(reasons));
  EXPECT_TRUE(toast_controller->IsShowingToast());
  EXPECT_EQ(toast_controller->GetCurrentToastId(),
            ToastId::kReadAnythingAiPlaybackFeedback);
  testing::Mock::VerifyAndClearExpectations(service);
}

IN_PROC_BROWSER_TEST_F(ReadAnythingUntrustedPageHandlerAiPlaybackFeedbackTest,
                       OnAiPlaybackFeedback_DoesNotShowToastWhenTabInactive) {
  MockReadAloudService* service = SetUpService();
  content::RenderFrameHost* rfh = web_contents_->GetPrimaryMainFrame();
  ToastController* toast_controller = ToastController::From(browser());
  ASSERT_TRUE(toast_controller);
  tabs::TabInterface* original_tab = browser()->GetActiveTabInterface();
  ASSERT_TRUE(original_tab);

  AddBlankTabAndShow(browser());
  ASSERT_FALSE(original_tab->IsActivated());
  EXPECT_CALL(*service, SendAiPlaybackFeedback).WillOnce(testing::Return(true));
  GrantUserActivation(rfh);
  SendPositiveFeedback();
  EXPECT_FALSE(toast_controller->IsShowingToast());
  testing::Mock::VerifyAndClearExpectations(service);
}

}  // namespace
