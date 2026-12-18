// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views.h"

#include <utility>

#include "base/i18n/case_conversion.h"
#include "base/location.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/headless/headless_mode_util.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_context.h"
#include "chrome/browser/ui/exclusive_access/exclusive_access_manager.h"
#include "chrome/browser/ui/exclusive_access/fullscreen_controller.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/url_identity.h"
#include "chrome/browser/ui/views/exclusive_access/exclusive_access_bubble_views_context.h"
#include "chrome/browser/ui/views/frame/top_container_view.h"
#include "components/fullscreen_control/fullscreen_features.h"
#include "components/fullscreen_control/subtle_notification_view.h"
#include "components/url_formatter/elide_url.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/compositor/compositor.h"
#include "ui/display/screen.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/animation/slide_animation.h"
#include "ui/gfx/text_elider.h"
#include "ui/strings/grit/ui_strings.h"
#include "ui/views/controls/menu/menu_controller.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_WIN)
#include "ui/base/l10n/l10n_util_win.h"
#endif

bool ExclusiveAccessBubbleViews::skip_presentation_delay_for_testing_ = false;
bool ExclusiveAccessBubbleViews::simulate_gpu_hang_for_testing_ = false;
bool ExclusiveAccessBubbleViews::
    simulate_unpresented_browser_window_for_testing_ = false;

namespace {

// Returns whether `type` indicates a tab-initiated fullscreen mode.
bool IsTabFullscreenType(ExclusiveAccessBubbleType type) {
  return type == EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_EXIT_INSTRUCTION ||
         type ==
             EXCLUSIVE_ACCESS_BUBBLE_TYPE_FULLSCREEN_POINTERLOCK_EXIT_INSTRUCTION ||
         type == EXCLUSIVE_ACCESS_BUBBLE_TYPE_KEYBOARD_LOCK_EXIT_INSTRUCTION;
}

#if BUILDFLAG(IS_MAC)
bool IsFullscreenType(ExclusiveAccessBubbleType type) {
  return IsTabFullscreenType(type) ||
         type ==
             EXCLUSIVE_ACCESS_BUBBLE_TYPE_BROWSER_FULLSCREEN_EXIT_INSTRUCTION ||
         type ==
             EXCLUSIVE_ACCESS_BUBBLE_TYPE_EXTENSION_FULLSCREEN_EXIT_INSTRUCTION;
}
#endif

// Dismisses any open menu, so that it cannot obscure the exit instruction.
//
// The bubble is created at `ui::ZOrderLevel::kSecuritySurface` specifically so
// that nothing can cover it, but Aura collapses `ZOrderLevel` into a single
// "always on top" bit (see `DesktopWindowTreeHostWin::SetZOrderLevel()` and
// crbug.com/40066609). That leaves the bubble and a `TYPE_MENU` widget, which
// defaults to `kFloatingWindow`, as indistinguishable topmost peers. Windows
// stacks such peers by most-recently-shown, so a menu opened by the same
// gesture that requested fullscreen reliably lands on top of the bubble and
// hides it for its entire lifetime. See crbug.com/40060516.
//
// `MenuController` already cancels menus when the browser widget's show state
// changes, which covers the common case of entering fullscreen from a windowed
// state. It does not fire when the window is *already* fullscreen, so dismiss
// menus explicitly here as well.
void DismissMenusObscuringBubble() {
  views::MenuController::CancelAllActive();
}

}  // namespace

constexpr UrlIdentity::TypeSet kUrlIdentityAllowedTypes = {
    UrlIdentity::Type::kDefault, UrlIdentity::Type::kFile,
    UrlIdentity::Type::kIsolatedWebApp, UrlIdentity::Type::kChromeExtension};
constexpr UrlIdentity::FormatOptions kUrlIdentityOptions{
    .default_options = {
        UrlIdentity::DefaultFormatOptions::kOmitCryptographicScheme}};

