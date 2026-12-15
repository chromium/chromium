// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/user_education/impl/browser_feature_promo_preconditions.h"

#include "base/time/default_clock.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engine_choice/search_engine_choice_dialog_service.h"
#include "chrome/browser/search_engine_choice/search_engine_choice_dialog_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/views/toolbar/toolbar_controller.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/views/user_education/browser_user_education_service.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/feature_promo/feature_promo_precondition.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "components/user_education/common/feature_promo/impl/common_preconditions.h"
#include "components/user_education/common/feature_promo/impl/feature_promo_controller_impl.h"
#include "components/user_education/common/user_education_features.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "content/public/browser/web_contents.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/event_monitor.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/interaction/view_subregion_anchor.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"

DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(kWindowActivePrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kContentNotFullscreenPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(kOmniboxNotOpenPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kToolbarNotCollapsedPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kBrowserNotClosingPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kNoCriticalNoticeShowingPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(kUserNotActivePrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kEnterprisePolicyNotBlockingPrecondition);
DEFINE_FEATURE_PROMO_PRECONDITION_IDENTIFIER_VALUE(
    kActorNotActuatingActiveTabPrecondition);

WindowActivePrecondition::WindowActivePrecondition()
    : FeaturePromoPreconditionBase(kWindowActivePrecondition,
                                   "Target window is active") {}
WindowActivePrecondition::~WindowActivePrecondition() = default;

user_education::FeaturePromoResult WindowActivePrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection& data) const {
  if (user_education::FeaturePromoControllerImpl::
          active_window_check_blocked()) {
    return user_education::FeaturePromoResult::Success();
  }
  auto& element_ref =
      data[user_education::AnchorElementPrecondition::kAnchorElement];
  views::Widget* widget = nullptr;
  if (auto* const view_el = element_ref.get_as<views::TrackedElementViews>()) {
    widget = view_el->view()->GetWidget();
  } else if (auto* const subregion_el =
                 element_ref.get_as<views::ViewSubregionAnchor>()) {
    widget = subregion_el->view().GetWidget();
  } else if (auto* web_el = element_ref.get_as<ui::TrackedElementWebUI>()) {
    auto* const contents = web_el->handler()->web_contents();
    widget = views::Widget::GetWidgetForNativeWindow(
        contents->GetTopLevelNativeWindow());
  }
  if (widget) {
    // For some reason sometimes primary can be null;
    // see https://crbug.com/400921315
    if (auto* const primary = widget->GetPrimaryWindowWidget()) {
      widget = primary;
    }
  }
  return widget && widget->ShouldPaintAsActive()
             ? user_education::FeaturePromoResult::Success()
             : user_education::FeaturePromoResult::kAnchorSurfaceNotActive;
}

ContentNotFullscreenPrecondition::ContentNotFullscreenPrecondition(
    BrowserWindowInterface& browser)
    : FeaturePromoPreconditionBase(kContentNotFullscreenPrecondition,
                                   "Content is not fullscreen"),
      browser_(browser) {}
ContentNotFullscreenPrecondition::~ContentNotFullscreenPrecondition() = default;

user_education::FeaturePromoResult
ContentNotFullscreenPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection& data) const {
  auto* const fullscreen_controller =
      ExclusiveAccessManager::From(&browser_.get())->fullscreen_controller();
  if (fullscreen_controller->IsWindowFullscreenForTabOrPending() ||
      fullscreen_controller->IsExtensionFullscreenOrPending()) {
    return user_education::FeaturePromoResult::kBlockedByUi;
  }
  return user_education::FeaturePromoResult::Success();
}

OmniboxNotOpenPrecondition::OmniboxNotOpenPrecondition(
    BrowserWindowInterface& browser)
    : FeaturePromoPreconditionBase(kOmniboxNotOpenPrecondition,
                                   "Omnibox is not open"),
      browser_(browser) {}
OmniboxNotOpenPrecondition::~OmniboxNotOpenPrecondition() = default;

user_education::FeaturePromoResult
OmniboxNotOpenPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  BrowserWindow* const window = BrowserWindow::FromBrowser(&browser_.get());
  LocationBar* const location_bar = window ? window->GetLocationBar() : nullptr;
  OmniboxController* const omnibox_controller =
      location_bar ? location_bar->GetOmniboxController() : nullptr;
  return omnibox_controller && omnibox_controller->IsPopupOpen()
             ? user_education::FeaturePromoResult::kBlockedByUi
             : user_education::FeaturePromoResult::Success();
}

ToolbarNotCollapsedPrecondition::ToolbarNotCollapsedPrecondition(
    BrowserWindowInterface& browser)
    : FeaturePromoPreconditionBase(kToolbarNotCollapsedPrecondition,
                                   "Toolbar is not collapsed"),
      browser_(browser) {}
ToolbarNotCollapsedPrecondition::~ToolbarNotCollapsedPrecondition() = default;

user_education::FeaturePromoResult
ToolbarNotCollapsedPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  return BrowserElements::From(&browser_.get())
                 ->GetElement(kToolbarOverflowButtonElementId)
             ? user_education::FeaturePromoResult::kWindowTooSmall
             : user_education::FeaturePromoResult::Success();
}

// static
bool ToolbarNotCollapsedPrecondition::IsOverflowedForTesting(
    const ToolbarController* controller,
    const views::View* container_view) {
  if (controller) {
    return controller->IsElementOverflowedForTesting(
        kToolbarForwardButtonElementId);
  }
  // With the WebUI toolbar managing all controls (no ToolbarController), the
  // WebUI toolbar view uses kScaleToMinimum; once the toolbar's minimum width
  // exceeds its actual width, the WebUI toolbar has been squeezed past its
  // minimum and shows its overflow button asynchronously.
  return container_view->GetMinimumSize().width() > container_view->width();
}

