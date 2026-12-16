// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_bubble_controller.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_page_handler.h"
#include "chrome/browser/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/sync/send_tab_to_self_sync_service_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/send_tab_to_self/send_tab_to_self_util.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/toolbar_button_provider.h"
#include "chrome/browser/ui/views/location_bar/location_bar_bubble_delegate_view.h"
#include "chrome/browser/ui/views/profiles/avatar_toolbar_button.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_device_picker_bubble_view.h"
#include "chrome/browser/ui/views/send_tab_to_self/send_tab_to_self_no_target_device_bubble_view.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/views/toolbar/pinned_toolbar_actions.h"
#include "components/send_tab_to_self/features.h"
#include "components/send_tab_to_self/metrics_util.h"
#include "components/send_tab_to_self/send_tab_to_self_model.h"
#include "components/send_tab_to_self/send_tab_to_self_sync_service.h"
#include "components/send_tab_to_self/target_device_list_waiter.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/remote_device_info.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/gfx/native_ui_util.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
#include "chrome/browser/ui/signin/promos/bubble_signin_promo_delegate.h"
#include "chrome/browser/ui/signin/promos/bubble_signin_promo_dialog_view.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/browser_resources.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/base/signin_metrics.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/browser/signin/cross_device_signin_promo_manager.h"
#endif

