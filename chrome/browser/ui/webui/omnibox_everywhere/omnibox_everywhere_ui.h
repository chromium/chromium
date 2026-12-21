// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_UI_H_
#define CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_UI_H_

#include <stdint.h>

#include <memory>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/unguessable_token.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/desktop_window_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/desktop_windows/window_chips.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_screenshare_controller.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/debug/omnibox_everywhere_debug.mojom.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/mojom/omnibox_everywhere.mojom.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/common/webui_url_constants.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/base/mojom/menu_source_type.mojom-forward.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"
#include "ui/webui/resources/cr_components/most_visited/most_visited.mojom.h"
#include "ui/webui/resources/cr_components/search/plural_string_provider.mojom.h"

class ComposeboxEverywhereHandler;
class ContextualSearchboxHandler;
class MostVisitedHandler;
class OmniboxContextMenu;
class OmniboxEverywhereFileSelector;
class OmniboxEverywhereHandler;
class OmniboxEverywherePageHandler;
class OmniboxEverywhereUI;
class Profile;

namespace content {
struct DesktopMediaID;
}

namespace contextual_search {
class ContextualSearchSessionHandle;
}

namespace omnibox_everywhere_debug {
class OmniboxEverywhereDebugPageHandler;
}

namespace user_education {
class HelpBubbleHandler;
}

namespace views {
class MenuModelAdapter;
class MenuRunner;
}  // namespace views

class OmniboxEverywhereUIConfig
    : public DefaultTopChromeWebUIConfig<OmniboxEverywhereUI> {
 public:
  OmniboxEverywhereUIConfig()
      : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                    chrome::kChromeUIOmniboxEverywhereHost) {}

  bool IsWebUIEnabled(content::BrowserContext* browser_context) override;
  bool ShouldCrashOnJavascriptErrorInDevelopmentBuild() const override;
};

