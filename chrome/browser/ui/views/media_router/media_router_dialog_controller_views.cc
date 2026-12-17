// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/media_router/media_router_dialog_controller_views.h"

#include <memory>

#include "build/build_config.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/global_media_controls/media_notification_service.h"
#include "chrome/browser/ui/global_media_controls/media_notification_service_factory.h"
#include "chrome/browser/ui/global_media_controls/media_toolbar_button_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/media_router/media_router_ui.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "chrome/browser/ui/views/global_media_controls/media_dialog_view.h"
#include "chrome/browser/ui/views/global_media_controls/media_toolbar_button.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_coordinator.h"
#include "chrome/browser/ui/views/media_router/cast_dialog_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/display/types/display_constants.h"
#include "ui/views/bubble/bubble_anchor.h"

using content::WebContents;

namespace media_router {

namespace {

MediaRouterUIService* GetMediaRouterUIService(WebContents* web_contents) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  return MediaRouterUIService::Get(profile);
}

}  // namespace

MediaRouterDialogControllerViews::~MediaRouterDialogControllerViews() {
  Reset();
  media_router_ui_service_->RemoveObserver(this);
}

bool MediaRouterDialogControllerViews::ShowMediaRouterDialogForPresentation(
    std::unique_ptr<StartPresentationContext> context) {
  // Block tab fullscreen to prevent UI spoofing. The GMC device picker is a
  // trusted browser surface that should not coexist with attacker-controlled
  // fullscreen content.
  // Note that dropping fullscreen may spin the message loop (e.g. on Windows)
  // and destroy the WebContents (and consequently this WebContentsUserData).
  base::WeakPtr<MediaRouterDialogControllerViews> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  auto blocker =
      initiator()->ForSecurityDropFullscreen(display::kInvalidDisplayId);
  if (!weak_this || !blocker) {
    return false;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, presentation UI is delegated to Ash's shelf/system tray
  // (which is outside the browser window and does not track widget lifetime
  // here). Dropping fullscreen once is sufficient to prevent spoofing without
  // permanently blocking fullscreen.
  ShowGlobalMediaControlsDialog(std::move(context));
  return true;
#else
  // On desktop platforms, keep fullscreen blocked until the MediaDialogView
  // widget is destroyed.
  return ShowGlobalMediaControlsDialogAsync(std::move(context),
                                            std::move(*blocker));
#endif  // BUILDFLAG(IS_CHROMEOS)
}

void MediaRouterDialogControllerViews::CreateMediaRouterDialog(
    MediaRouterDialogActivationLocation activation_location) {
  base::Time dialog_creation_time = base::Time::Now();
  if (GetActionController()) {
    GetActionController()->OnDialogShown();
  }
  Profile* profile =
      Profile::FromBrowserContext(initiator()->GetBrowserContext());

  InitializeMediaRouterUI();
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(initiator());

  // Block tab fullscreen. There is no toolbar to anchor the cast dialog to in
  // tab fullscreen mode. It is unsafe to show the dialog entirely within the
  // content area, as this would make it susceptible to spoofing attacks.
  // Note that dropping fullscreen may spin the message loop (e.g. on Windows)
  // and destroy the WebContents (and consequently this WebContentsUserData).
  base::WeakPtr<MediaRouterDialogControllerViews> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  auto blocker =
      initiator()->ForSecurityDropFullscreen(display::kInvalidDisplayId);
  if (!weak_this || !blocker) {
    return;
  }

  CastDialogCoordinator::AfterShownCallback callback =
      base::BindOnce(&MediaRouterDialogControllerViews::OnDialogCreated,
                     weak_ptr_factory_.GetWeakPtr(), activation_location);

  // Fail gracefully if dropping fullscreen closed the browser window.
  BrowserWindowInterface* browser_after_drop =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(initiator());
  if (browser && !browser_after_drop) {
    std::move(callback).Run(ShowCastDialogStatus::kWindowClosed);
    return;
  }
  browser = browser_after_drop;
  fullscreen_blocker_ = std::move(*blocker);

  BrowserView* browser_view =
      browser ? BrowserView::GetBrowserViewForBrowser(browser) : nullptr;
  if (browser_view) {
    // Show the Cast dialog anchored to the Cast toolbar button.
    if (browser_view->toolbar_button_provider()
            ->GetPinnedToolbarActions()
            ->IsActionPinnedOrPoppedOut(kActionRouteMedia)) {
      cast_dialog_coordinator_.ShowDialogWithToolbarAction(
          ui_->GetWeakPtr(), browser, dialog_creation_time, activation_location,
          std::move(callback));
    } else {
      cast_dialog_coordinator_.ShowDialogCenteredForBrowserWindow(
          ui_.get(), browser, dialog_creation_time, activation_location,
          std::move(callback));
    }
  } else {
    // Show the Cast dialog anchored to the top of the web contents.
    gfx::Rect anchor_bounds = initiator()->GetContainerBounds();
    // Set the height to 0 so that the dialog gets anchored to the top of the
    // window.
    anchor_bounds.set_height(0);
    cast_dialog_coordinator_.ShowDialogCentered(
        anchor_bounds, ui_.get(), profile, dialog_creation_time,
        activation_location, std::move(callback));
  }
}

void MediaRouterDialogControllerViews::OnDialogCreated(
    MediaRouterDialogActivationLocation activation_location,
    ShowCastDialogStatus status) {
  if (status != ShowCastDialogStatus::kSuccess) {
    return;
  }

  // CastDialogCoordinator only reports kSuccess while the dialog widget is
  // showing.
  views::Widget* widget = cast_dialog_coordinator_.GetCastDialogWidget();
  CHECK(widget);
  scoped_widget_observations_.AddObservation(widget);

  if (dialog_creation_callback_) {
    dialog_creation_callback_.Run();
  }
  MediaRouterMetrics::RecordMediaRouterDialogActivationLocation(
      activation_location);
}

void MediaRouterDialogControllerViews::CloseMediaRouterDialog() {
  if (IsShowingMediaRouterDialog()) {
    cast_dialog_coordinator_.Hide();
  }
}

bool MediaRouterDialogControllerViews::IsShowingMediaRouterDialog() const {
  return cast_dialog_coordinator_.IsShowing();
}

void MediaRouterDialogControllerViews::Reset() {
  media_button_shown_subscription_ = {};
  // If |ui_| is null, Reset() has already been called for Cast dialogs.
  if (ui_) {
    if (GetActionController()) {
      GetActionController()->OnDialogHidden();
    }
    ui_.reset();
    MediaRouterDialogController::Reset();
  }

  // Fullscreen blocker must be released regardless of whether |ui_| was set,
  // as presentation requests hold a blocker while |ui_| is null.
  fullscreen_blocker_.RunAndReset();
}

void MediaRouterDialogControllerViews::OnWidgetDestroying(
    views::Widget* widget) {
  CHECK(scoped_widget_observations_.IsObservingSource(widget),
        base::NotFatalUntil::M162);
  if (ui_) {
    ui_->LogMediaSinkStatus();
  }
  // Remove the observation before calling Reset() and only reset if no other
  // dialog widgets are currently observed. This prevents a closing dialog from
  // prematurely resetting state while a newer dialog is already active.
  scoped_widget_observations_.RemoveObservation(widget);
  if (!scoped_widget_observations_.IsObservingAnySource()) {
    Reset();
  }
}

void MediaRouterDialogControllerViews::SetDialogCreationCallbackForTesting(
    base::RepeatingClosure callback) {
  dialog_creation_callback_ = std::move(callback);
}

void MediaRouterDialogControllerViews::SetHideMediaButtonForTesting(bool hide) {
  hide_media_button_for_testing_ = hide;
}

MediaRouterDialogControllerViews::MediaRouterDialogControllerViews(
    WebContents* web_contents)
    : content::WebContentsUserData<MediaRouterDialogControllerViews>(
          *web_contents),
      MediaRouterDialogController(web_contents),
      media_router_ui_service_(GetMediaRouterUIService(web_contents)) {
  CHECK(media_router_ui_service_, base::NotFatalUntil::M162);
  media_router_ui_service_->AddObserver(this);
}

void MediaRouterDialogControllerViews::OnServiceDisabled() {
  CloseMediaRouterDialog();
  Reset();
}

void MediaRouterDialogControllerViews::InitializeMediaRouterUI() {
  ui_ = start_presentation_context_
            ? MediaRouterUI::CreateWithStartPresentationContextAndMirroring(
                  initiator(), std::move(start_presentation_context_))
            : MediaRouterUI::CreateWithDefaultMediaSourceAndMirroring(
                  initiator());
  ui_->RegisterDestructor(
      base::BindOnce(&MediaRouterDialogControllerViews::DestroyMediaRouterUI,
                     // Safe to use base::Unretained here: the callback being
                     // bound is held by the MediaRouterUI we are creating and
                     // owning, and ownership of |ui_| is never transferred
                     // away from this object.
                     base::Unretained(this)));
}

void MediaRouterDialogControllerViews::DestroyMediaRouterUI() {
  ui_.reset();
}

#if BUILDFLAG(IS_CHROMEOS)
void MediaRouterDialogControllerViews::ShowGlobalMediaControlsDialog(
    std::unique_ptr<StartPresentationContext> context) {
  Profile* const profile =
      Profile::FromBrowserContext(initiator()->GetBrowserContext());
  MediaNotificationServiceFactory::GetForProfile(profile)->ShowDialogAsh(
      std::move(context));
}
#else
bool MediaRouterDialogControllerViews::ShowGlobalMediaControlsDialogAsync(
    std::unique_ptr<StartPresentationContext> context,
    base::ScopedClosureRunner fullscreen_blocker) {
  // Show the WebContents requesting a dialog. Activating the WebContents may
  // synchronously destroy it (and consequently this WebContentsUserData).
  base::WeakPtr<MediaRouterDialogControllerViews> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  if (auto* delegate = initiator()->GetDelegate()) {
    delegate->ActivateContents(initiator());
    if (!weak_this) {
      return false;
    }
  }

  fullscreen_blocker_ = std::move(fullscreen_blocker);

  Profile* const profile =
      Profile::FromBrowserContext(initiator()->GetBrowserContext());
  MediaNotificationService* const service =
      MediaNotificationServiceFactory::GetForProfile(profile);
  service->OnStartPresentationContextCreated(std::move(context));
  // This needs to be async because it needs to happen after UI preparations
  // (done through OnStartPresentationContextCreated()) that may happen
  // asynchronously as it crosses a Mojo boundary.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          &MediaRouterDialogControllerViews::ShowGlobalMediaControlsDialog,
          weak_ptr_factory_.GetWeakPtr()));
  return true;
}