ExclusiveAccessBubbleViews::ExclusiveAccessBubbleViews(
    ExclusiveAccessBubbleViewsContext* context,
    const ExclusiveAccessBubbleParams& params,
    ExclusiveAccessBubbleHideCallback first_hide_callback)
    : ExclusiveAccessBubble(params),
      bubble_view_context_(context),
      first_hide_callback_(std::move(first_hide_callback)),
      animation_(new gfx::SlideAnimation(this)) {
  // Create the contents view.
  auto content_view = std::make_unique<SubtleNotificationView>();
  view_ = content_view.get();
  view_->SetProperty(views::kElementIdentifierKey,
                     kExclusiveAccessBubbleViewElementId);

#if BUILDFLAG(IS_CHROMEOS)
  // Technically the exit fullscreen key on ChromeOS is F11 and the
  // "Fullscreen" key on the keyboard is just translated to F11 or F4 (which
  // is also a toggle-fullscreen command on ChromeOS). However most Chromebooks
  // have media keys - including "fullscreen" - but not function keys, so
  // instructing the user to "Press [F11] to exit fullscreen" isn't useful.
  //
  // An obvious solution might be to change the primary accelerator to the
  // fullscreen key, but since translation to a function key is done at system
  // level we can't actually do that. Instead we provide specific messaging for
  // the platform here. (See crbug.com/40708624 for details.)
  browser_fullscreen_exit_accelerator_ =
      l10n_util::GetStringUTF16(IDS_APP_FULLSCREEN_KEY);
#else
  ui::Accelerator accelerator(ui::VKEY_UNKNOWN, ui::EF_NONE);
  bool got_accelerator =
      bubble_view_context_->GetAcceleratorProvider()
          ->GetAcceleratorForCommandId(IDC_FULLSCREEN, &accelerator);
  // TODO(crbug.com/591416690): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(got_accelerator);
  browser_fullscreen_exit_accelerator_ = accelerator.GetShortcutText();
#endif

  UpdateViewContent(params_.type);

  // Initialize the popup.
  popup_ = SubtleNotificationView::CreatePopupWidget(
      bubble_view_context_->GetBubbleParentView(), std::move(content_view));

  gfx::Rect popup_rect = GetPopupRect();
  gfx::Size size = popup_rect.size();
  // Bounds are in screen coordinates.
  popup_->SetBounds(popup_rect);
  // Why is this special enough to require the "security surface" level? A
  // decision was made a long time ago to not require confirmation when a site
  // asks to go fullscreen, and that's not changing. However, a site going
  // fullscreen is a big security risk, allowing phishing and other UI fakery.
  // This bubble is the only defense that Chromium can provide against this
  // attack, so it's important to order it above everything.
  //
  // On some platforms, pages can put themselves into fullscreen and then
  // trigger other elements to cover up this bubble, elements that aren't fully
  // under Chromium's control. See https://crbug.com/40093908 for an example.
  popup_->SetZOrderLevel(ui::ZOrderLevel::kSecuritySurface);
  view_->SetBounds(0, 0, size.width(), size.height());
  popup_->AddObserver(this);

  const bool entering_tab_fullscreen = IsTabFullscreenType(params.type);
  if (entering_tab_fullscreen) {
    DismissMenusObscuringBubble();
  }

  ShowAndStartTimers();

  // If the tab enters fullscreen without any recent user interaction, re-show
  // the bubble on the first user input event, by clearing the snooze time.
  content::WebContents* tab = bubble_view_context_->GetExclusiveAccessManager()
                                  ->fullscreen_controller()
                                  ->exclusive_access_tab();
  if (entering_tab_fullscreen && tab && !tab->HasRecentInteraction()) {
    SetMustShowOnNextInteraction();
  }
}

ExclusiveAccessBubbleViews::~ExclusiveAccessBubbleViews() {
  RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason::kInterrupted);

  popup_->RemoveObserver(this);

  // This is tricky.  We may be in an ATL message handler stack, in which case
  // the popup cannot be deleted yet.  We also can't set the popup's ownership
  // model to NATIVE_WIDGET_OWNS_WIDGET because if the user closed the last tab
  // while in fullscreen mode, Windows has already destroyed the popup HWND by
  // the time we get here, and thus either the popup will already have been
  // deleted (if we set this in our constructor) or the popup will never get
  // another OnFinalMessage() call (if not, as currently).  So instead, we tell
  // the popup to synchronously hide, and then asynchronously close and delete
  // itself.
  popup_->Close();
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                popup_.get());
  CHECK(!views::WidgetObserver::IsInObserverList());
}