namespace send_tab_to_self {

namespace {

bool ShouldAnchorBubbleToAvatarPill(EntryPointDisplayReason reason) {
  switch (reason) {
    case EntryPointDisplayReason::kOfferFeature:
      return false;
    case EntryPointDisplayReason::kOfferSignIn:
    case EntryPointDisplayReason::kOfferReauth:
    case EntryPointDisplayReason::kInformNoTargetDevice:
      return base::FeatureList::IsEnabled(
          kSendTabToSelfAnchorPromosToProfilePill);
  }
  NOTREACHED();
}

struct ResolvedBubbleAnchor {
  views::BubbleAnchor anchor;
  bool float_in_browser_window = false;
};

PinnedToolbarActions* GetPinnedToolbarActions(BrowserWindowInterface* browser) {
  if (!browser ||
      browser->GetType() != BrowserWindowInterface::Type::TYPE_NORMAL) {
    return nullptr;
  }
  ToolbarButtonProvider* const provider = ToolbarButtonProvider::From(browser);
  return provider ? provider->GetPinnedToolbarActions() : nullptr;
}

// Resolves a fallback anchor when the primary anchor lookup failed or the
// avatar button is unavailable (e.g. in a popup window).
ResolvedBubbleAnchor ResolveFallbackAnchor(EntryPointDisplayReason reason,
                                           BrowserWindowInterface* browser) {
  if (!browser) {
    return {};
  }
  if (ShouldAnchorBubbleToAvatarPill(reason)) {
    // Float the bubble in the center of the browser window when no avatar
    // anchor is available, matching other sign-in promos.
    if (BrowserView* browser_view =
            BrowserView::GetBrowserViewForBrowser(browser)) {
      return {views::BubbleAnchor(browser_view),
              /*float_in_browser_window=*/true};
    }
  } else if (ToolbarButtonProvider* toolbar_button_provider =
                 ToolbarButtonProvider::From(browser)) {
    return {toolbar_button_provider->GetBubbleAnchor(kActionSendTabToSelf),
            /*float_in_browser_window=*/false};
  }
  if (BrowserElements* elements = BrowserElements::From(browser)) {
    for (const ui::ElementIdentifier id :
         {kToolbarAvatarButtonElementId, kLocationBarElementId}) {
      if (ui::TrackedElement* element = elements->GetElement(id)) {
        return {views::BubbleAnchor(element),
                /*float_in_browser_window=*/false};
      }
    }
  }
  return {};
}

#if BUILDFLAG(ENABLE_DICE_SUPPORT)
std::unique_ptr<LocationBarBubbleDelegateView> CreateSignInPromoBubbleView(
    views::BubbleAnchor anchor,
    content::WebContents& web_contents,
    base::WeakPtr<SendTabToSelfBubbleController> controller,
    ShareEntryPoint entry_point) {
  auto delegate = std::make_unique<DefaultBubbleSignInPromoDelegate>(
      web_contents, signin_metrics::AccessPoint::kSendTabToSelfPromo,
      base::BindOnce(&SendTabToSelfBubbleController::ShowBubble,
                     std::move(controller), entry_point));
  return std::make_unique<BubbleSignInPromoDialogView>(
      std::move(anchor), &web_contents,
      signin_metrics::AccessPoint::kSendTabToSelfPromo, std::move(delegate),
      IDS_SEND_TAB_TO_SELF_SIGN_IN_PROMO_TITLE,
      IDS_SEND_TAB_TO_SELF_VERIFY_ITS_YOU_PROMO_TITLE,
      IDR_INSTANT_HANDOFF_ILLUSTRATION);
}
#endif  // BUILDFLAG(ENABLE_DICE_SUPPORT)

}  // namespace

SendTabToSelfBubbleController::~SendTabToSelfBubbleController() {
  HideBubble();
}

void SendTabToSelfBubbleController::HideBubble() {
  target_device_list_waiter_.reset();
  if (avatar_anchor_weak_ptr_factory_.HasWeakPtrs()) {
    avatar_anchor_weak_ptr_factory_.InvalidateWeakPtrs();
    entry_point_ = std::nullopt;
  }
  if (send_tab_to_self_bubble_view_ &&
      send_tab_to_self_bubble_view_->GetWidget()) {
    send_tab_to_self_bubble_view_->GetWidget()->Close();
  }
}

void SendTabToSelfBubbleController::ShowBubble(ShareEntryPoint entry_point) {
  // Avoid re-creation if a bubble is already being shown or waiting on the
  // avatar button anchor for this controller.
  if (IsBubbleShown() || avatar_anchor_weak_ptr_factory_.HasWeakPtrs()) {
    return;
  }

  entry_point_ = entry_point;
  RecordEntryPointInvoked(entry_point);

  std::optional<EntryPointDisplayReason> reason = GetEntryPointDisplayReason();

  if (!reason) {
    // If the user has just signed in, the model might not be ready yet.
    // Defer the bubble display until the target device list is ready.
    StartWaitingForTargetDeviceList();
    return;
  }

  target_device_list_waiter_.reset();
  ShowBubbleImpl(*reason);
}

void SendTabToSelfBubbleController::ShowBubbleImpl(
    EntryPointDisplayReason reason) {
  BrowserWindowInterface* browser = FindBrowser();

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (ShouldShowNoTargetDeviceQrBubble(reason, browser)) {
    // Note: `entry_point_` should always be populated here, since it's set in
    // ShowBubble() which must've been called earlier. If it's not (e.g. in some
    // unit tests), `kShareSheet` is used as a generic fallback.
    RecordTargetDeviceCount(entry_point_.value_or(ShareEntryPoint::kShareSheet),
                            reason, /*device_count=*/0);
    is_qr_bubble_showing_ = true;
    OpenSigninToPhoneQrCodeBubble(
        browser, CrossDeviceSigninPromoEntryPoint::kSendTabToSelf,
        base::BindOnce(&SendTabToSelfBubbleController::OnQrBubbleClosed,
                       weak_ptr_factory_.GetWeakPtr()));
    return;
  }
#endif

  base::WeakPtr<BrowserWindowInterface> browser_weak_ptr;
  views::BubbleAnchor anchor;
  if (browser) {
    browser_weak_ptr = browser->GetWeakPtr();
    if (ShouldAnchorBubbleToAvatarPill(reason)) {
      if (AvatarToolbarButtonInterface::CanShowForProfile(GetProfile())) {
        if (ToolbarButtonProvider* toolbar_button_provider =
                ToolbarButtonProvider::From(browser)) {
          if (AvatarToolbarButtonInterface* avatar_button =
                  toolbar_button_provider->GetAvatarToolbarButtonInterface()) {
            avatar_button->RunWhenVisible(base::BindOnce(
                &SendTabToSelfBubbleController::ShowBubbleWithAvatarAnchor,
                avatar_anchor_weak_ptr_factory_.GetWeakPtr(), reason,
                browser_weak_ptr));
            return;
          }
        } else if (BrowserElements* browser_elements =
                       BrowserElements::From(browser)) {
          anchor = views::BubbleAnchor(
              browser_elements->GetElement(kToolbarAvatarButtonElementId));
        }
      }
      if (anchor.IsNull()) {
        ShowBubbleWithAnchor(
            reason, browser_weak_ptr,
            base::unexpected(GetAnchorFailureReason::kAnchorNotFound));
        return;
      }
    } else if (PinnedToolbarActions* pinned_toolbar_actions =
                   GetPinnedToolbarActions(browser)) {
      // Show the toolbar action button.
      pinned_toolbar_actions->ShowActionEphemerallyInToolbar(
          kActionSendTabToSelf, true);
      pinned_toolbar_actions->GetBubbleAnchorAsync(
          kActionSendTabToSelf,
          base::BindOnce(&SendTabToSelfBubbleController::ShowBubbleWithAnchor,
                         weak_ptr_factory_.GetWeakPtr(), reason,
                         browser_weak_ptr));
      return;
    } else {
      anchor = ResolveFallbackAnchor(reason, browser).anchor;
    }
  }

  ShowBubbleWithAnchor(reason, browser_weak_ptr, std::move(anchor));
}

void SendTabToSelfBubbleController::ShowBubbleWithAvatarAnchor(
    EntryPointDisplayReason requested_reason,
    base::WeakPtr<BrowserWindowInterface> browser,
    views::BubbleAnchor anchor,
    base::ScopedClosureRunner keep_visible) {
  // While `RunWhenVisible()` was pending asynchronously, the browser may have
  // closed, another bubble may have opened, or the tab may have moved to
  // another window. Only clear `entry_point_` when no other bubble is active.
  // Hiding the tab while the request is pending already cancels it via
  // `OnVisibilityChanged()`. The current visibility is not checked here since
  // the promo may be requested for a background tab (e.g. from the tab context
  // menu).
  if (!browser || IsBubbleShown() || FindBrowser() != browser.get()) {
    if (!IsBubbleShown()) {
      entry_point_ = std::nullopt;
    }
    return;
  }

  // Re-check the display reason in case auth or device state changed while
  // waiting for the avatar button to pop out; constructing the requested promo
  // view after state changes can hit `NOTREACHED()` or `CHECK()`, or bypass
  // `ShouldShowNoTargetDeviceQrBubble()`.
  if (GetEntryPointDisplayReason() != requested_reason) {
    entry_point_ = std::nullopt;
    return;
  }

  // Fall back to floating in `BrowserView` if `RunWhenVisible()` returned a
  // null anchor or a non-`AvatarToolbarButton` container view (e.g. a hidden
  // avatar button in an app window).
  if (anchor.IsNull() ||
      (anchor.GetIfView() &&
       !views::IsViewClass<AvatarToolbarButton>(anchor.GetIfView()))) {
    keep_visible.RunAndReset();
    ShowBubbleWithAnchor(
        requested_reason, browser,
        base::unexpected(GetAnchorFailureReason::kAnchorNotFound));
    return;
  }

  keep_avatar_anchor_visible_ = std::move(keep_visible);
  ShowBubbleWithAnchor(requested_reason, browser, std::move(anchor));
}

void SendTabToSelfBubbleController::ShowBubbleWithAnchor(
    EntryPointDisplayReason reason,
    base::WeakPtr<BrowserWindowInterface> browser,
    BubbleAnchorResult anchor) {
  bool float_in_browser_window = false;
  if (!anchor.has_value()) {
    ResolvedBubbleAnchor fallback =
        ResolveFallbackAnchor(reason, browser.get());
    if (fallback.anchor.IsNull()) {
      anchor = views::BubbleAnchor();
      float_in_browser_window = ShouldAnchorBubbleToAvatarPill(reason);
    } else {
      anchor = std::move(fallback.anchor);
      float_in_browser_window = fallback.float_in_browser_window;
    }
  }

  // If no anchor with a widget was resolved, require a valid browser native
  // window to parent the bubble on before recording metrics.
  const views::View* anchor_view = anchor->GetIfView();
  const bool anchor_lacks_widget =
      anchor->IsNull() || (anchor_view && !anchor_view->GetWidget());
  gfx::NativeWindow fallback_parent_window = gfx::NativeWindow();
  if (anchor_lacks_widget) {
    if (browser && browser->GetWindow()) {
      fallback_parent_window = browser->GetWindow()->GetNativeWindow();
    }
    if (!fallback_parent_window) {
      if (!IsBubbleShown()) {
        entry_point_ = std::nullopt;
      }
      return;
    }
  }

  size_t device_count = 0;
  if (reason == EntryPointDisplayReason::kOfferFeature) {
    device_count = GetValidDevices().size();
  }
  // Note: `entry_point_` should always be populated here, since it's set in
  // ShowBubble() which must've been called earlier. If it's not (e.g. in some
  // unit tests), `kShareSheet` is used as a generic fallback.
  RecordTargetDeviceCount(entry_point_.value_or(ShareEntryPoint::kShareSheet),
                          reason, device_count);

  std::unique_ptr<LocationBarBubbleDelegateView> bubble_view;
  switch (reason) {
    case send_tab_to_self::EntryPointDisplayReason::kOfferFeature:
      bubble_view = std::make_unique<SendTabToSelfDevicePickerBubbleView>(
          std::move(anchor.value()), &GetWebContents());
      break;
    case send_tab_to_self::EntryPointDisplayReason::kOfferSignIn:
    case send_tab_to_self::EntryPointDisplayReason::kOfferReauth:
#if BUILDFLAG(ENABLE_DICE_SUPPORT)
      bubble_view = CreateSignInPromoBubbleView(
          std::move(anchor.value()), GetWebContents(),
          weak_ptr_factory_.GetWeakPtr(),
          entry_point_.value_or(ShareEntryPoint::kShareSheet));
      break;
#else
      NOTREACHED()
          << "The promo bubble shouldn't show if dice-support is disabled";
#endif
    case send_tab_to_self::EntryPointDisplayReason::kInformNoTargetDevice:
      bubble_view = std::make_unique<SendTabToSelfNoTargetDeviceBubbleView>(
          std::move(anchor.value()), &GetWebContents());
      break;
  }
  if (float_in_browser_window) {
    bubble_view->SetArrow(views::BubbleBorder::FLOAT);
  }
  if (!bubble_view->anchor_widget()) {
    gfx::NativeWindow native_window = fallback_parent_window;
    if (!native_window && browser && browser->GetWindow()) {
      native_window = browser->GetWindow()->GetNativeWindow();
    }
    if (!native_window) {
      if (!IsBubbleShown()) {
        entry_point_ = std::nullopt;
      }
      return;
    }
    bubble_view->set_parent_window(gfx::GetViewForWindow(native_window));
    if (bubble_view->GetAnchorRect().IsEmpty() && browser &&
        browser->GetWindow()) {
      const gfx::Rect window_bounds = browser->GetWindow()->GetBounds();
      bubble_view->SetAnchorRect(
          float_in_browser_window
              ? window_bounds
              : gfx::Rect(window_bounds.top_right(), gfx::Size()));
    }
  }
  send_tab_to_self_bubble_view_ = bubble_view.get();
  views::Widget* widget =
      views::BubbleDialogDelegateView::CreateBubble(std::move(bubble_view));
  widget_observation_.Observe(widget);
  is_bubble_anchored_to_avatar_pill_ =
      browser && ShouldAnchorBubbleToAvatarPill(reason);
  // This is always triggered due to a user gesture, c.f. method
  // documentation.
  send_tab_to_self_bubble_view_->ShowForReason(
      LocationBarBubbleDelegateView::USER_GESTURE);

  if (browser) {
    if (auto* browser_actions = BrowserActions::From(browser.get())) {
      send_tab_to_self_action_item_ = actions::ActionManager::Get().FindAction(
          kActionSendTabToSelf, browser_actions->root_action_item());
      // The toolbar might not have this action button (e.g. non-normal browser
      // windows).
      if (send_tab_to_self_action_item_) {
        send_tab_to_self_action_item_->SetIsShowingBubble(true);
      }
    }
  }
}

bool SendTabToSelfBubbleController::IsBubbleShown() const {
  return send_tab_to_self_bubble_view_ || is_qr_bubble_showing_;
}

LocationBarBubbleDelegateView*
SendTabToSelfBubbleController::send_tab_to_self_bubble_view() const {
  return send_tab_to_self_bubble_view_;
}

std::vector<syncer::RemoteDeviceInfo>
SendTabToSelfBubbleController::GetValidDevices() {
  SendTabToSelfSyncService* const service =
      SendTabToSelfSyncServiceFactory::GetForProfile(GetProfile());
  SendTabToSelfModel* const model =
      service ? service->GetSendTabToSelfModel() : nullptr;
  return model ? model->GetTargetDeviceInfoSortedList()
               : std::vector<syncer::RemoteDeviceInfo>();
}

Profile* SendTabToSelfBubbleController::GetProfile() {
  return Profile::FromBrowserContext(GetWebContents().GetBrowserContext());
}

BrowserWindowInterface* SendTabToSelfBubbleController::FindBrowser() {
  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(&GetWebContents());
  return tab ? tab->GetBrowserWindowInterface() : nullptr;
}

std::optional<send_tab_to_self::EntryPointDisplayReason>
SendTabToSelfBubbleController::GetEntryPointDisplayReason() {
  return send_tab_to_self::GetEntryPointDisplayReason(&GetWebContents());
}

void SendTabToSelfBubbleController::OnDeviceSelected(
    const std::string& target_device_guid,
    const std::string& device_name,
    syncer::DeviceInfo::FormFactor form_factor) {
  SendTabToSelfPageHandler* handler =
      SendTabToSelfPageHandler::GetOrCreateForWebContents(&GetWebContents());

  const GURL url = GetWebContents().GetLastCommittedURL();
  // Note: `entry_point_` should always be populated here, since it's set in
  // ShowBubble() which must've been called earlier. If it's not (e.g. in some
  // unit tests), `kShareSheet` is used as a generic fallback.
  handler->SendTabToDevice(
      target_device_guid, url, base::UTF16ToUTF8(GetWebContents().GetTitle()),
      base::BindOnce(&OnSendTabToDeviceComplete, GetWebContents().GetWeakPtr(),
                     device_name, form_factor),
      entry_point_.value_or(ShareEntryPoint::kShareSheet));
  NotifySendTabToSelfSent(&GetWebContents());
}

void SendTabToSelfBubbleController::OnManageDevicesClicked(
    const ui::Event& event) {
  OpenManageDevicesPage(
      GetProfile(),
      ui::DispositionFromEventFlags(
          event.flags(), ui::mojom::WindowOpenDisposition::kNewForegroundTab));
}

void SendTabToSelfBubbleController::PrimaryPageChanged(content::Page& page) {
  // Keep avatar-pill-anchored promo bubbles (sign-in, reauth, and
  // no-target-device) open across same-tab navigations, consistent with other
  // profile-pill promos.
  if (is_bubble_anchored_to_avatar_pill_) {
    return;
  }
  HideBubble();
}

void SendTabToSelfBubbleController::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::HIDDEN &&
      avatar_anchor_weak_ptr_factory_.HasWeakPtrs()) {
    HideBubble();
  }
}