void MediaRouterDialogControllerViews::ShowGlobalMediaControlsDialog() {
  media_button_shown_subscription_ = {};

  Profile* const profile =
      Profile::FromBrowserContext(initiator()->GetBrowserContext());
  MediaNotificationService* const service =
      MediaNotificationServiceFactory::GetForProfile(profile);
  base::WeakPtr<MediaRouterDialogControllerViews> weak_this =
      weak_ptr_factory_.GetWeakPtr();
  MediaToolbarButton* const media_button = GetMediaButton();
  views::Widget* widget = nullptr;
  // If there exists a media button, anchor the dialog to this media button.
  if (media_button) {
    // Only wait for ElementTracker when the WebUI media button is enabled,
    // since WebUIMediaToolbarButton::Show() updates the toolbar asynchronously
    // over Mojo. In Views mode, ShowToolbarButton() shows the view
    // synchronously, and waiting on ElementTracker would hang if the button is
    // hidden by toolbar overflow or a non-visible widget.
    // TODO(crbug.com/597444942): Support popping out an overflowed
    // WebUIMediaToolbarButton (e.g. via RunWhenVisible) and falling back if the
    // toolbar hides while waiting.
    if (features::IsWebUIMediaButtonEnabled()) {
      tabs::TabInterface* const tab =
          tabs::TabInterface::MaybeGetFromContents(initiator());
      BrowserWindowInterface* const browser =
          tab ? tab->GetBrowserWindowInterface() : nullptr;
      BrowserElements* const elements =
          browser ? BrowserElements::From(browser) : nullptr;
      if (elements && !elements->GetElement(kToolbarMediaButtonElementId)) {
        media_button_shown_subscription_ =
            ui::ElementTracker::GetElementTracker()->AddElementShownCallback(
                kToolbarMediaButtonElementId, elements->GetContext(),
                base::BindRepeating(
                    &MediaRouterDialogControllerViews::OnMediaButtonShown,
                    weak_ptr_factory_.GetWeakPtr()));
        return;
      }
    }
    widget = MediaDialogView::ShowDialog(
        media_button->GetBubbleAnchor(), views::BubbleBorder::TOP_RIGHT,
        service, profile, initiator(),
        global_media_controls::GlobalMediaControlsEntryPoint::kPresentation);
  } else {
    BrowserWindowInterface* const browser =
        GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(initiator());
    BrowserView* const browser_view =
        browser ? BrowserView::GetBrowserViewForBrowser(browser) : nullptr;
    // If there exists a browser_view, anchor the dialog to the top center of
    // the browser_view. This is necessary only for Mac, but works for other
    // platforms.
    if (browser_view) {
      widget = MediaDialogView::ShowDialog(
          views::BubbleAnchor(browser_view->top_container()),
          views::BubbleBorder::TOP_CENTER, service, profile, initiator(),
          global_media_controls::GlobalMediaControlsEntryPoint::kPresentation);
    } else {
      // Show the GMC dialog anchored to the top of the web contents.
      gfx::Rect anchor_bounds = initiator()->GetContainerBounds();
      anchor_bounds.set_height(0);
      widget = MediaDialogView::ShowDialogCentered(
          anchor_bounds, service, profile, initiator(),
          global_media_controls::GlobalMediaControlsEntryPoint::kPresentation);
    }
  }
  // Showing the dialog widget activates it, which may synchronously destroy the
  // initiator WebContents (and consequently this WebContentsUserData).
  if (!weak_this) {
    MediaDialogView::HideDialog();
    return;
  }
  scoped_widget_observations_.AddObservation(widget);
  if (dialog_creation_callback_) {
    dialog_creation_callback_.Run();
  }
}