void ExclusiveAccessBubbleViews::Update(
    const ExclusiveAccessBubbleParams& params,
    ExclusiveAccessBubbleHideCallback first_hide_callback) {
  CHECK(EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE != params.type || params.has_download,
        base::NotFatalUntil::M162);
  // A bubble mid-fade-out stays visible until opacity reaches 0, so exclude
  // closing animations when checking whether the notice is already shown.
  bool already_shown = IsShowing() || (IsVisible() && !animation_->IsClosing());
  if (params_.type == params.type && params_.origin == params.origin &&
      params_.has_download == params.has_download && !params.force_update &&
      already_shown) {
    if (first_hide_callback) {
      std::move(first_hide_callback)
          .Run(ExclusiveAccessBubbleHideReason::kNotShown);
    }
    return;
  }

  // Show the notification about overriding only if:
  // 1. There was a notification visible earlier, and
  // 2. Exactly one of the previous and current notifications has a download,
  //    or the previous notification was about an override itself.
  // If both the previous and current notifications have a download, but
  // neither is an override, then we don't need to show an override.
  if (!params.has_download && !params.origin.opaque()) {
    notify_overridden_ = false;
  } else {
    notify_overridden_ =
        already_shown &&
        (notify_overridden_ || (params.has_download ^ params_.has_download));
  }
  params_.has_download = params.has_download || notify_overridden_;

  // Bubble maybe be re-used after timeout.
  RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason::kInterrupted);

  first_hide_callback_ = std::move(first_hide_callback);

  const bool entering_tab_fullscreen =
      !IsTabFullscreenType(params_.type) && IsTabFullscreenType(params.type);

  // A download notice without a type keeps the current type and origin. Any
  // other update replaces both, so that the origin always belongs to the type.
  if (!params.has_download ||
      params.type != EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE) {
    params_.origin = params.origin;
    params_.type = params.type;
  }
  if (base::FeatureList::IsEnabled(features::kFullscreenBubbleElideOrigin)) {
    last_client_area_width_.reset();
    UpdateBounds();
  } else {
    UpdateViewContent(params_.type);
    view_->SizeToPreferredSize();
    popup_->SetBounds(GetPopupRect());
  }

  if (entering_tab_fullscreen) {
    DismissMenusObscuringBubble();
  }

  ShowAndStartTimers();

  // If the tab enters fullscreen without any recent user interaction, re-show
  // the bubble on the first user input event, by clearing the snooze time.
  content::WebContents* tab = bubble_view_context_->GetExclusiveAccessManager()
                                  ->fullscreen_controller()
                                  ->exclusive_access_tab();
  if (entering_tab_fullscreen && tab && !tab->HasRecentInteraction()) {
    SetMustShowOnNextInteraction();
  }
}

void ExclusiveAccessBubbleViews::RepositionIfVisible() {
  if (IsVisible()) {
    UpdateBounds();
  }
}

void ExclusiveAccessBubbleViews::HideImmediately() {
  if (!IsShowing() && !IsVisible()) {
    return;
  }

  RunHideCallbackIfNeeded(ExclusiveAccessBubbleHideReason::kInterrupted);
  StopHideTimer();
  presentation_cb_.Reset();
  presentation_weak_factory_.InvalidateWeakPtrs();
  waiting_for_bubble_presentation_ = false;
  presentation_watchdog_timer_.Stop();

  animation_->SetSlideDuration(base::Milliseconds(150));
  animation_->Hide();
}

bool ExclusiveAccessBubbleViews::IsShowing() const {
  return animation_->is_animating() && animation_->IsShowing();
}

views::View* ExclusiveAccessBubbleViews::GetView() {
  return view_;
}

