// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/web_apps/web_app_install_flow_dialog_delegate.h"

#include <algorithm>
#include <compare>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_is_test.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/metrics/user_metrics_action.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/apps/app_service/app_icon/app_icon_factory.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/intent_picker_tab_helper.h"
#include "chrome/browser/ui/page_action/page_action_controller.h"
#include "chrome/browser/ui/page_action/page_action_icon_type.h"
#include "chrome/browser/ui/url_identity.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/controls/site_icon_text_and_origin_view.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/icon_label_bubble_view.h"
#include "chrome/browser/ui/views/page_action/page_action_view_interface.h"
#include "chrome/browser/ui/views/web_apps/progress_delay.h"
#include "chrome/browser/ui/views/web_apps/web_app_icon_name_and_origin_view.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_intro_view.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_options_view.h"
#include "chrome/browser/ui/views/web_apps/web_app_install_progress_view.h"
#include "chrome/browser/ui/views/web_apps/web_app_views_utils.h"
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/browser/ui/web_applications/web_app_dialogs.h"
#include "chrome/browser/ui/web_applications/web_app_info_image_source.h"
#include "chrome/browser/web_applications/model/dialog_image_info.h"
#include "chrome/browser/web_applications/web_app_constants.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "chrome/browser/web_applications/web_app_install_info.h"
#include "chrome/browser/web_applications/web_app_pref_guardrails.h"
#include "chrome/browser/web_applications/web_app_screenshot_fetcher.h"
#include "chrome/common/url_constants.h"
#include "chrome/grit/browser_resources.h"
#include "chrome/grit/generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "components/webapps/browser/installable/ml_install_operation_tracker.h"
#include "components/webapps/common/constants.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "skia/ext/image_operations.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_map.h"
#include "ui/base/class_property.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_rep.h"
#include "ui/gfx/text_elider.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
// TODO(crbug.com/40147906): Enable gn check once it learns about conditional
// includes.
#include "components/metrics/structured/structured_events.h"  // nogncheck
#include "components/metrics/structured/structured_metrics_client.h"  // nogncheck
#endif

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/web_applications/os_integration/mac/web_app_shortcut_mac.h"
#include "chrome/browser/web_applications/os_integration/web_app_shortcut.h"
#endif

DEFINE_UI_CLASS_PROPERTY_TYPE(base::OneShotTimer*)

namespace web_app {

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kIntroViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kOptionsViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kProgressViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kSuccessfulViewId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kLearnMoreButtonId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kCancelButtonId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(WebAppInstallFlowDialogDelegate,
                                      kInstallButton);
DEFINE_CLASS_CUSTOM_ELEMENT_EVENT_TYPE(WebAppInstallFlowDialogDelegate,
                                       kInstalledPWAEventId);

std::ostream& operator<<(std::ostream& os, InstallDialogType type) {
  switch (type) {
    case InstallDialogType::kSimple:
      return os << "kSimple";
    case InstallDialogType::kDetailed:
      return os << "kDetailed";
    case InstallDialogType::kDiy:
      return os << "kDiy";
  }
  return os << "Unknown";
}

MaxAllowedShrinkage GetMaxAllowedShrinkage(InstallDialogType type) {
  switch (type) {
    case InstallDialogType::kSimple:
      return kSimpleMaxShrinkage;
    case InstallDialogType::kDetailed:
      return kDetailedMaxShrinkage;
    case InstallDialogType::kDiy:
      return kDiyMaxShrinkage;
  }
  return kSimpleMaxShrinkage;
}

std::ostream& operator<<(std::ostream& os, InstallOsType type) {
  switch (type) {
    case InstallOsType::kWin:
      return os << "kWin";
    case InstallOsType::kMac:
      return os << "kMac";
    case InstallOsType::kCros:
      return os << "kCros";
    case InstallOsType::kOther:
      return os << "kOther";
  }
  return os << "Unknown";
}

namespace {

// Startup grace period before layout-based autoclosing. Allows async geometry
// updates from the app shim to settle before deciding whether to autoclose this
// dialog based on its bounds.
constexpr base::TimeDelta kAppShimGracePeriod = base::Seconds(2);
base::TimeDelta g_app_shim_grace_period = kAppShimGracePeriod;

// Lets API-driven tests access the real timer through the dialog widget.
DEFINE_UI_CLASS_PROPERTY_KEY(base::OneShotTimer*,
                             kAppShimGraceTimerKey,
                             nullptr)

#if BUILDFLAG(IS_CHROMEOS)
namespace cros_events = metrics::structured::events::v2::cr_os_events;

int64_t ToLong(web_app::WebAppInstallStatus web_app_install_status) {
  return static_cast<int64_t>(web_app_install_status);
}
#endif

// The defaulted <=> compares fields in declaration order: not needing
// upscaling beats needing it, and within each group the smaller distance to
// the target wins.
struct BitmapSizeRank {
  bool needs_upscaling;
  SquareSizePx distance_to_target;