class OmniboxEverywhereUI
    : public TopChromeWebUIController,
      public composebox::mojom::PageHandlerFactory,
      public searchbox::mojom::PageHandlerFactory,
      public omnibox_everywhere::mojom::PageHandlerFactory,
      public omnibox_everywhere_debug::mojom::PageHandlerFactory,
      public most_visited::mojom::MostVisitedPageHandlerFactory,
      public help_bubble::mojom::HelpBubbleHandlerFactory,
      public ContextualSearchboxScreenshareController::Delegate,
      public ui::SimpleMenuModel::Delegate {
 public:
  static constexpr int kProfileAvatarSizePx = 96;

  explicit OmniboxEverywhereUI(content::WebUI* web_ui);
  OmniboxEverywhereUI(const OmniboxEverywhereUI&) = delete;
  OmniboxEverywhereUI& operator=(const OmniboxEverywhereUI&) = delete;

  enum ScreenshotMenuCommand {
    kScreenshotEntireScreen = 1,
    kScreenshotWindow,
    kScreenshotRegion,
  };

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(OmniboxEverywhereScreenshareOption)
  enum class ScreenshareOption {
    kEntireScreen = 0,
    kWindow = 1,
    kRegion = 2,
    kMaxValue = kRegion,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxEverywhereScreenshareOption)

  // What happened when the user clicked a window chip. These values are
  // persisted to logs. Entries should not be renumbered and numeric values
  // should never be reused.
  //
  // LINT.IfChange(OmniboxEverywhereWindowChipResult)
  enum class WindowChipResult {
    kAttached = 0,
    // The chip came from an older chip list.
    kStaleChip = 1,
    kWindowClosed = 2,
    // Minimized, on another desktop, or otherwise hidden.
    kWindowNotVisible = 3,
    // Another capture was running.
    kBusy = 4,
    // Capture, attach (including attachment limits or active tool mode), or
    // mid-capture teardown failed after the window re-check.
    kCaptureFailed = 5,
    kMaxValue = kCaptureFailed,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/omnibox/enums.xml:OmniboxEverywhereWindowChipResult)

  ~OmniboxEverywhereUI() override;

  static constexpr std::string_view GetWebUIName() {
    return "OmniboxEverywhere";
  }

  // Returns whether AI Mode (Fusebox) is eligible for `profile` via
  // `AimEligibilityService`.
  static bool IsFuseboxEligible(Profile* profile);

  // Returns whether AI Mode (Fusebox) is both eligible and enabled via the
  // Omnibox Everywhere "Show AI Mode" preference for `profile`.
  static bool IsFuseboxEnabled(Profile* profile);

  // Returns whether `profile` is eligible for smart chips (feature flag,
  // AI Mode, and context sharing enabled), independent of
  // `kOmniboxEverywhereShowShortcuts` or popup visibility.
  static bool AreSmartChipsEligible(Profile* profile);

  // most_visited::mojom::MostVisitedPageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<most_visited::mojom::MostVisitedPageHandlerFactory>
          receiver);
  void CreatePageHandler(
      mojo::PendingRemote<most_visited::mojom::MostVisitedPage> pending_page,
      mojo::PendingReceiver<most_visited::mojom::MostVisitedPageHandler>
          pending_page_handler) override;

  // Binds the plural_string::mojom::PluralStringProvider used by the shared
  // searchbox and composebox components.
  void BindInterface(
      mojo::PendingReceiver<plural_string::mojom::PluralStringProvider>
          receiver);

  // composebox::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver);
  void CreatePageHandler(
      mojo::PendingReceiver<composebox::mojom::PageHandler>
          pending_page_handler,
      mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler>
          pending_searchbox_handler) override;

  // searchbox::mojom::PageHandlerFactory:
  void BindInterface(content::RenderFrameHost* host,
                     mojo::PendingReceiver<searchbox::mojom::PageHandlerFactory>
                         pending_page_handler);
  void CreatePageHandler(
      mojo::PendingRemote<searchbox::mojom::Page> page,
      mojo::PendingReceiver<searchbox::mojom::PageHandler> handler) override;

  // omnibox_everywhere::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<omnibox_everywhere::mojom::PageHandlerFactory>
          receiver);
  void CreatePageHandler(
      mojo::PendingRemote<omnibox_everywhere::mojom::Page> pending_page,
      mojo::PendingReceiver<omnibox_everywhere::mojom::PageHandler>
          pending_page_handler) override;

  // Shows the native Views context menu anchored below the WebUI entrypoint
  // button. `anchor_rect` is in WebUI viewport coordinates (CSS DIPs).
  void ShowContextActionMenu(const gfx::Rect& anchor_rect);
  void OpenFileUploadDialog(bool is_image);

  // Shows the native overflow (three-dot) menu containing Omnibox Everywhere
  // settings, anchored below the WebUI overflow button. `anchor_rect` is in
  // WebUI viewport coordinates (CSS DIPs); `source_type` is how the button was
  // activated.
  void ShowOverflowMenu(const gfx::Rect& anchor_rect,
                        ui::mojom::MenuSourceType source_type);

  // Computes the screen point for anchoring the native context menu given the
  // entrypoint bounding box in WebUI viewport coordinates and container bounds.
  // Handles both LTR and RTL anchor_rect bounds.
  static gfx::Point CalculateContextMenuAnchorPoint(
      const gfx::Rect& anchor_rect,
      const gfx::Rect& container_bounds);

  // omnibox_everywhere_debug::mojom::PageHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<omnibox_everywhere_debug::mojom::PageHandlerFactory>
          receiver);
  void CreatePageHandler(
      mojo::PendingRemote<omnibox_everywhere_debug::mojom::Page> page,
      mojo::PendingReceiver<omnibox_everywhere_debug::mojom::PageHandler>
          handler) override;

  // help_bubble::mojom::HelpBubbleHandlerFactory:
  void BindInterface(
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
          receiver);
  void CreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler)
      override;

  ComposeboxEverywhereHandler* composebox_handler() {
    return composebox_handler_.get();
  }

  OmniboxEverywhereHandler* omnibox_handler() { return omnibox_handler_.get(); }
  OmniboxEverywherePageHandler* page_handler() { return page_handler_.get(); }

  static bool IsScreenshotCommandEnabled(ContextualSearchboxHandler* handler);

  // TODO(b/555331826): Clean up handler retrieval to avoid inspecting handler
  // instantiation state.
  // Returns the active ContextualSearchboxHandler (either composebox_handler_
  // or omnibox_handler_).
  ContextualSearchboxHandler* GetContextualSearchboxHandler() const;

  // ContextualSearchboxScreenshareController::Delegate:
  void ShowScreenshotMenu(
      const gfx::Rect& anchor_rect,
      base::WeakPtr<ContextualSearchboxScreenshareController> controller)
      override;
  void OnScreensharePickerOpened() override;
  void OnScreensharePickerClosed() override;
  void ShowRegionSelectOverlay(const SkBitmap& screenshot,
                               const RegionCaptureSource& source,
                               RegionSelectedCallback callback) override;
  void ShowRegionSelectOverlayForDisplays(
      const RegionSelectDisplaysParams& params,
      RegionSelectDisplaysCallback callback) override;
  void OnScreenshotMenuClosed();
  bool CancelChromeDefaultPicker();

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override;
  bool IsCommandIdChecked(int command_id) const override;
  bool IsCommandIdEnabled(int command_id) const override;
  bool IsCommandIdVisible(int command_id) const override;

  void ExecuteScreenshotOption(
      int command_id,
      base::WeakPtr<ContextualSearchboxScreenshareController> controller);
  void OnLensSearchClicked();

  // Window chips.
  void GetWindowChips(
      omnibox_everywhere::WindowChips::GetChipsCallback callback);
  void AddWindowChipContext(uint32_t chip_id,
                            base::OnceCallback<void(bool attached)> callback);

  void OnFileChooserOpened();
  void OnFileChooserClosed();

  void OpenComposebox(
      omnibox_everywhere::mojom::ComposeboxInitialStatePtr initial_state);

  void OnContextMenuClosed();
  // Notifies the WebUI that the overflow (three-dot) menu closed.
  void OnOverflowMenuClosed();

  // Cancels any open transient UI owned by this WebUI controller (context
  // menus, screenshot menu, file chooser, Drive picker, or hotkey bubble).
  void CancelTransientUi();

  bool is_composebox_mode() const { return is_composebox_mode_; }
  void SetIsComposebox(bool is_composebox);
  void OnDismissMostVisited();

  void AddFileContext(const base::UnguessableToken& token,
                      searchbox::mojom::SelectedFileInfoPtr file_info);
  void AddScreenshotContextToken(const base::UnguessableToken& token);
  void OnContextualInputStatusChanged(
      const base::UnguessableToken& token,
      contextual_search::ContextUploadStatus status,
      std::optional<contextual_search::ContextUploadErrorType> error_type);
  contextual_search::ContextualSearchSessionHandle*
  GetOrCreateContextualSessionHandle();
  void ClearContextualSessionHandle();
  void FocusInput();
  void OnDemoted();
  std::vector<omnibox_everywhere::mojom::OtherEligibleProfileInfoPtr>
  BuildOtherEligibleProfilesForSwitch();
  void PushOtherEligibleProfilesForSwitch();
  // Switches to the profile identified by the opaque `profile_id` token from
  // `other_profile_paths_`, or opens the profile picker if sign-in is
  // required.
  void SwitchToProfile(const base::UnguessableToken& profile_id);

  OmniboxEverywhereFileSelector* file_selector_for_testing() const {
    return file_selector_.get();
  }

 private:
  // Whether this WebUI's WebContents is the popup owned by the UI manager,
  // rather than a tab or any other host. Production handlers are only bound
  // there.
  bool IsOwnedByUIManager() const;

  void OnComposeboxHandlerDisconnected();
  void ExecuteScreenshotCommand(
      int command_id,
      base::WeakPtr<ContextualSearchboxScreenshareController> controller);
  // Runs `task` now, or once the user accepts the one-time screenshot
  // disclosure.
  void RunAfterScreenshotDisclosure(base::OnceClosure task);
  // Opens the composebox in its pending upload state before a capture starts.
  // Returns false, after resetting the page, if AI Mode is no longer
  // available.
  bool OpenPendingComposebox();
  // Whether smart chips are enabled and the popup is visible, allowing the page
  // to list window chips and attach their windows.
  bool CanAccessWindowChips() const;
  // Whether the controller is ready to capture and attach a window chip.
  bool CanCaptureWindowChip() const;
  // Checks `CanCaptureWindowChip()` and records `kBusy` if a screenshare is
  // already in progress. Call only once per click stage.
  bool CanStartWindowChipCaptureOrRecordBusy();
  // Whether either handler has a screenshot in progress.
  bool IsAnyScreenshareInProgress() const;
  void CaptureWindowChip(omnibox_everywhere::WindowId window,
                         base::OnceCallback<void(bool attached)> callback);
  void StartWindowChipCapture(
      const content::DesktopMediaID& window,
      omnibox_everywhere::WindowChips::CaptureDoneCallback done);
  void OnScreenshotCaptureDone(
      const std::optional<base::UnguessableToken>& token);
  void OnContextUploadCanceled();
  void EnsureFileSelector(content::WebContents* web_contents);
  void ResetScreenshotMenu();
  void SynthesizeMouseMoveEvent();

  // Buffers upload status notifications that arrive while the WebUI is
  // transitioning to composebox mode before `composebox_handler_` is bound.
  // Flushed once `CreatePageHandler` instantiates `composebox_handler_`.
  struct PendingUploadStatus {
    base::UnguessableToken token;
    contextual_search::ContextUploadStatus status;
    std::optional<contextual_search::ContextUploadErrorType> error_type;
  };

  const raw_ptr<Profile> profile_;
  bool is_composebox_mode_ = false;
  bool context_upload_origin_was_searchbox_ = false;

  std::vector<PendingUploadStatus> pending_upload_statuses_;
  std::vector<base::UnguessableToken> pending_screenshot_tokens_;
  // Maps opaque per-session profile tokens sent to WebUI back to profile paths
  // so WebUI never passes raw filesystem paths over Mojo.
  base::flat_map<base::UnguessableToken, base::FilePath> other_profile_paths_;

  std::unique_ptr<ComposeboxEverywhereHandler> composebox_handler_;
  std::unique_ptr<OmniboxEverywhereHandler> omnibox_handler_;
  std::unique_ptr<OmniboxEverywherePageHandler> page_handler_;
  std::unique_ptr<MostVisitedHandler> most_visited_handler_;

  std::unique_ptr<omnibox_everywhere_debug::OmniboxEverywhereDebugPageHandler>
      debug_page_handler_;

  std::unique_ptr<user_education::HelpBubbleHandler> help_bubble_handler_;

  std::unique_ptr<contextual_search::ContextualSearchSessionHandle>
      shared_session_handle_;

  std::unique_ptr<ui::SimpleMenuModel> screenshot_menu_model_;
  std::unique_ptr<views::MenuModelAdapter> menu_model_adapter_;
  std::unique_ptr<views::MenuRunner> screenshot_menu_runner_;
  base::WeakPtr<ContextualSearchboxScreenshareController>
      active_screenshot_controller_;

  std::unique_ptr<OmniboxEverywhereFileSelector> file_selector_;
  // Null unless `kOmniboxEverywhereSmartChips` is enabled and the page handler
  // is bound.
  std::unique_ptr<omnibox_everywhere::WindowChips> window_chips_;
  std::unique_ptr<OmniboxContextMenu> context_menu_;
  mojo::Receiver<composebox::mojom::PageHandlerFactory>
      composebox_page_factory_receiver_{this};
  mojo::Receiver<most_visited::mojom::MostVisitedPageHandlerFactory>
      most_visited_page_factory_receiver_{this};
  mojo::Receiver<searchbox::mojom::PageHandlerFactory>
      searchbox_page_factory_receiver_{this};
  mojo::Receiver<omnibox_everywhere::mojom::PageHandlerFactory>
      page_factory_receiver_{this};
  mojo::Receiver<omnibox_everywhere_debug::mojom::PageHandlerFactory>
      debug_page_factory_receiver_{this};
  mojo::Receiver<help_bubble::mojom::HelpBubbleHandlerFactory>
      help_bubble_handler_factory_receiver_{this};

  base::WeakPtrFactory<OmniboxEverywhereUI> weak_factory_{this};

  WEB_UI_CONTROLLER_TYPE_DECL();
};

#endif  // CHROME_BROWSER_UI_WEBUI_OMNIBOX_EVERYWHERE_OMNIBOX_EVERYWHERE_UI_H_