void ExclusiveAccessBubbleViews::UpdateBounds() {
  const bool elide_origin =
      base::FeatureList::IsEnabled(features::kFullscreenBubbleElideOrigin);
  if (elide_origin &&
      last_client_area_width_ !=
          bubble_view_context_->GetClientAreaBoundsInScreen().width()) {
    // Recompute origin elision for the current client width, including after
    // resizing to make room for more of the origin.
    UpdateViewContent(params_.type);
  }
  gfx::Rect popup_rect(GetPopupRect());
  if (!popup_rect.IsEmpty()) {
    popup_->SetBounds(popup_rect);
    if (elide_origin) {
      view_->SetBoundsRect(gfx::Rect(popup_rect.size()));
    } else {
      view_->SetY(popup_rect.height() - view_->height());
    }
  }
}

namespace {

std::optional<std::u16string> OriginDisplayName(Profile* profile,
                                                const url::Origin& origin) {
  if (origin.opaque() ||
      !base::FeatureList::IsEnabled(features::kFullscreenBubbleShowOrigin)) {
    return std::nullopt;
  }

  return UrlIdentity::CreateFromUrl(profile, origin.GetURL(),
                                    kUrlIdentityAllowedTypes,
                                    kUrlIdentityOptions)
      .name;
}

bool IsMeaningfulElidedOrigin(const url::Origin& origin,
                              const std::u16string& elided_origin) {
  if (elided_origin.empty() || elided_origin == gfx::kEllipsisUTF16) {
    return false;
  }
  const GURL url = origin.GetURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return true;
  }

  const std::string domain =
      net::registry_controlled_domains::GetDomainAndRegistry(
          url, net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES);
  GURL::Replacements replacements;
  if (!domain.empty()) {
    replacements.SetHostStr(domain);
  }
  // Keep the entire registrable domain (or IP address) and any port. A suffix
  // of a registrable domain could misleadingly identify a different site.
  // i.e. evilgoogle.com eliding to ...google.com
  return elided_origin.ends_with(url_formatter::FormatUrlForSecurityDisplay(
      url.ReplaceComponents(replacements),
      url_formatter::SchemeDisplay::OMIT_HTTP_AND_HTTPS));
}

}  // namespace

void ExclusiveAccessBubbleViews::UpdateViewContent(
    ExclusiveAccessBubbleType bubble_type) {
  CHECK(
      params_.has_download || EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE != bubble_type,
      base::NotFatalUntil::M162);

  std::u16string accelerator;
  bool should_show_browser_acc =
      (params_.has_download &&
       bubble_type == EXCLUSIVE_ACCESS_BUBBLE_TYPE_NONE) ||
      exclusive_access_bubble::IsExclusiveAccessModeBrowserFullscreen(
          bubble_type);
  if (should_show_browser_acc &&
      !base::FeatureList::IsEnabled(
          features::kPressAndHoldEscToExitBrowserFullscreen)) {
    accelerator = browser_fullscreen_exit_accelerator_;
  } else {
    accelerator = l10n_util::GetStringUTF16(IDS_APP_ESC_KEY);

#if BUILDFLAG(IS_MAC)
    // Mac keyboards use lowercase for the non-letter keys, and since the key is
    // placed in a box to make it look like a keyboard key it looks weird to not
    // follow suit.
    accelerator = base::i18n::ToLower(accelerator);
#endif
  }

  auto origin_display_name =
      OriginDisplayName(bubble_view_context_->GetExclusiveAccessManager()
                            ->context()
                            ->GetProfile(),
                        params_.origin);
  // This string *may* contain the name of the key surrounded in pipe characters
  // ('|'), which should be drawn graphically as a key, not displayed literally.
  // `accelerator` is the name of the key to exit fullscreen mode.
  std::u16string instruction_text =
      exclusive_access_bubble::GetInstructionTextForType(
          params_.type, accelerator, origin_display_name, params_.has_download,
          notify_overridden_);
  const int client_width =
      bubble_view_context_->GetClientAreaBoundsInScreen().width();
  if (base::FeatureList::IsEnabled(features::kFullscreenBubbleElideOrigin) &&
      origin_display_name && client_width > 0 &&
      exclusive_access_bubble::ShouldDisplayOrigin(params_.type,
                                                   params_.has_download)) {
    const std::u16string elided_origin = view_->ElideTextToFit(
        *origin_display_name, instruction_text, client_width);
    if (elided_origin != *origin_display_name) {
      if (IsMeaningfulElidedOrigin(params_.origin, elided_origin)) {
        origin_display_name = elided_origin;
      } else {
        origin_display_name.reset();
      }
      instruction_text = exclusive_access_bubble::GetInstructionTextForType(
          params_.type, accelerator, origin_display_name, params_.has_download,
          notify_overridden_);
    }
  }
  last_client_area_width_ = client_width;
  view_->UpdateContent(instruction_text);
}