  auto operator<=>(const BitmapSizeRank&) const = default;
};

// Selects a bitmap for each supported scale factor, preferring one that
// doesn't require upscaling, and resizes it to the target pixel size.
gfx::ImageSkia CreateResizedIconImage(const UnorderedSizeToBitmap& bitmaps,
                                      int target_size_dp) {
  gfx::ImageSkia resized_image;
  if (bitmaps.empty()) {
    return resized_image;
  }

  for (const auto scale_factor : ui::GetSupportedResourceScaleFactors()) {
    const float scale = ui::GetScaleForResourceScaleFactor(scale_factor);
    const int target_size = base::saturated_cast<int>(target_size_dp * scale);

    const auto it = std::ranges::min_element(
        bitmaps, {}, [target_size](const auto& bitmap) -> BitmapSizeRank {
          const SquareSizePx size = bitmap.first;
          return {.needs_upscaling = size < target_size,
                  .distance_to_target = std::abs(size - target_size)};
        });
    SkBitmap bitmap = it->second;
    if (bitmap.width() != target_size) {
      bitmap = skia::ImageOperations::Resize(
          bitmap, skia::ImageOperations::RESIZE_BEST, target_size, target_size);
    }
    resized_image.AddRepresentation(gfx::ImageSkiaRep(bitmap, scale));
  }
  return resized_image;
}

// Creates a scoped highlight on the corresponding page action icon, if any.
// Returns nullopt if not found.
std::optional<std::variant<views::Button::ScopedAnchorHighlight,
                           page_actions::ScopedPageActionActivity>>
NewPageActionHighlight(content::WebContents& web_contents) {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(&web_contents);
  if (!tab) {
    return std::nullopt;
  }

  page_actions::PageActionController* page_action_controller =
      page_actions::PageActionController::From(tab);
  CHECK(page_action_controller);

  return page_action_controller->AddActivity(kActionInstallPwa);
}

// A callback can destroy `delegate` or close its widget before async
// teardown. Callers use this helper to avoid UI updates on a closed dialog.
bool IsDialogClosing(
    const base::WeakPtr<WebAppInstallFlowDialogDelegate>& delegate) {
  if (!delegate || !delegate->dialog_model() ||
      !delegate->dialog_model()->host()) {
    return true;
  }
  auto* host = static_cast<views::BubbleDialogModelHost*>(
      delegate->dialog_model()->host());
  return !host->GetWidget() || host->GetWidget()->IsClosed();
}

// Checks that the element identified by `id` fits unclipped within its
// ancestor viewports inside `contents_view`. When `require_drawn` is false,
// missing or hidden elements are treated as non-failing so invisible steps do
// not trigger dismissal before being shown.
bool IsElementFullyVisible(views::View* contents_view,
                           ui::ElementContext context,
                           ui::ElementIdentifier id,
                           bool require_drawn) {
  if (!contents_view) {
    return !require_drawn;
  }
  views::View* view = nullptr;
  for (views::View* candidate :
       views::ElementTrackerViews::GetInstance()->GetAllMatchingViews(
           id, context, /*require_visible=*/require_drawn)) {
    if (contents_view->Contains(candidate) &&
        (!require_drawn || candidate->IsDrawn())) {
      view = candidate;
      break;
    }
  }
  if (!view || !view->IsDrawn()) {
    return !require_drawn;
  }
  return !view->size().IsEmpty() &&
         view->GetVisibleBounds() == view->GetLocalBounds();
}

// Resets any vertically scrolled `ScrollView` within `root` back to the top.
// Returns true if any scroll offset was adjusted.
bool ResetVerticalScrollIfNeeded(views::View* root) {
  if (!root) {
    return false;
  }
  bool scrolled = false;
  if (auto* scroll_view = views::AsViewClass<views::ScrollView>(root)) {
    if (scroll_view->CurrentOffset().y() > 0.0f) {
      scroll_view->ScrollToOffset(gfx::PointF(0, 0));
      scrolled = true;
    }
  }
  for (views::View* child : root->children()) {
    scrolled |= ResetVerticalScrollIfNeeded(child);
  }
  return scrolled;
}

}  // namespace

WebAppInstallFlowDialogDelegate::WebAppInstallFlowDialogDelegate(
    content::WebContents* web_contents,
    std::unique_ptr<WebAppInstallInfo> install_info,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    WebAppInstallationAcceptanceCallback callback,
    PwaInProductHelpState iph_state,
    PrefService* prefs,
    feature_engagement::Tracker* tracker,
    InstallDialogType dialog_type,
    InstallOsType os_type,
    std::unique_ptr<ProgressDelay> progress_delay)
    : WebAppModalDialogDelegate(web_contents),
      os_type_(os_type),
      install_info_(std::move(install_info)),
      install_tracker_(std::move(install_tracker)),
      callback_(std::move(callback)),
      iph_state_(std::move(iph_state)),
      prefs_(prefs),
      tracker_(tracker),
      dialog_type_(dialog_type),
      page_action_highlight_(NewPageActionHighlight(CHECK_DEREF(web_contents))),
      progress_delay_(std::move(progress_delay)) {
  CHECK(install_info_);
  app_id_ = GenerateAppIdFromManifestId(install_info_->manifest_id());
  CHECK(install_tracker_);
  CHECK(prefs_);
  CHECK(progress_delay_);
}

WebAppInstallFlowDialogDelegate::~WebAppInstallFlowDialogDelegate() {
  if (dialog_widget_) {
    dialog_widget_->ClearProperty(kAppShimGraceTimerKey);
  }
  MaybeRestoreFocusToInstallPageAction();
}

bool WebAppInstallFlowDialogDelegate::AdvanceToNextStepOrClose() {
  CHECK(dialog_model() && dialog_model()->host());

  // Early exits return true so `DialogDelegate` keeps `already_started_close_`
  // true after a synchronous close.
  base::WeakPtr<WebAppInstallFlowDialogDelegate> weak_this = AsWeakPtr();
  if (IsDialogClosing(weak_this)) {
    return true;
  }

  auto* host =
      static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
  views::Widget* widget = host->GetWidget();

  if (current_step_ == InstallDialogStep::kInstallDialog ||
      current_step_ == InstallDialogStep::kInstallerOptions) {
    if (!widget) {
      return false;
    }
    if (!IsDialogLayoutSafe(widget)) {
      if (IsDialogClosing(weak_this)) {
        return true;
      }
      // During the grace period, a clipped dialog may remain open while bounds
      // settle. Block advancement without dismissing.
      if (use_app_shim_workaround_ && app_shim_grace_timer_.IsRunning()) {
        return false;
      }
#if BUILDFLAG(IS_MAC)
      // Ignore transient 1x1 placeholder bounds from the app shim.
      if (widget->GetWindowBoundsInScreen() == gfx::Rect(0, 0, 1, 1)) {
        return false;
      }
#endif
      // If the user scrolled down (e.g. to read a detailed description or
      // inspect screenshots), scroll back to the top so the app title and
      // origin are clearly visible before confirming.
      if (ResetVerticalScrollIfNeeded(widget->GetContentsView())) {
        widget->LayoutRootViewIfNecessary();
        if (IsDialogClosing(weak_this)) {
          return true;
        }
        if (IsDialogLayoutSafe(widget)) {
          return false;
        }
        if (IsDialogClosing(weak_this)) {
          return true;
        }
      }
      // Layout cannot recover (e.g. viewport too small or permanently clipped);
      // dismiss the dialog rather than leaving an enabled button unresponsive.
      CloseDialogAsIgnored();
      return true;
    }
    if (IsDialogClosing(weak_this)) {
      return true;
    }
  }

  // Update install dialog step.
  switch (current_step_) {
    case InstallDialogStep::kInstallDialog:
      // The installer options view is not available on other OSes apart from
      // Windows, Mac and ChromeOS, so skip that here.
      if (os_type_ == InstallOsType::kOther) {
        MeasureAcceptUserActionsForInstallDialog();
        current_step_ = InstallDialogStep::kProgress;
      } else {
        current_step_ = InstallDialogStep::kInstallerOptions;
      }
      break;

    case InstallDialogStep::kInstallerOptions:
      MeasureAcceptUserActionsForInstallDialog();
      current_step_ = InstallDialogStep::kProgress;
      break;

    case InstallDialogStep::kProgress:
      current_step_ = InstallDialogStep::kSuccessful;
      break;

    case InstallDialogStep::kSuccessful:
      // Record this action because clicking the "Open tab in app" button on
      // this success step opens the newly installed app.
      base::RecordAction(base::UserMetricsAction("WebAppDialogOpenedApp"));
      base::UmaHistogramEnumeration(
          "WebApp.InstallFlow.SuccessStepAction",
          InstallFlowSuccessStepAction::kOpenAppClicked);
      if (reparent_closure_) {
        std::move(reparent_closure_).Run();
      }
      return true;
  }

  // Clear focus before updating buttons and views.
  // This ensures that:
  // 1) A fresh focus event fires when a button is focused again on the next
  //    step.
  // 2) Hiding dialog buttons on the Progress step does not cause FocusManager
  //    to advance focus to another view in the browser.
  // Additionally, only clear focus when it is within the dialog so we do not
  // take focus away if the user moved focus elsewhere in the browser (e.g. the
  // omnibox).
  if (widget) {
    if (views::FocusManager* focus_manager = widget->GetFocusManager()) {
      views::View* focused_view = focus_manager->GetFocusedView();
      if (focused_view && widget->GetRootView() &&
          widget->GetRootView()->Contains(focused_view)) {
        focus_manager->ClearFocus();
      }
    }
  }

  // Actions based on the new current_step_
  switch (current_step_) {
    case InstallDialogStep::kInstallDialog:
      break;

    case InstallDialogStep::kInstallerOptions: {
      // Only DIY installs allow editing the app title on the intro step.
      if (dialog_type_ == InstallDialogType::kDiy && options_view_) {
        options_view_->SetAppTitle(text_field_contents_);
      }
      ui::DialogModel::Button* ok_button =
          dialog_model()->GetButtonByUniqueId(kInstallButton);
      if (ok_button) {
        dialog_model()->SetButtonLabel(ok_button,
                                       l10n_util::GetStringUTF16(IDS_INSTALL));
      }
      break;
    }

    case InstallDialogStep::kProgress: {
      // `OnAccept()` needs `kInstallButton` visible for `ui::ElementTracker`,
      // and can synchronously close the dialog and destroy `this`.
      OnAccept();
      if (IsDialogClosing(weak_this)) {
        return true;
      }

      // Hide buttons on progress step.
      dialog_model()->SetVisible(kLearnMoreButtonId, false);
      dialog_model()->SetVisible(kInstallButton, false);
      dialog_model()->SetVisible(kCancelButtonId, false);
      break;
    }

    case InstallDialogStep::kSuccessful: {
      ui::DialogModel::Button* ok_button =
          dialog_model()->GetButtonByUniqueId(kInstallButton);
      if (ok_button) {
        dialog_model()->SetButtonLabel(
            ok_button,
            l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_SUCCESS_OPEN_APP));
      }
      ui::DialogModel::Button* cancel_button =
          dialog_model()->GetButtonByUniqueId(kCancelButtonId);
      if (cancel_button) {
        dialog_model()->SetButtonLabel(
            cancel_button,
            os_type_ == InstallOsType::kMac
                ? l10n_util::GetStringUTF16(IDS_DOWNLOAD_LINK_SHOW)
                : l10n_util::GetStringUTF16(IDS_CLOSE));
      }
      dialog_model()->SetVisible(kInstallButton, true);
      dialog_model()->SetVisible(kCancelButtonId, true);
      break;
    }
  }