BrowserNotClosingPrecondition::BrowserNotClosingPrecondition(
    BrowserWindowInterface& browser,
    views::Widget& widget)
    : FeaturePromoPreconditionBase(kBrowserNotClosingPrecondition,
                                   "Browser is not closing"),
      browser_(browser),
      widget_(widget) {}
BrowserNotClosingPrecondition::~BrowserNotClosingPrecondition() = default;

user_education::FeaturePromoResult
BrowserNotClosingPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  if (browser_->capabilities()->IsAttemptingToCloseBrowser() ||
      widget_->IsClosed()) {
    return user_education::FeaturePromoResult::kBlockedByContext;
  }
  return user_education::FeaturePromoResult::Success();
}

NoCriticalNoticeShowingPrecondition::NoCriticalNoticeShowingPrecondition(
    BrowserWindowInterface& browser)
    : FeaturePromoPreconditionBase(kNoCriticalNoticeShowingPrecondition,
                                   "No critical notice is showing"),
      browser_(browser) {}
NoCriticalNoticeShowingPrecondition::~NoCriticalNoticeShowingPrecondition() =
    default;

user_education::FeaturePromoResult
NoCriticalNoticeShowingPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  // Turn off IPH while a required search engine choice dialog is visible or
  // pending.
  SearchEngineChoiceDialogService* const search_engine_choice_dialog_service =
      SearchEngineChoiceDialogServiceFactory::GetForProfile(
          browser_->GetProfile());
  if (search_engine_choice_dialog_service &&
      search_engine_choice_dialog_service->HasPendingDialog(*browser_)) {
    return user_education::FeaturePromoResult::kBlockedByUi;
  }

  return user_education::FeaturePromoResult::Success();
}

UserNotActivePrecondition::UserNotActivePrecondition(
    views::Widget& widget,
    const user_education::UserEducationTimeProvider& time_provider)
    : FeaturePromoPreconditionBase(kUserNotActivePrecondition,
                                   "The user is not actively sending input"),
      time_provider_(time_provider) {
  // Fall back to application-wide event monitoring if there is no native
  // window, since CreateWindowMonitor() requires a non-null window.
  views::Widget* const top_level = widget.GetTopLevelWidget();
  const gfx::NativeWindow native_window =
      top_level ? top_level->GetNativeWindow() : gfx::NativeWindow();
  constexpr ui::EventTypeSet kEventTypes = {ui::EventType::kKeyPressed,
                                            ui::EventType::kKeyReleased};
  event_monitor_ = native_window
                       ? views::EventMonitor::CreateWindowMonitor(
                             this, native_window, kEventTypes)
                       : views::EventMonitor::CreateApplicationMonitor(
                             this, gfx::NativeWindow(), kEventTypes);
}

UserNotActivePrecondition::~UserNotActivePrecondition() = default;

void UserNotActivePrecondition::OnEvent(const ui::Event& event) {
  // Delay heavyweight IPH for the prescribed amount of time.
  last_active_time_ = time_provider_->GetCurrentTime();
}

user_education::FeaturePromoResult UserNotActivePrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  // Only do check if min idle time is nonzero and positive; otherwise this is a
  // no-op. Explicitly verify this in case of non-monotonic clock weirdness.
  const auto min_idle_time =
      user_education::features::GetIdleTimeBeforeHeavyweightPromo();
  if (min_idle_time.is_positive()) {
    const auto elapsed = time_provider_->GetCurrentTime() - last_active_time_;
    return elapsed < min_idle_time
               ? user_education::FeaturePromoResult::kBlockedByUserActivity
               : user_education::FeaturePromoResult::Success();
  } else {
    return user_education::FeaturePromoResult::Success();
  }
}

EnterprisePolicyNotBlockingPrecondition::
    EnterprisePolicyNotBlockingPrecondition()
    : FeaturePromoPreconditionBase(kEnterprisePolicyNotBlockingPrecondition,
                                   "Enterprise policy does not block promos") {}

EnterprisePolicyNotBlockingPrecondition::
    ~EnterprisePolicyNotBlockingPrecondition() = default;

user_education::FeaturePromoResult
EnterprisePolicyNotBlockingPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  return DoesEnterprisePolicyBlockPromotions()
             ? user_education::FeaturePromoResult::kBlockedByContext
             : user_education::FeaturePromoResult::Success();
}

ActorNotActuatingActiveTabPrecondition::ActorNotActuatingActiveTabPrecondition(
    BrowserWindowInterface& browser_window_interface)
    : FeaturePromoPreconditionBase(kActorNotActuatingActiveTabPrecondition,
                                   "Active tab is not being actuated"),
      browser_window_interface_(browser_window_interface) {}

ActorNotActuatingActiveTabPrecondition::
    ~ActorNotActuatingActiveTabPrecondition() = default;

user_education::FeaturePromoResult
ActorNotActuatingActiveTabPrecondition::CheckPrecondition(
    user_education::UnownedTypedDataCollection&) const {
  auto* tab = browser_window_interface_->GetActiveTabInterface();
  if (!tab) {
    return user_education::FeaturePromoResult::Success();
  }
  auto* actor_service =
      actor::ActorKeyedService::Get(browser_window_interface_->GetProfile());
  if (actor_service && actor_service->IsActiveOnTab(*tab)) {
    return user_education::FeaturePromoResult::kBlockedByUi;
  }
  return user_education::FeaturePromoResult::Success();
}