bool ExclusiveAccessBubbleViews::IsVisible() const {
#if BUILDFLAG(IS_MAC)
  // Due to a quirk on the Mac, the popup will not be visible for a short period
  // of time after it is shown (it's asynchronous) so if we don't check the
  // value of the animation we'll have a stale version of the bounds when we
  // show it and it will appear in the wrong place - typically where the window
  // was located before going to fullscreen.
  return (popup_->IsVisible() || animation_->GetCurrentValue() > 0.0);
#else
  return (popup_->IsVisible());
#endif
}

void ExclusiveAccessBubbleViews::AnimationProgressed(
    const gfx::Animation* animation) {
  float opacity = static_cast<float>(animation_->CurrentValueBetween(0.0, 1.0));
  if (opacity == 0) {
    popup_->Hide();
  } else {
    RequestPresentationFeedback();
    popup_->Show();
    popup_->SetOpacity(opacity);
  }
}

void ExclusiveAccessBubbleViews::AnimationEnded(
    const gfx::Animation* animation) {
  if (animation_->IsShowing()) {
    GetView()->NotifyAccessibilityEventDeprecated(ax::mojom::Event::kAlert,
                                                  true);
  }
  AnimationProgressed(animation);
}

gfx::Rect ExclusiveAccessBubbleViews::GetPopupRect() const {
  gfx::Size size(view_->GetPreferredSize());
  const gfx::Rect widget_bounds =
      bubble_view_context_->GetClientAreaBoundsInScreen();
  int x = widget_bounds.x() + (widget_bounds.width() - size.width()) / 2;

  int top_container_bottom = widget_bounds.y();
#if BUILDFLAG(IS_MAC)
  if (IsFullscreenType(params_.type)) {
    // In macOS fullscreen, AppKit can move the window and content rects when
    // the fullscreen toolbar is revealed. Keep the exit bubble anchored to the
    // fullscreen display's top edge, while preserving the window bounds for
    // horizontal placement.
    top_container_bottom =
        display::Screen::Get()->GetDisplayMatching(widget_bounds).bounds().y();
  }
#endif
#if BUILDFLAG(IS_CHROMEOS)
  if (bubble_view_context_->IsImmersiveModeEnabled()) {
    // Skip querying the top container height in CrOS non-immersive fullscreen
    // because:
    // - The top container height is always zero in non-immersive fullscreen.
    // - Querying the top container height may return the height before entering
    //   fullscreen because layout is disabled while entering fullscreen.
    // A visual glitch due to the delayed layout is avoided in immersive
    // fullscreen because entering fullscreen starts with the top container
    // revealed. When revealed, the top container has the same height as before
    // entering fullscreen.
    top_container_bottom =
        bubble_view_context_->GetTopContainerBoundsInScreen().bottom();
  }
#endif
  // Space between top of screen and popup.
  static constexpr int kPopupTopPx = 45;
  // |desired_top| is the top of the bubble area including the shadow.
  const int desired_top = kPopupTopPx - view_->GetInsets().top();
  const int y = top_container_bottom + desired_top;

  return gfx::Rect(gfx::Point(x, y), size);
}