  dialog_model()->SetVisible(
      kIntroViewId, current_step_ == InstallDialogStep::kInstallDialog);
  dialog_model()->SetVisible(
      kOptionsViewId, current_step_ == InstallDialogStep::kInstallerOptions);
  dialog_model()->SetVisible(kProgressViewId,
                             current_step_ == InstallDialogStep::kProgress);
  dialog_model()->SetVisible(kSuccessfulViewId,
                             current_step_ == InstallDialogStep::kSuccessful);

  UpdateDialogTitleAndHeader(current_step_);
  if (current_step_ == InstallDialogStep::kInstallerOptions &&
      !(use_app_shim_workaround_ && app_shim_grace_timer_.IsRunning())) {
    widget = host->GetWidget();
    if (widget && !IsDialogLayoutSafe(widget)) {
      if (!IsDialogClosing(weak_this)) {
        CloseDialogAsIgnored();
      }
      return true;
    }
  }
  UpdateFocusAndAnnounceStep(current_step_);

  if (current_step_ == InstallDialogStep::kProgress) {
    // This call runs last so a synchronous zero-delay timer advance to
    // `kSuccessful` keeps its buttons visible.
    progress_delay_->Start(base::BindRepeating(
        &WebAppInstallFlowDialogDelegate::OnProgress, weak_this));
    if (IsDialogClosing(weak_this)) {
      return true;
    }
  }
  return false;
}

void WebAppInstallFlowDialogDelegate::OnLearnMoreButtonClicked() {
  // "Learn more" dismisses the install prompt. The dialog must be closed before
  // the help page is opened: opening it in a new foreground tab hides the tab
  // that triggered the install, which makes the pending install command abort
  // itself as cancelled before the dialog's own close can decline the install
  // through `callback_`. The page's BeforeInstallPromptEvent.userChoice would
  // then never resolve.
  //
  // Closing the dialog synchronously runs the dialog's close action (declining
  // the install command via `callback_`) and destroys `this`. Cache the
  // WebContents pointer beforehand as accessing `web_contents()` later would
  // be an use-after-free.
  base::WeakPtr<content::WebContents> contents = web_contents()->GetWeakPtr();
  CloseDialogAsIgnored();

  if (contents) {
    contents->OpenURL(content::OpenURLParams::CreateBrowserInitiated(
                          GURL(chrome::kInstallDialogFlowLearnMoreURL),
                          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
                          ui::PAGE_TRANSITION_LINK),
                      base::DoNothing());
  }
}