void MediaRouterDialogControllerViews::OnMediaButtonShown(
    ui::TrackedElement* element) {
  ShowGlobalMediaControlsDialog();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

MediaToolbarButton* MediaRouterDialogControllerViews::GetMediaButton() {
  if (hide_media_button_for_testing_) {
    return nullptr;
  }
  BrowserWindowInterface* const browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(initiator());
  BrowserView* const browser_view =
      browser ? BrowserView::GetBrowserViewForBrowser(browser) : nullptr;
  // Check both IsToolbarVisible() and IsToolbarShowing(): on macOS immersive
  // fullscreen, IsToolbarVisible() stays true even when top chrome is
  // autohidden, while IsToolbarShowing() checks ImmersiveModeController.
  ToolbarView* const toolbar_view = browser_view &&
                                            browser_view->IsToolbarVisible() &&
                                            browser_view->IsToolbarShowing()
                                        ? browser_view->toolbar()
                                        : nullptr;
  MediaToolbarButton* media_button =
      toolbar_view ? toolbar_view->media_button() : nullptr;

  if (!media_button) {
    return nullptr;
  }
  // Show the |media_button| before opening the dialog so that when the bubble
  // dialog is opened, it has an anchor.
  media_button->GetController()->ShowToolbarButton();
  toolbar_view->DeprecatedLayoutImmediately();

  return media_button;
}

CastToolbarButtonController*
MediaRouterDialogControllerViews::GetActionController() {
  return media_router_ui_service_->action_controller();
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(MediaRouterDialogControllerViews);

}  // namespace media_router