void SendTabToSelfBubbleController::OnWidgetDestroying(views::Widget* widget) {
  widget_observation_.Reset();
  send_tab_to_self_bubble_view_ = nullptr;
  entry_point_ = std::nullopt;
  if (send_tab_to_self_action_item_) {
    send_tab_to_self_action_item_->SetIsShowingBubble(false);
    send_tab_to_self_action_item_ = nullptr;
  }
  if (is_bubble_anchored_to_avatar_pill_) {
    is_bubble_anchored_to_avatar_pill_ = false;
    keep_avatar_anchor_visible_.RunAndReset();
    return;
  }
  BrowserWindowInterface* browser = FindBrowser();
  if (browser) {
    // Runs while the widget is being destroyed, which happens as the window
    // goes away.
    if (PinnedToolbarActions* pinned_toolbar_actions =
            GetPinnedToolbarActions(browser)) {
      // Hide the toolbar action button.
      pinned_toolbar_actions->ShowActionEphemerallyInToolbar(
          kActionSendTabToSelf, false);
    }
  }
}

bool SendTabToSelfBubbleController::ShouldShowNoTargetDeviceQrBubble(
    EntryPointDisplayReason reason,
    BrowserWindowInterface* browser) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  if (reason != EntryPointDisplayReason::kInformNoTargetDevice || !browser) {
    return false;
  }
  return ShouldStartShowingCrossDeviceSigninPromo(
      CrossDeviceSigninPromoEntryPoint::kSendTabToSelf, GetProfile());