void WebAppInstallFlowDialogDelegate::OnAccept() {
  if (options_view_) {
    // Pin to Shelf and Pin to Taskbar cannot both be true at the same time
    // because they're only set in different OS configurations, so this should
    // be fine.
    install_info_->add_to_quick_launch_bar =
        options_view_->IsPinToShelfChecked() ||
        options_view_->IsPinToTaskBarChecked();
    install_info_->add_to_desktop =
        options_view_->IsAddDesktopShortcutChecked();
  }

  if (iph_state_ == PwaInProductHelpState::kShown) {
    webapps::AppId app_id =
        GenerateAppIdFromManifestId(install_info_->manifest_id());
    WebAppPrefGuardrails::GetForDesktopInstallIph(prefs_).RecordAccept(app_id);
    tracker_->NotifyEvent(feature_engagement::events::kDesktopPwaInstalled);
  }

#if BUILDFLAG(IS_CHROMEOS)
  const webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(install_info_->manifest_id());
  metrics::structured::StructuredMetricsClient::Record(
      cros_events::AppDiscovery_Browser_AppInstallDialogResult()
          .SetWebAppInstallStatus(
              ToLong(web_app::WebAppInstallStatus::kAccepted))
          .SetAppId(app_id));
#endif  // BUILDFLAG(IS_CHROMEOS)

  // DIY apps get their name from the DIY install dialog and are always set to
  // open in a new window.
  if (dialog_type_ == InstallDialogType::kDiy) {
    CHECK(!text_field_contents_.empty());
    install_info_->title = text_field_contents_;
    install_info_->user_display_mode =
        web_app::mojom::UserDisplayMode::kStandalone;
  }

  // The password manager PWA installation tutorial requires the
  // `kInstalledPWAEventId` event to be fired when installing the PWA.
  // `chrome://password-manager/` has no screenshots so it opens `kSimple`,
  // while manifests with screenshots open `kDetailed`.
  // See `kPasswordManagerTutorialMetricPrefix` in
  // `MaybeRegisterChromeTutorials()` for more information.
  if (dialog_type_ == InstallDialogType::kSimple ||
      dialog_type_ == InstallDialogType::kDetailed) {
    if (dialog_model() && dialog_model()->host()) {
      auto* host =
          static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
      if (views::Widget* widget = host->GetWidget()) {
        auto* element_tracker = ui::ElementTracker::GetElementTracker();
        auto* element_framework = ui::ElementTracker::GetFrameworkDelegate();
        CHECK(element_tracker);
        ui::ElementContext context =
            views::ElementTrackerViews::GetContextForWidget(widget);
        auto* ok_button =
            element_tracker->GetFirstMatchingElement(kInstallButton, context);
        if (ok_button && element_framework) {
          element_framework->NotifyCustomEvent(ok_button, kInstalledPWAEventId);
        }
      }
    }
  }

  CHECK(callback_);
  CHECK(install_tracker_);
  install_tracker_->ReportResult(webapps::MlInstallUserResponse::kAccepted);
  received_user_response_ = true;
  base::UmaHistogramEnumeration(
      "WebApp.InstallConfirmation.CloseReason",
      views::Widget::ClosedReason::kAcceptButtonClicked);

  bool should_auto_respond_for_test = false;
  InstallDialogTestResponse auto_response =
      GetPwaInstallationDialogAutoResponseForTesting();  // IN-TEST
  if (auto_response != InstallDialogTestResponse::kNone) {
    if (auto_response == InstallDialogTestResponse::kAcceptAndLaunch ||
        auto_response == InstallDialogTestResponse::kAcceptNoLaunch) {
      should_auto_respond_for_test = true;
    }
  }

  auto result_callback =
      should_auto_respond_for_test
          ? base::BindOnce(&WebAppInstallFlowDialogDelegate::
                               OnAutoAcceptInstallResultForTesting,  // IN-TEST
                           AsWeakPtr())
          : base::BindOnce(&WebAppInstallFlowDialogDelegate::OnInstallResult,
                           AsWeakPtr());

  std::move(callback_).Run(true, std::move(install_info_),
                           std::move(result_callback));
}

void WebAppInstallFlowDialogDelegate::OnCancel() {
  if (!received_user_response_) {
    CHECK(install_tracker_);
    install_tracker_->ReportResult(webapps::MlInstallUserResponse::kCancelled);
    received_user_response_ = true;
    base::UmaHistogramEnumeration(
        "WebApp.InstallConfirmation.CloseReason",
        views::Widget::ClosedReason::kCancelButtonClicked);
  }
  MeasureMetricsOnDialogClose(/*was_closed_by_user_action=*/true);
}

void WebAppInstallFlowDialogDelegate::OnClose() {
  if (!received_user_response_) {
    CHECK(install_tracker_);
    install_tracker_->ReportResult(webapps::MlInstallUserResponse::kIgnored);
    received_user_response_ = true;
    base::UmaHistogramEnumeration(
        "WebApp.InstallConfirmation.CloseReason",
        views::Widget::ClosedReason::kCloseButtonClicked);
  }
  MeasureMetricsOnDialogClose(/*was_closed_by_user_action=*/true);
}

void WebAppInstallFlowDialogDelegate::OnDestroyed() {
  if (received_user_response_) {
    return;
  }
  received_user_response_ = true;
  CHECK(install_tracker_);
  install_tracker_->ReportResult(webapps::MlInstallUserResponse::kIgnored);
  base::UmaHistogramEnumeration("WebApp.InstallConfirmation.CloseReason",
                                views::Widget::ClosedReason::kUnspecified);
  MeasureMetricsOnDialogClose(/*was_closed_by_user_action=*/false);
}

void WebAppInstallFlowDialogDelegate::OnTextFieldChangedMaybeUpdateButton(
    const std::u16string& text_field_contents) {
  text_field_contents_ = text_field_contents;
  if (!dialog_model() || !dialog_model()->host()) {
    return;
  }

  ui::DialogModel::Button* ok_button = nullptr;
  if (dialog_model()->HasField(kInstallButton)) {
    ok_button = dialog_model()->GetButtonByUniqueId(kInstallButton);
  }

  if (ok_button) {
    dialog_model()->SetButtonEnabled(ok_button,
                                     /*enabled=*/!text_field_contents.empty());
  }
}