void ExclusiveAccessBubbleViews::Hide() {
  // This function is guarded by the `ExclusiveAccessBubble::hide_timeout_`
  // timer, so the bubble has been displayed for at least
  // `ExclusiveAccessBubble::kShowTime`.
  //
  // Displayed is not the same as seen, however. A menu may have been covering
  // the bubble for that entire period; see `DismissMenusObscuringBubble()` for
  // why the bubble's z-order does not prevent that. Since `kSnoozeTime` would
  // otherwise suppress the exit instruction for the next 15 minutes, don't let
  // a show that may have gone unseen count. Re-show on the next user
  // interaction instead.
  //
  // This only applies to tab-initiated modes, for the same reason that
  // `DismissMenusObscuringBubble()` does: browser- and extension-initiated
  // fullscreen are user-initiated, and the user commonly opens the app menu
  // shortly after entering them. Re-showing the instruction then is unexpected
  // noise rather than a security benefit. See crbug.com/574452272.
  const bool obscured_by_menu =
      views::MenuController::GetActiveInstance() != nullptr;
  if (IsTabFullscreenType(params_.type) && obscured_by_menu) {
    SetMustShowOnNextInteraction();
  }

  // Similarly, do not report `kTimeout` if a menu may have covered the bubble,
  // as `PointerLockController` treats `kTimeout` as proof that the exit
  // instruction was seen and grants silent pointer lock permission.
  RunHideCallbackIfNeeded(obscured_by_menu
                              ? ExclusiveAccessBubbleHideReason::kInterrupted
                              : ExclusiveAccessBubbleHideReason::kTimeout);
  presentation_cb_.Reset();
  presentation_weak_factory_.InvalidateWeakPtrs();
  waiting_for_bubble_presentation_ = false;
  presentation_watchdog_timer_.Stop();

  animation_->SetSlideDuration(base::Milliseconds(700));
  animation_->Hide();
}

void ExclusiveAccessBubbleViews::Show() {
  const bool already_fully_shown =
      animation_->IsShowing() && !animation_->is_animating();
  if (!animation_->IsShowing()) {
    if (base::FeatureList::IsEnabled(features::kFullscreenBubbleElideOrigin)) {
      // Layout skips hidden bubbles, so their available width may have changed.
      UpdateBounds();
    }
    animation_->SetSlideDuration(base::Milliseconds(350));
    animation_->Show();
  }

#if !BUILDFLAG(IS_MAC)
  // presentation_watchdog_timer_ does not play nicely with the OS-native
  // fullscreen capabilities on Mac. See crbug.com/524763230 and
  // crbug.com/527790135
  // TODO(crbug.com/528276492): Reenable on Mac.
  //
  // In headless mode frames are never presented to a display, so
  // OnFirstPresentation() never runs to stop the watchdog. There is also no
  // human-facing browser window: fullscreen is controlled by the automation
  // client, which can restore the window or terminate the browser without
  // relying on visible exit instructions. Arming the watchdog would make it
  // always fire and spuriously exit fullscreen (e.g. reverting the
  // --start-fullscreen switch shortly after startup).
  if (!headless::IsHeadlessMode()) {
    ArmPresentationWatchdog();
  }
#endif

  if (already_fully_shown) {
    // Already fully visible; AnimationProgressed() will not run, so request
    // presentation feedback directly to restart the hide timer.
    RequestPresentationFeedback();
  }
}

void ExclusiveAccessBubbleViews::ArmPresentationWatchdog() {
  waiting_for_bubble_presentation_ = true;

  // The watchdog protects against the browser window's (fullscreen) contents
  // being on screen while the bubble is not. However, a compositor may
  // legitimately withhold presentation from a window that isn't visible to the
  // user, e.g. a window in an inactive tab of a tiling Wayland compositor such
  // as niri. In that case neither the bubble nor the contents are on screen,
  // so there is nothing to protect against, and exiting fullscreen would be
  // wrong. Only start the watchdog once the browser window has actually
  // presented a frame. See crbug.com/541504510.
  //
  // The popup is not parented on Windows, so look up the browser widget via
  // the bubble's parent view instead of `popup_->parent()`.
  views::Widget* browser_widget = views::Widget::GetTopLevelWidgetForNativeView(
      bubble_view_context_->GetBubbleParentView());
  ui::Compositor* compositor =
      browser_widget ? browser_widget->GetCompositor() : nullptr;
  if (!compositor) {
    StartPresentationWatchdogTimer();
    return;
  }
  if (simulate_unpresented_browser_window_for_testing_) {
    return;
  }
  compositor->RequestSuccessfulPresentationTimeForNextFrame(
      base::BindOnce(&ExclusiveAccessBubbleViews::OnBrowserWindowPresented,
                     weak_ptr_factory_.GetWeakPtr()));
  // Make sure the browser window produces a frame to receive presentation
  // feedback for, even if it otherwise has nothing new to draw. Undamaged
  // frames are not drawn, so a plain ScheduleDraw() is not enough.
  compositor->ScheduleMinimalDamageOnNextCommit();
}