#else
  return false;
#endif
}

void SendTabToSelfBubbleController::OnQrBubbleClosed() {
  is_qr_bubble_showing_ = false;
  entry_point_ = std::nullopt;
}

void SendTabToSelfBubbleController::ShowBubbleWhenTargetDeviceListReady() {
  target_device_list_waiter_.reset();

  // Avoid duplicate bubble presentation if one is already showing.
  if (IsBubbleShown()) {
    return;
  }

  std::optional<EntryPointDisplayReason> reason = GetEntryPointDisplayReason();
  // If the user signed out, reauth is required, or sync was disabled during
  // the asynchronous wait, the bubble should not be shown.
  if (!reason.has_value() ||
      reason.value() == EntryPointDisplayReason::kOfferSignIn ||
      reason.value() == EntryPointDisplayReason::kOfferReauth) {
    return;
  }

  ShowBubbleImpl(*reason);
}

void SendTabToSelfBubbleController::StartWaitingForTargetDeviceList() {
  if (target_device_list_waiter_) {
    return;
  }

  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(GetProfile());
  SendTabToSelfSyncService* send_tab_to_self_service =
      SendTabToSelfSyncServiceFactory::GetForProfile(GetProfile());
  target_device_list_waiter_ = std::make_unique<TargetDeviceListWaiter>(
      sync_service, send_tab_to_self_service,
      GetWebContents().GetLastCommittedURL(),
      base::BindOnce(
          &SendTabToSelfBubbleController::ShowBubbleWhenTargetDeviceListReady,
          weak_ptr_factory_.GetWeakPtr()));
}

SendTabToSelfBubbleController::SendTabToSelfBubbleController(
    content::WebContents* web_contents)
    : content::WebContentsUserData<SendTabToSelfBubbleController>(
          *web_contents),
      content::WebContentsObserver(web_contents) {}

WEB_CONTENTS_USER_DATA_KEY_IMPL(SendTabToSelfBubbleController);

}  // namespace send_tab_to_self