void WebAppInstallFlowDialogDelegate::OnWidgetBoundsChanged(
    views::Widget* widget,
    const gfx::Rect& new_bounds) {
  if (use_app_shim_workaround_ && app_shim_grace_timer_.IsRunning()) {
    return;
  }
#if BUILDFLAG(IS_MAC)
  // The app shim can asynchronously report this initial 1x1 placeholder after
  // the dialog is sized (see crbug.com/567218109); ignore it here so step-2
  // layout checks don't inspect stale placeholder bounds.
  if (widget->GetWindowBoundsInScreen() == gfx::Rect(0, 0, 1, 1)) {
    return;
  }
#endif
  bool should_close = IsWidgetCurrentSizeSmallerThanPreferredSize(
      widget, GetMaxAllowedShrinkage(dialog_type_));
  if (!should_close && current_step_ == InstallDialogStep::kInstallerOptions &&
      (os_type_ == InstallOsType::kMac || os_type_ == InstallOsType::kCros)) {
    // `IsWidgetCurrentSizeSmallerThanPreferredSize()` only inspects the intro
    // origin label; also guard step 2's drawn title and origin labels against
    // clipping.
    views::View* contents_view = widget->GetContentsView();
    const ui::ElementContext context =
        views::ElementTrackerViews::GetContextForWidget(widget);
    should_close =
        !IsElementFullyVisible(contents_view, context,
                               WebAppInstallOptionsView::kAppTitleLabelId,
                               /*require_drawn=*/false) ||
        !IsElementFullyVisible(contents_view, context,
                               WebAppInstallOptionsView::kOriginLabelId,
                               /*require_drawn=*/false);
  }
  if (should_close) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&WebAppInstallFlowDialogDelegate::CloseDialogAsIgnored,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

bool WebAppInstallFlowDialogDelegate::IsDialogLayoutSafe(
    views::Widget* widget) const {
  // Give the widget a chance to recover to potentially safe bounds before we
  // check its layout.
  widget->LayoutRootViewIfNecessary();

  if (widget->GetWindowBoundsInScreen() == gfx::Rect(0, 0, 1, 1) ||
      IsWidgetCurrentSizeSmallerThanPreferredSize(
          widget, GetMaxAllowedShrinkage(dialog_type_))) {
    return false;
  }

  views::View* contents_view = widget->GetContentsView();
  const ui::ElementContext context =
      views::ElementTrackerViews::GetContextForWidget(widget);

  // TODO(crbug.com/567218109): `InstallDialogType::kDiy` uses
  // `SiteIconTextAndOriginView`, which does not set
  // `kSimpleInstallDialogAppTitle` / `kSimpleInstallDialogAppInfoLabel` and
  // relies on the size check above.
  if (current_step_ == InstallDialogStep::kInstallDialog &&
      dialog_type_ != InstallDialogType::kDiy) {
    return IsElementFullyVisible(contents_view, context,
                                 kSimpleInstallDialogAppTitle,
                                 /*require_drawn=*/true) &&
           IsElementFullyVisible(contents_view, context,
                                 kSimpleInstallDialogAppInfoLabel,
                                 /*require_drawn=*/true);
  }

  if (current_step_ == InstallDialogStep::kInstallerOptions &&
      (os_type_ == InstallOsType::kMac || os_type_ == InstallOsType::kCros)) {
    return IsElementFullyVisible(contents_view, context,
                                 WebAppInstallOptionsView::kAppTitleLabelId,
                                 /*require_drawn=*/true) &&
           IsElementFullyVisible(contents_view, context,
                                 WebAppInstallOptionsView::kOriginLabelId,
                                 /*require_drawn=*/true);
  }

  // Other steps, DIY intro, and Windows options (without an app title/origin
  // row) rely on the size checks above.
  return true;
}

void WebAppInstallFlowDialogDelegate::OnAppShimGraceExpired() {
  if (!dialog_widget_) {
    return;
  }
  if (!IsDialogLayoutSafe(dialog_widget_.get())) {
    CloseDialogAsIgnored();
  }
}

base::AutoReset<base::TimeDelta>
WebAppInstallFlowDialogDelegate::SetAppShimGracePeriodForTesting(
    base::TimeDelta period) {
  CHECK_IS_TEST();
  CHECK(!period.is_negative());
  return base::AutoReset<base::TimeDelta>(&g_app_shim_grace_period, period);
}

base::OneShotTimer&
WebAppInstallFlowDialogDelegate::GetAppShimGraceTimerForTesting(
    views::Widget* widget) {
  CHECK_IS_TEST();
  CHECK(widget);
  return CHECK_DEREF(widget->GetProperty(kAppShimGraceTimerKey));
}

void WebAppInstallFlowDialogDelegate::CloseDialogAsIgnored() {
  if (!dialog_model() || !dialog_model()->host()) {
    return;
  }
  dialog_model()->host()->Close();
}

base::WeakPtr<WebAppModalDialogDelegate>
WebAppInstallFlowDialogDelegate::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void WebAppInstallFlowDialogDelegate::MeasureMetricsOnDialogClose(
    bool was_closed_by_user_action) {
  if (was_closed_by_user_action) {
    MeasureCloseUserActionsForInstallDialog();
    base::UmaHistogramEnumeration("WebApp.InstallFlow.DropOffStep",
                                  current_step_);
  }
  if (iph_state_ == PwaInProductHelpState::kShown && install_info_) {
    webapps::AppId app_id =
        GenerateAppIdFromManifestId(install_info_->manifest_id());
    WebAppPrefGuardrails::GetForDesktopInstallIph(prefs_).RecordIgnore(
        app_id, base::Time::Now());
  }

  if (install_info_ && callback_) {
    // If |install_info_| is populated, then the dialog was not accepted.
#if BUILDFLAG(IS_CHROMEOS)
    const webapps::AppId app_id =
        web_app::GenerateAppIdFromManifestId(install_info_->manifest_id());
    metrics::structured::StructuredMetricsClient::Record(
        cros_events::AppDiscovery_Browser_AppInstallDialogResult()
            .SetWebAppInstallStatus(
                ToLong(web_app::WebAppInstallStatus::kCancelled))
            .SetAppId(app_id));
#endif  // BUILDFLAG(IS_CHROMEOS)
    std::move(callback_).Run(false, std::move(install_info_),
                             base::DoNothing());
  }
}

void WebAppInstallFlowDialogDelegate::
    MeasureAcceptUserActionsForInstallDialog() {
  std::string accept_dialog_metric_name;
  switch (dialog_type_) {
    case InstallDialogType::kDetailed:
      accept_dialog_metric_name = "WebAppDetailedDialogAccepted";
      break;
    case InstallDialogType::kSimple:
      accept_dialog_metric_name = "WebAppSimpleDialogAccepted";
      break;
    case InstallDialogType::kDiy:
      accept_dialog_metric_name = "WebAppDiyDialogAccepted";
      break;
  }
  base::RecordAction(
      base::UserMetricsAction(accept_dialog_metric_name.c_str()));
}

void WebAppInstallFlowDialogDelegate::
    MeasureCloseUserActionsForInstallDialog() {
  bool is_cancelled = (current_step_ == InstallDialogStep::kInstallDialog ||
                       current_step_ == InstallDialogStep::kInstallerOptions);

  std::string metric_name;
  switch (dialog_type_) {
    case InstallDialogType::kDetailed:
      metric_name = is_cancelled ? "WebAppDetailedDialogCancelled"
                                 : "WebAppDetailedDialogClosed";
      break;
    case InstallDialogType::kSimple:
      metric_name = is_cancelled ? "WebAppSimpleDialogCancelled"
                                 : "WebAppSimpleDialogClosed";
      break;
    case InstallDialogType::kDiy:
      metric_name =
          is_cancelled ? "WebAppDiyDialogCancelled" : "WebAppDiyDialogClosed";
      break;
  }
  base::RecordAction(base::UserMetricsAction(metric_name.c_str()));
}

// On generic steps/OSes, this triggers standard cancellation of Install Dialog.
// On macOS during the Success step, this button is relabeled to "Show in
// Finder", which triggers an async lookup to reveal the app bundle before the
// dialog closes.
void WebAppInstallFlowDialogDelegate::OnCancelOrCloseClicked() {
  if (current_step_ == InstallDialogStep::kSuccessful) {
    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents());
    IntentPickerTabHelper* helper =
        tab ? IntentPickerTabHelper::From(tab) : nullptr;
    if (helper) {
      helper->MaybeShowIntentPickerIcon();
    }

    if (os_type_ == InstallOsType::kMac) {
#if BUILDFLAG(IS_MAC)
      internals::GetShortcutIOTaskRunner()->PostTask(
          FROM_HERE, base::BindOnce(&RevealAppShimInFinder, app_id_));
#endif
      base::RecordAction(
          base::UserMetricsAction("WebAppInstallDialogShowInFinderClicked"));
      base::UmaHistogramEnumeration(
          "WebApp.InstallFlow.SuccessStepAction",
          InstallFlowSuccessStepAction::kShowInFinderClicked);
    } else {
      base::UmaHistogramEnumeration(
          "WebApp.InstallFlow.SuccessStepAction",
          InstallFlowSuccessStepAction::kCloseClicked);
    }
  }

  OnCancel();
}