void ExclusiveAccessBubbleViews::OnBrowserWindowPresented(
    const viz::FrameTimingDetails& details) {
  if (!waiting_for_bubble_presentation_ ||
      presentation_watchdog_timer_.IsRunning()) {
    return;
  }
  StartPresentationWatchdogTimer();
}

void ExclusiveAccessBubbleViews::StartPresentationWatchdogTimer() {
  presentation_watchdog_timer_.Start(
      FROM_HERE, base::Milliseconds(1500),
      base::BindOnce(&ExclusiveAccessBubbleViews::OnPresentationTimeout,
                     weak_ptr_factory_.GetWeakPtr()));
}

void ExclusiveAccessBubbleViews::SimulateBrowserWindowPresentedForTesting() {
  OnBrowserWindowPresented(viz::FrameTimingDetails());
}

void ExclusiveAccessBubbleViews::ShowAndStartTimers() {
  StopHideTimer();
  presentation_weak_factory_.InvalidateWeakPtrs();
  presentation_cb_ =
      base::BindOnce(&ExclusiveAccessBubbleViews::OnFirstPresentation,
                     presentation_weak_factory_.GetWeakPtr());
  Show();
  Snooze();
}

void ExclusiveAccessBubbleViews::RequestPresentationFeedback() {
  if (!presentation_cb_) {
    return;
  }
  ui::Compositor* compositor = popup_->GetCompositor();
  if (simulate_gpu_hang_for_testing_) {
    // Do nothing. presentation_cb_ will never be called, triggering watchdog.
  } else if (!compositor || skip_presentation_delay_for_testing_) {
    // Start the hide timer immediately, since we won't get any feedback.
    std::move(presentation_cb_).Run({});
  } else {
    compositor->RequestSuccessfulPresentationTimeForNextFrame(
        std::move(presentation_cb_));
    // A re-show that leaves the text and opacity unchanged damages nothing, and
    // undamaged frames are not drawn, so force minimal damage to guarantee the
    // presentation feedback.
    compositor->ScheduleMinimalDamageOnNextCommit();
  }
}

void ExclusiveAccessBubbleViews::OnWidgetDestroyed(views::Widget* widget) {
  // Although SubtleNotificationView uses WIDGET_OWNS_NATIVE_WIDGET, a close can
  // originate from the OS or some Chrome shutdown codepaths that bypass the
  // destructor.
  views::Widget* popup_on_stack = popup_;
  CHECK(popup_on_stack->HasObserver(this), base::NotFatalUntil::M162);

  // Get ourselves destroyed. Calling ExitExclusiveAccess() won't work because
  // the parent window might be destroyed as well, so asking it to exit
  // fullscreen would be a bad idea.
  bubble_view_context_->DestroyAnyExclusiveAccessBubble();

  // Note: |this| is destroyed on the line above. Check that the destructor was
  // invoked. This is safe to do since |popup_| is deleted via a posted task.
  CHECK(!popup_on_stack->HasObserver(this), base::NotFatalUntil::M162);
}

void ExclusiveAccessBubbleViews::OnFirstPresentation(
    const viz::FrameTimingDetails& details) {
  waiting_for_bubble_presentation_ = false;
  presentation_watchdog_timer_.Stop();
  StartHideTimer();
}

void ExclusiveAccessBubbleViews::RunHideCallbackIfNeeded(
    ExclusiveAccessBubbleHideReason reason) {
  if (first_hide_callback_) {
    std::move(first_hide_callback_).Run(reason);
  }
}

void ExclusiveAccessBubbleViews::OnPresentationTimeout() {
  bubble_view_context_->GetExclusiveAccessManager()->ExitExclusiveAccess();
}