// Updates dialog title based on current step.
void WebAppInstallFlowDialogDelegate::UpdateDialogTitleAndHeader(
    InstallDialogStep step) {
  std::u16string title;
  switch (step) {
    case InstallDialogStep::kInstallDialog:
      NOTREACHED();
    case InstallDialogStep::kInstallerOptions:
      title = l10n_util::GetStringUTF16(dialog_type() == InstallDialogType::kDiy
                                            ? IDS_DIY_APP_INSTALL_DIALOG_TITLE
                                            : IDS_INSTALL_PWA_DIALOG_TITLE);
      break;
    case InstallDialogStep::kProgress:
      title = l10n_util::GetStringUTF16(IDS_INSTALL_PWA_DIALOG_INSTALLING);
      break;
    case InstallDialogStep::kSuccessful:
      title = l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_SUCCESS_TITLE);
      break;
  }

  CHECK(dialog_model() && dialog_model()->host());
  auto* host =
      static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
  host->SetTitle(title);
  host->SetAccessibleTitle(title);
  // Clear the subtitle for all subsequent steps.
  host->SetSubtitle(std::u16string());

  // Clear the header for all subsequent steps.
  if (host->GetBubbleFrameView()) {
    host->GetBubbleFrameView()->SetHeaderView(nullptr);
  }
}

void WebAppInstallFlowDialogDelegate::UpdateFocusAndAnnounceStep(
    InstallDialogStep step) {
  CHECK(dialog_model() && dialog_model()->host());
  auto* host =
      static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
  views::Widget* widget = host->GetWidget();

  switch (step) {
    case InstallDialogStep::kInstallDialog:
      NOTREACHED();
    case InstallDialogStep::kInstallerOptions:
      if (widget && widget->GetRootView()) {
        widget->GetRootView()->GetViewAccessibility().AnnouncePolitely(
            l10n_util::GetStringUTF16(dialog_type() == InstallDialogType::kDiy
                                          ? IDS_DIY_APP_INSTALL_DIALOG_TITLE
                                          : IDS_INSTALL_PWA_DIALOG_TITLE));
      }
      if (views::View* cancel_button = host->GetCancelButton()) {
        cancel_button->RequestFocus();
      }
      break;
    case InstallDialogStep::kProgress:
      if (widget && widget->GetRootView()) {
        widget->GetRootView()->GetViewAccessibility().AnnouncePolitely(
            l10n_util::GetStringUTF16(IDS_INSTALL_PWA_DIALOG_INSTALLING));
      }
      break;
    case InstallDialogStep::kSuccessful:
      if (widget && widget->GetRootView()) {
        widget->GetRootView()->GetViewAccessibility().AnnouncePolitely(
            l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_SUCCESS_TITLE));
      }
      // Only move focus to the primary button if focus was not moved outside
      // the dialog (e.g. to the omnibox) during the progress step. If the
      // top-level widget is inactive, update the stored focus view instead of
      // calling `RequestFocus()` so we do not activate the browser window.
      if (views::FocusManager* focus_manager =
              widget ? widget->GetFocusManager() : nullptr) {
        views::View* focused_view = focus_manager->GetFocusedView();
        if (!focused_view) {
          focused_view = focus_manager->GetStoredFocusView();
        }
        if (!focused_view || (widget->GetRootView() &&
                              widget->GetRootView()->Contains(focused_view))) {
          if (views::View* ok_button = host->GetOkButton()) {
            views::Widget* top_level_widget = widget->GetTopLevelWidget();
            if (top_level_widget && !top_level_widget->IsActive()) {
              focus_manager->SetStoredFocusView(ok_button);
            } else {
              ok_button->RequestFocus();
            }
          }
        }
      }
      break;
  }
}

void WebAppInstallFlowDialogDelegate::UpdateProgressAndMaybeAdvance() {
  if (current_step_ != InstallDialogStep::kProgress) {
    return;
  }
  double percent =
      timer_percentage_.value_or(1.0) * 0.9 + (install_success_ ? 0.1 : 0);
  if (progress_view_) {
    progress_view_->SetProgressValue(percent);
  }

  if (!timer_percentage_.has_value() && install_success_) {
    AdvanceToNextStepOrClose();
  }
}

void WebAppInstallFlowDialogDelegate::OnInstallResult(
    bool success,
    base::OnceClosure reparent_closure) {
  if (!success) {
    CloseDialogAsIgnored();
    return;
  }
  install_success_ = true;
  reparent_closure_ = std::move(reparent_closure);
  UpdateProgressAndMaybeAdvance();
}

void WebAppInstallFlowDialogDelegate::AcceptForTesting() {  // IN-TEST
  CHECK_IS_TEST();
  // Set a test default app title for DIY apps that fills the text field
  if (dialog_type_ == InstallDialogType::kDiy && text_field_contents_.empty()) {
    text_field_contents_ = install_info_->title.value();
  }

  // Directly trigger the installation.
  OnAccept();
}

void WebAppInstallFlowDialogDelegate::
    OnAutoAcceptInstallResultForTesting(  // IN-TEST
        bool success,
        base::OnceClosure reparent_closure) {  // IN-TEST
  CHECK_IS_TEST();

  if (GetPwaInstallationDialogAutoResponseForTesting() ==  // IN-TEST
          InstallDialogTestResponse::kAcceptAndLaunch &&
      success && reparent_closure) {
    std::move(reparent_closure).Run();
  } else {
    // Close the dialog after installation completes when auto-accepting without
    // launching. Since `OnAccept()` already recorded `kAcceptButtonClicked`,
    // calling `DeclineForTesting()` here only dismisses the widget.
    DeclineForTesting();  // IN-TEST
  }
}

void WebAppInstallFlowDialogDelegate::DeclineForTesting() {  // IN-TEST
  CHECK_IS_TEST();
  if (dialog_model() && dialog_model()->host()) {
    auto* host =
        static_cast<views::BubbleDialogModelHost*>(dialog_model()->host());
    host->CancelDialog();
  }
}

void WebAppInstallFlowDialogDelegate::OnProgress(
    std::optional<double> percent) {
  timer_percentage_ = percent;
  UpdateProgressAndMaybeAdvance();
}

// Builds and shows an install dialog flow according to the install_type.
base::WeakPtr<WebAppInstallFlowDialogDelegate>
WebAppInstallFlowDialogDelegate::Show(
    content::WebContents* web_contents,
    std::unique_ptr<WebAppInstallInfo> install_info,
    std::unique_ptr<webapps::MlInstallOperationTracker> install_tracker,
    WebAppInstallationAcceptanceCallback callback,
    PwaInProductHelpState iph_state,
    base::WeakPtr<WebAppScreenshotFetcher> screenshot_fetcher,
    bool show_initiating_origin,
    InstallDialogType install_type,
    InstallOsType os_type,
    std::unique_ptr<ProgressDelay> progress_delay,
    std::optional<ui::ImageModel> folder_image_model,
    std::optional<std::u16string> folder_label) {
  BrowserWindowInterface* browser =
      web_contents ? GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
                         web_contents)
                   : nullptr;
  const web_modal::WebContentsModalDialogManager* manager =
      web_contents ? web_modal::WebContentsModalDialogManager::FromWebContents(
                         web_contents)
                   : nullptr;
  if (!browser || !manager || manager->IsDialogActive()) {
    CHECK(install_tracker);
    install_tracker.reset();
    std::move(callback).Run(/*user_accepted=*/false, nullptr,
                            base::DoNothing());
    return nullptr;
  }

  auto* browser_context = web_contents->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(browser_context);
  PrefService* prefs = profile->GetPrefs();
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForBrowserContext(browser_context);

  DialogImageInfo dialog_image_info =
      install_info->GetIconBitmapsForSecureSurfaces();

  // For Install Options view, we need a larger icon image.
  gfx::ImageSkia icon_image_80 =
      CreateResizedIconImage(dialog_image_info.bitmaps, kLargeImageSize);

  gfx::ImageSkia icon_image_32(
      std::make_unique<WebAppInfoImageSource>(
          kIconSize, std::move(dialog_image_info.bitmaps)),
      gfx::Size(kIconSize, kIconSize));

  std::u16string title = install_info->title.value();
  GURL start_url = install_info->start_url();
  const std::u16string description = gfx::TruncateString(
      install_info->description.value(), webapps::kMaximumDescriptionLength,
      gfx::CHARACTER_BREAK);

  url::Origin initiating_origin;
  if (show_initiating_origin) {
    if (install_info && install_info->installed_by.has_value()) {
      initiating_origin = url::Origin::Create(*install_info->installed_by);
    } else {
      initiating_origin =
          web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
    }
  }

#if BUILDFLAG(IS_CHROMEOS)
  const webapps::AppId app_id =
      web_app::GenerateAppIdFromManifestId(install_info->manifest_id());
  metrics::structured::StructuredMetricsClient::Record(
      cros_events::AppDiscovery_Browser_AppInstallDialogShown().SetAppId(
          app_id));
#endif  // BUILDFLAG(IS_CHROMEOS)

  auto delegate = std::make_unique<WebAppInstallFlowDialogDelegate>(
      web_contents, std::move(install_info), std::move(install_tracker),
      std::move(callback), std::move(iph_state), prefs, tracker, install_type,
      os_type, std::move(progress_delay));
  auto delegate_weak_ptr = delegate->AsWeakPtr();
#if BUILDFLAG(IS_MAC)
  // Enable the app-shim workaround only for simple dialogs in standalone
  // macOS app windows. Explicitly scope this to the simple dialog, as web
  // install does not currently support the other dialog types, and
  // crbug.com/572892450 tracks the all-up fix for all types.
  if (install_type == InstallDialogType::kSimple &&
      os_type == InstallOsType::kMac) {
    tabs::TabInterface* tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents);
    delegate->use_app_shim_workaround_ =
        tab && AppBrowserController::IsWebApp(tab->GetBrowserWindowInterface());
  }
#endif  // BUILDFLAG(IS_MAC)

  // kInstallDialog
  auto intro_view = WebAppInstallIntroView::Create(
      install_type, icon_image_32, title, start_url,
      dialog_image_info.is_maskable, description, screenshot_fetcher,
      web_contents,
      base::BindRepeating(
          &WebAppInstallFlowDialogDelegate::OnTextFieldChangedMaybeUpdateButton,
          delegate_weak_ptr));
  views::View* intro_focusable_view = intro_view->textfield();

  // kInstallerOptions
  std::unique_ptr<WebAppInstallOptionsView> web_app_options_view;
  if (os_type != InstallOsType::kOther) {
    WebAppInstallOptionsView::OptionsData options_data;
    options_data.os_type = os_type;
    options_data.title = title;
    options_data.icon_image = icon_image_32;
    options_data.large_icon_image = icon_image_80;
    options_data.is_maskable = dialog_image_info.is_maskable;
    options_data.start_url = start_url;
    options_data.folder_image_model = std::move(folder_image_model);
    options_data.folder_label = std::move(folder_label);
    web_app_options_view =
        WebAppInstallOptionsView::Create(std::move(options_data));
    delegate->options_view_ = web_app_options_view->GetWeakPtr();
  }
  // Not needed for kOther. This is skipped in AdvanceToNextStepOrClose.
  std::unique_ptr<views::View> options_view =
      web_app_options_view
          ? std::unique_ptr<views::View>(std::move(web_app_options_view))
          : std::make_unique<views::View>();

  auto progress_view = std::make_unique<WebAppInstallProgressView>();
  auto progress_view_weak_ptr = progress_view->GetWeakPtr();

  auto successful_view =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kVertical)
          .Build();
  successful_view->AddChildView(WebAppIconNameAndOriginView::Create(
      icon_image_32, title, start_url, dialog_image_info.is_maskable));

  delegate->SetProgressView(progress_view_weak_ptr);

  // For DIY apps, the OK button must be initially disabled if the title
  // textfield is empty, as the dialog model has not been built yet.
  bool init_ok_button_enabled = (install_type != InstallDialogType::kDiy) ||
                                !delegate->text_field_contents_.empty();

  auto dialog_model_builder = ui::DialogModel::Builder(std::move(delegate));
  dialog_model_builder.SetInternalName("WebAppInstallFlowDialog")
      .SetAccessibleTitle(
          l10n_util::GetStringUTF16(install_type == InstallDialogType::kDiy
                                        ? IDS_DIY_APP_INSTALL_DIALOG_TITLE
                                        : IDS_INSTALL_PWA_DIALOG_TITLE))
      .SetTitle(
          l10n_util::GetStringUTF16(install_type == InstallDialogType::kDiy
                                        ? IDS_DIY_APP_INSTALL_DIALOG_TITLE
                                        : IDS_INSTALL_PWA_DIALOG_TITLE))
      // TODO(b/473080055): Use a translated string. Should use the correct
      // subtitle if DIY vs simple and detailed like the title above.
      .SetSubtitle(l10n_util::GetStringUTF16(IDS_WEB_APP_INSTALL_FLOW_SUBTITLE))
      .AddExtraButton(
          base::BindRepeating(
              [](base::WeakPtr<WebAppInstallFlowDialogDelegate> delegate,
                 const ui::Event&) {
                if (delegate) {
                  delegate->OnLearnMoreButtonClicked();
                }
              },
              delegate_weak_ptr),
          ui::DialogModel::Button::Params()
              .SetLabel(
                  l10n_util::GetStringUTF16(IDS_LEARN_MORE_MAYBE_TITLE_CASE))
              .SetId(kLearnMoreButtonId))
      .AddOkButton(
          base::BindRepeating(
              [](base::WeakPtr<WebAppInstallFlowDialogDelegate> delegate) {
                return delegate ? delegate->AdvanceToNextStepOrClose() : true;
              },
              delegate_weak_ptr),
          ui::DialogModel::Button::Params()
              .SetLabel(os_type == InstallOsType::kOther
                            ? l10n_util::GetStringUTF16(IDS_INSTALL)
                            : l10n_util::GetStringUTF16(
                                  IDS_WEB_APP_INSTALL_FLOW_NEXT))
              .SetId(WebAppInstallFlowDialogDelegate::kInstallButton)
              .SetEnabled(init_ok_button_enabled))
      // Keep the Cancel button styled as `ui::ButtonStyle::kTonal` even though
      // `OverrideDefaultButton()` makes it the default button for security
      // (preventing Enter-holding attacks from accepting install), so `Cancel`
      // does not appear more prominent than `Next`/`Install` on non-Mac
      // platforms.
      .AddCancelButton(
          base::BindOnce(
              &WebAppInstallFlowDialogDelegate::OnCancelOrCloseClicked,
              delegate_weak_ptr),
          ui::DialogModel::Button::Params()
              .SetId(kCancelButtonId)
              .SetStyle(ui::ButtonStyle::kTonal))
      .SetCloseActionCallback(base::BindOnce(
          &WebAppInstallFlowDialogDelegate::OnClose, delegate_weak_ptr))
      .SetDialogDestroyingCallback(base::BindOnce(
          &WebAppInstallFlowDialogDelegate::OnDestroyed, delegate_weak_ptr))
      .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
      .AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::move(intro_view),
              views::BubbleDialogModelHost::FieldType::kControl,
              intro_focusable_view),
          kIntroViewId)
      .AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::move(options_view),
              views::BubbleDialogModelHost::FieldType::kControl),
          kOptionsViewId)
      .AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::move(progress_view),
              views::BubbleDialogModelHost::FieldType::kControl),
          kProgressViewId)
      .AddCustomField(
          std::make_unique<views::BubbleDialogModelHost::CustomView>(
              std::move(successful_view),
              views::BubbleDialogModelHost::FieldType::kControl),
          kSuccessfulViewId);

  if (install_type == InstallDialogType::kDiy) {
    dialog_model_builder.SetInitiallyFocusedField(kIntroViewId);
  }
  if (install_type != InstallDialogType::kDetailed) {
    // `IDR_WEB_APP_INSTALL_ILLUSTRATION` embeds 20dp of top padding and trims
    // 4dp of transparent bottom margin (248x136) so the original 120dp box sits
    // 20dp below the dialog top and 16dp above the title (20dp title top
    // inset).
    dialog_model_builder.SetBannerImage(ui::ImageModel::FromImageSkia(
        *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(
            IDR_WEB_APP_INSTALL_ILLUSTRATION)));
  }

  if (show_initiating_origin) {
    std::u16string origin_url = url_formatter::FormatOriginForSecurityDisplay(
        initiating_origin, url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS);
    dialog_model_builder.SetSubtitle(l10n_util::GetStringFUTF16(
        IDS_INSTALL_PWA_DIALOG_ORIGIN_LABEL, origin_url));
  }

  auto model = dialog_model_builder.Build();
  model->SetVisible(kOptionsViewId, false);
  model->SetVisible(kProgressViewId, false);
  model->SetVisible(kSuccessfulViewId, false);

  auto dialog = views::BubbleDialogModelHost::CreateModal(
      std::move(model), ui::mojom::ModalType::kChild);

  views::Widget* widget = constrained_window::ShowWebModalDialogViews(
      dialog.release(), web_contents);
  if (!delegate_weak_ptr) {
    return nullptr;
  }
  if (delegate_weak_ptr->use_app_shim_workaround_) {
    // The app shim can report pre-banner bounds after the final size is set.
    // Intentionally defer layout-based autoclosing until the grace period
    // expires.
    delegate_weak_ptr->dialog_widget_ = widget->GetWeakPtr();
    widget->SetProperty(kAppShimGraceTimerKey,
                        &delegate_weak_ptr->app_shim_grace_timer_);
    delegate_weak_ptr->app_shim_grace_timer_.Start(
        FROM_HERE, g_app_shim_grace_period,
        base::BindOnce(&WebAppInstallFlowDialogDelegate::OnAppShimGraceExpired,
                       delegate_weak_ptr));
  } else if (IsWidgetCurrentSizeSmallerThanPreferredSize(
                 widget, GetMaxAllowedShrinkage(install_type))) {
    delegate_weak_ptr->CloseDialogAsIgnored();
    return nullptr;
  }
  delegate_weak_ptr->OnWidgetShownStartTracking(widget);
  if (!delegate_weak_ptr) {
    return nullptr;
  }
  InstallDialogTestResponse auto_response =
      GetPwaInstallationDialogAutoResponseForTesting();  // IN-TEST
  if (auto_response != InstallDialogTestResponse::kNone) {
    if (auto_response == InstallDialogTestResponse::kDeny) {
      delegate_weak_ptr->DeclineForTesting();  // IN-TEST
    } else {
      delegate_weak_ptr->AcceptForTesting();  // IN-TEST
    }
  }
  return delegate_weak_ptr;
}

}  // namespace web_app
