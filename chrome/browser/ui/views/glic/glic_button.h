// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_GLIC_GLIC_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_GLIC_GLIC_BUTTON_H_

#include <concepts>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/auto_reset.h"
#include "base/callback_list.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/background/glic/glic_launcher_configuration.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service_factory.h"
#include "chrome/browser/glic/browser_ui/glic_vector_icon_manager.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/views/glic/glic_base_shim.h"
#include "chrome/browser/ui/views/glic/glic_button_interface.h"
#include "chrome/browser/ui/views/glic/wayfinding_cue.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "third_party/skia/include/core/SkRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_variant.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/animation/animation_builder.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/label_button.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/menu/menu_item_view.h"
#include "ui/views/controls/menu/menu_model_adapter.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/style/platform_style.h"
#include "ui/views/view_class_properties.h"

class BrowserWindowInterface;
class Profile;
class TabStripNudgeButton;

namespace gfx {
class Canvas;
}  // namespace gfx

namespace views {
class MenuModelAdapter;
class MenuRunner;
}  // namespace views

namespace glic {
inline constexpr int kIconLeftMargin = 4;
inline constexpr int kCloseButtonMargin = 6;
inline constexpr int kLabelWithCloseButtonRightMargin = 12;
inline constexpr int kLabelRightMargin = 8;
inline constexpr ui::ColorId kTextDisabled = ui::kColorLabelForegroundDisabled;

inline constexpr ui::ColorId kForeground =
    kColorNewTabButtonForegroundFrameActive;
inline constexpr ui::ColorId kForegroundOnAltBackground =
    ui::kColorSysOnSurface;

inline constexpr int kCollapsedWidth = 41;
inline constexpr int kSplitFlatEdgetRadius = 2;
inline constexpr int kSplitRoundedEdgeRadius = 10;

template <typename T>
  requires std::derived_from<T, views::LabelButton>
class GlicButton : public GlicBaseShim<T>,
                   public ui::SimpleMenuModel::Delegate {
 public:
  // Local context menu command ID for toggling Record & Replay skill recording.
  // TODO(crbug.com/582753237): Remove once Record & Replay has a dedicated
  // entry point.
  static constexpr int kRecordReplayToggleCommandId = 1;
  static_assert(kRecordReplayToggleCommandId != IDC_GLIC_TOGGLE_PIN);

  // These states represent the button's width and label contents.
  enum class WidthState {
    // Spark icon and "Gemini".
    kNormal,

    // Spark icon, contextual nudge text and "X" close button.
    kNudge,

    // Just the spark icon.
    kCollapsed
  };
  class WidthAnimationController : public gfx::AnimationDelegate {
   public:
    WidthAnimationController(GlicButton<T>& button,
                             base::RepeatingClosure animation_done_callback)
        : button_(button),
          animation_done_callback_(std::move(animation_done_callback)) {}
    ~WidthAnimationController() override { is_resetting_ = true; }

    void Start(WidthState old_state, WidthState new_state) {
      CHECK(old_state != new_state, base::NotFatalUntil::M162);

      const bool to_or_from_nudge =
          old_state == WidthState::kNudge || new_state == WidthState::kNudge;

      const base::TimeDelta duration = GetDuration(old_state, new_state);

      animation_.SetTweenType(to_or_from_nudge ? kNudgeTween : kCollapseTween);
      animation_.SetSlideDuration(duration);
      button_->SetWidthFactor(0.f);
      {
        base::AutoReset<bool> resetting(&is_resetting_, true);
        animation_.Reset(0);
      }
      animation_.Show();

      if (to_or_from_nudge) {
        StartOpacityAnimationsForNudge(new_state);
      }
    }

    gfx::SlideAnimation* GetAnimationForTesting() { return &animation_; }
    bool IsAnimating() const { return animation_.is_animating(); }

   private:
    static constexpr gfx::Tween::Type kNudgeTween = gfx::Tween::EASE_OUT_3;
    // TODO(crbug.com/460400955): Move this constant to a shared location.
    // This should mirror the tween used for TabStripGlicActorTaskIcon.
    static constexpr gfx::Tween::Type kCollapseTween =
        gfx::Tween::ACCEL_20_DECEL_100;

    static base::TimeDelta GetDuration(WidthState old_state,
                                       WidthState new_state) {
      if (old_state == WidthState::kNormal && new_state == WidthState::kNudge) {
        return DurationMs(667);
      }
      return DurationMs(500);
    }

    void StartOpacityAnimationsForNudge(WidthState new_state) {
      if (button_->close_button() == nullptr) {
        return;
      }
      const bool show = (new_state == WidthState::kNudge);
      const float final_close_button_opacity = show ? 1 : 0;
      const base::TimeDelta close_button_fade_start =
          show ? DurationMs(333) : base::TimeDelta();
      const base::TimeDelta close_button_fade_duration =
          show ? DurationMs(333) : DurationMs(117);

      views::AnimationBuilder()
          .Once()
          // Close button opacity, linear.
          .At(close_button_fade_start)
          .SetOpacity(button_->close_button(), final_close_button_opacity)
          .SetDuration(close_button_fade_duration);
    }

    // gfx::AnimationDelegate:
    void AnimationProgressed(const gfx::Animation* animation) override {
      button_->SetWidthFactor(animation->GetCurrentValue());
    }

    void AnimationEnded(const gfx::Animation* animation) override {
      AnimationProgressed(animation);

      button_->OnAnimationEnded();
      animation_done_callback_.Run();
    }

    void AnimationCanceled(const gfx::Animation* animation) override {
      if (!is_resetting_) {
        AnimationEnded(animation);
      }
    }

    raw_ref<GlicButton<T>> button_;
    base::RepeatingClosure animation_done_callback_;
    bool is_resetting_ = false;
    gfx::SlideAnimation animation_{this};
  };

  template <typename... BaseArgs>
  explicit GlicButton(BrowserWindowInterface* browser_window_interface,
                      base::RepeatingClosure expansion_animation_done_callback,
                      const std::u16string& tooltip,
                      const int icon_size,
                      BaseArgs&&... base_args)
      : GlicBaseShim<T>(std::move(base_args)...),
        browser_window_interface_(browser_window_interface),
        profile_(browser_window_interface
                     ? browser_window_interface->GetProfile()
                     : nullptr) {
    Init(expansion_animation_done_callback, tooltip);
  }

  GlicButton(const GlicButton&) = delete;
  GlicButton& operator=(const GlicButton&) = delete;
  ~GlicButton() override = default;

  bool ShouldApplyCustomThemeFallback() const {
    if (!profile_) {
      return false;
    }
    ThemeService* theme_service = ThemeServiceFactory::GetForProfile(profile_);
    return theme_service && (theme_service->UsingExtensionTheme() ||
                             theme_service->UsingAutogeneratedTheme());
  }

  SkColor GetTextColorForTesting(views::Button::ButtonState state) const {
    return this->label()->GetEnabledColor();
  }

  virtual ui::ColorId GetCustomThemeForegroundId() const = 0;
  virtual ui::ColorId GetCustomThemeBackgroundActiveId() const {
    return ui::kColorSysBase;
  }
  virtual ui::ColorId GetCustomThemeBackgroundInactiveId() const {
    return ui::kColorSysBase;
  }
  virtual ui::ColorId GetCustomThemeForegroundActiveId() const {
    return kForegroundOnAltBackground;
  }
  virtual ui::ColorId GetCustomThemeForegroundInactiveId() const {
    return kForegroundOnAltBackground;
  }

  // These functions below work together to hide the nudge label on the static
  // button when another nudge occupies the display space.
  //
  // Suppresses the default label on the glic button with a hide animation.
  virtual void Collapse() {
    WidthState old_width_state = width_state_;
    if (width_state_ == WidthState::kCollapsed) {
      return;
    }
    if (!normal_width_ && width_state_ == WidthState::kNormal &&
        !width_animation_controller_->IsAnimating()) {
      normal_width_ = PreferredSize().width();
    }
    const int current_width = width_animation_controller_->IsAnimating()
                                  ? CalculatePreferredSize({}).width()
                                  : PreferredSize().width();
    SetWidthState(WidthState::kCollapsed);
    SetCloseButtonVisible(false);

    start_width_ = current_width;
    end_width_ = GetCollapsedWidth();

    width_animation_controller_->Start(old_width_state, width_state_);

    this->label()->SetPaintToLayer();
    this->label()->layer()->SetFillsBoundsOpaquely(false);
    this->label()->layer()->SetOpacity(0.0f);
    ApplyTextAndFadeIn(std::make_optional<std::u16string>(u""), DurationMs(0),
                       DurationMs(0));
  }

  // Shows the default label on the glic button with a show animation.
  virtual void Expand() {
    // Update state.
    if (width_state_ != WidthState::kCollapsed) {
      return;
    }
    const int current_width = width_animation_controller_->IsAnimating()
                                  ? CalculatePreferredSize({}).width()
                                  : GetCollapsedWidth();
    WidthState old_width_state = width_state_;
    SetWidthState(WidthState::kNormal);

    start_width_ = current_width;
    end_width_ = normal_width_;
    width_animation_controller_->Start(old_width_state, width_state_);

    const base::TimeDelta kLabelFadeOutDuration = DurationMs(17);
    const base::TimeDelta kNudgeFadeInStart = DurationMs(240);
    const base::TimeDelta kNudgeFadeInDuration = DurationMs(100);
    views::AnimationBuilder()
        .OnEnded(base::BindOnce(&GlicButton<T>::ApplyTextAndFadeIn,
                                weak_ptr_factory_.GetWeakPtr(),
                                std::make_optional(GetLabelText()),
                                /*delay=*/DurationMs(0), kNudgeFadeInDuration))
        .Once()
        .At(kNudgeFadeInStart - kLabelFadeOutDuration)
        .SetOpacity(this->label(), 0)
        .SetDuration(kLabelFadeOutDuration);
  }

  void SetNudgeLabel(std::string label) {
    // Store the new label text until the right moment in the animation to
    // update the view.
    pending_text_ = base::UTF8ToUTF16(label);

    if (width_state_ == WidthState::kNudge) {
      end_width_ = CalculateExpandedWidth();
      SetText(*pending_text_);
      this->PreferredSizeChanged();
    }
  }

  void RestoreDefaultLabel() {
    // Store the new label text until the right moment in the animation to
    // update the view.
    pending_text_ = GetLabelText();
  }

  void SetGlicPanelIsOpen(bool open) {
    // A newer change replaces any close still waiting to be applied.
    pending_panel_closed_ = false;
    pending_panel_closed_weak_ptr_factory_.InvalidateWeakPtrs();
    if (open) {
      hold_open_look_for_wayfinding_ = false;
    }
    if (glic_panel_is_open_ == open) {
      return;
    }
    if (!open &&
        base::FeatureList::IsEnabled(features::kGlicAskGeminiWayfinding) &&
        features::kGlicAskGeminiWayfindingShowUi.Get()) {
      // Whether a Wayfinding cue plays is decided in a task posted on close.
      // Keep the open look until then, so the cue starts from it without the
      // normal look flashing first.
      pending_panel_closed_ = true;
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&GlicButton<T>::ApplyPendingPanelClosed,
                         pending_panel_closed_weak_ptr_factory_.GetWeakPtr()));
      return;
    }
    ApplyGlicPanelIsOpen(open);
  }

  // Keeps the Gemini-open look past the initial posted task while Wayfinding
  // waits for its tip to decide.
  void SetHoldingWayfindingOpenLook(bool hold) {
    if (hold) {
      hold_open_look_for_wayfinding_ = pending_panel_closed_;
      return;
    }
    if (!hold_open_look_for_wayfinding_) {
      return;
    }
    hold_open_look_for_wayfinding_ = false;
    if (pending_panel_closed_) {
      base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&GlicButton<T>::ApplyPendingPanelClosed,
                         pending_panel_closed_weak_ptr_factory_.GetWeakPtr()));
    }
  }

  void ApplyPendingPanelClosed() {
    if (pending_panel_closed_ && !hold_open_look_for_wayfinding_) {
      pending_panel_closed_ = false;
      ApplyGlicPanelIsOpen(false);
    }
  }

  void ApplyGlicPanelIsOpen(bool open) {
    glic_panel_is_open_ = open;
    if (open) {
      StopWayfindingCue();
    }
    // While the Wayfinding cue fades out the open look, keep the colors that
    // draw it. They update when the fade ends.
    if (open || !keep_open_highlight_) {
      UpdateTextAndBackgroundColors();
    }
    UpdateIcon();

    // The tooltip reflects whether clicking will open or close glic.
    std::u16string tooltip_text =
        l10n_util::GetStringUTF16(open ? IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE
                                       : IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP);
    this->SetTooltipText(tooltip_text);

    // The accessibility text mirrors the visible label, unless glic is open (in
    // which case this text should communicate that clicking will close it) or
    // there is no default label (in which case fall back to the tooltip).
    std::u16string accessible_name =
        open
            ? l10n_util::GetStringUTF16(IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE)
            : GetLabelText();
    if (accessible_name.empty()) {
      accessible_name = tooltip_text;
    }
    this->GetViewAccessibility().SetName(accessible_name);
  }

  // Shows where Gemini lives, see `WayfindingCue`.
  void PlayWayfindingCue() {
    StopWayfindingCue();
    // The cue starts from the open look: copy its icon and keep its
    // highlight, then apply the close under them.
    auto* image_view =
        static_cast<views::ImageView*>(this->image_container_view());
    // If the close was already applied, the button shows its normal icon.
    const ui::ImageModel open_icon =
        pending_panel_closed_ || glic_panel_is_open_
            ? image_view->GetImageModel()
            : GetIconForHighlight(icon_size_);
    const gfx::Size open_icon_size = image_view->GetImageBounds().size();
    keep_open_highlight_ = true;
    hold_open_look_for_wayfinding_ = false;
    if (pending_panel_closed_) {
      ApplyPendingPanelClosed();
    } else {
      // The close was already applied, so turn the highlight back on.
      UpdateTextAndBackgroundColors();
    }
    const ui::ImageModel icon = image_view->GetImageModel();
    const gfx::Size icon_size = image_view->GetImageBounds().size();
    // Both icons turn on their own layers, the open one on top, while the
    // button's own icon is hidden. The button can drop its icon's layer at
    // any time, which would lose the turn for a frame.
    // The image view is a direct child, so its bounds are already in this
    // view's unmirrored coordinates.
    const gfx::Rect icon_bounds = image_view->bounds();
    AddOrUpdateWayfindingSpark(wayfinding_spark_, icon, icon_size, icon_bounds);
    AddOrUpdateWayfindingSpark(wayfinding_open_spark_, open_icon,
                               open_icon_size, icon_bounds);
    if (!wayfinding_cue_) {
      wayfinding_cue_ = std::make_unique<WayfindingCue>(
          this, wayfinding_spark_.get(), wayfinding_open_spark_.get(),
          base::BindRepeating(&GlicButton<T>::FadeOpenHighlight,
                              base::Unretained(this)),
          base::BindRepeating(&GlicButton<T>::EndWayfindingSparkTurn,
                              base::Unretained(this)));
    }
    SkBitmap transparent;
    transparent.allocN32Pixels(icon_size.width(), icon_size.height());
    transparent.eraseColor(SK_ColorTRANSPARENT);
    hidden_icon_ = ui::ImageModel::FromImageSkia(
        gfx::ImageSkia::CreateFrom1xBitmap(transparent));
    UpdateIcon();
    wayfinding_cue_->Play();
    views::ElementTrackerViews::GetInstance()->NotifyCustomEvent(
        kGlicWayfindingCuePlayedEventId, this);
  }

  WayfindingCue* wayfinding_cue_for_testing() { return wayfinding_cue_.get(); }

  // The opacity of the Gemini-open highlight, which the Wayfinding cue fades.
  float GetOpenHighlightOpacityForTesting() {
    const std::vector<ui::Layer*> layers =
        this->ink_drop_container()->GetLayersInOrder(
            views::ViewLayer::kExclude);
    return layers.empty() ? 1.0f : layers.front()->opacity();
  }

  void SetIsShowingNudge(bool is_showing) override {
    if (is_showing) {
      SetCloseButtonFocusBehavior(views::View::FocusBehavior::ALWAYS);
      AnnounceNudgeShown();
      ShowNudge();
    } else {
      SetCloseButtonFocusBehavior(views::View::FocusBehavior::NEVER);
      HideNudge();
    }

    this->PreferredSizeChanged();
  }

  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    const int current_preferred_width =
        this->GetLayoutManager()
            ->GetPreferredSize(this, available_size)
            .width();

    const int height =
        T::CalculatePreferredSize(
            views::SizeBounds(current_preferred_width, available_size.height()))
            .height();

    if (!ShouldShowDefaultLabel() && width_state_ != WidthState::kNudge &&
        last_width_state_ == width_state_ &&
        !width_animation_controller_->IsAnimating()) {
      return gfx::Size(std::max(current_preferred_width, height), height);
    }

    // Button must always be at least as wide as it is tall.
    int start = std::max(start_width_, height);
    int end = std::max(end_width_, height);

    // Interpolate based on animation value.
    const int width = std::lerp(start, end, GetWidthFactor());
    return gfx::Size(width, height);
  }

  void OnThemeChanged() override {
    T::OnThemeChanged();
    UpdateTextAndBackgroundColors();
  }

  void StateChanged(views::Button::ButtonState old_state) override {
    T::StateChanged(old_state);

    UpdateTextAndBackgroundColors();
    UpdateIcon();
  }

  void AddedToWidget() override {
    // Both TabStripControlButton and parent LabelButton set up similar logic
    // here for drawing the button as enabled or disabled when window
    // activation changes. Use LabelButton's as TabStripControlButton fails to
    // update the text color when the window goes from inactive to active.
    // TODO(crbug.com/452116005): Make this behavior configurable on
    // TabStripControlButton.
    views::LabelButton::AddedToWidget();

    T::AddedToWidget();
    // Button starts in WidthState::kNormal. Measure that state's width and set
    // `start_width_` and `end_width_` for CalculatePreferredSize().
    if (width_state_ == WidthState::kNormal) {
      if (!normal_width_) {
        normal_width_ = PreferredSize().width();
      }
      start_width_ = normal_width_;
      end_width_ = normal_width_;
    }

    window_did_become_active_subscription_ =
        browser_window_interface_->RegisterDidBecomeActive(
            base::BindRepeating(&GlicButton::OnBrowserWindowDidBecomeActive,
                                base::Unretained(this)));
    window_did_become_inactive_subscription_ =
        browser_window_interface_->RegisterDidBecomeInactive(
            base::BindRepeating(&GlicButton::OnBrowserWindowDidBecomeInactive,
                                base::Unretained(this)));

    UpdateInkdropHoverColor(browser_window_interface_->IsActive());
  }

  void RemovedFromWidget() override {
    SetHoldingWayfindingOpenLook(false);
    StopWayfindingCue();
    window_did_become_active_subscription_ = {};
    window_did_become_inactive_subscription_ = {};
    T::RemovedFromWidget();
  }

  void ShowContextMenuForViewImpl(
      views::View* source,
      const gfx::Point& point,
      ui::mojom::MenuSourceType source_type) override {
    if (!GetPrefService()->GetBoolean(glic::prefs::kGlicPinnedToTabstrip)) {
      return;
    }

    menu_runner_.reset();
    menu_model_adapter_.reset();
    menu_model_ = CreateMenuModel();

    // The cue would fade the menu's highlight too.
    StopWayfindingCue();
    menu_anchor_higlight_ = this->AddAnchorHighlight();

    menu_model_adapter_ = std::make_unique<views::MenuModelAdapter>(
        menu_model_.get(), base::BindRepeating(&GlicButton<T>::OnMenuClosed,
                                               base::Unretained(this)));
    menu_model_adapter_->set_triggerable_event_flags(ui::EF_LEFT_MOUSE_BUTTON |
                                                     ui::EF_RIGHT_MOUSE_BUTTON);
    std::unique_ptr<views::MenuItemView> root =
        menu_model_adapter_->CreateMenu();
    menu_runner_ = std::make_unique<views::MenuRunner>(
        std::move(root),
        views::MenuRunner::HAS_MNEMONICS | views::MenuRunner::CONTEXT_MENU);
    menu_runner_->RunMenuAt(this->GetWidget(), nullptr,
                            this->GetAnchorBoundsInScreen(),
                            views::MenuAnchorPosition::kTopLeft, source_type);
  }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id == IDC_GLIC_TOGGLE_PIN) {
      this->GetPrefService()->SetBoolean(glic::prefs::kGlicPinnedToTabstrip,
                                         false);
      return;
    }
    if (command_id == kRecordReplayToggleCommandId) {
      // TODO(crbug.com/582753237): Remove once Record & Replay has a dedicated
      // entry point.
      if (!base::FeatureList::IsEnabled(
              browser::context_hub::mojom::kRecordReplay) ||
          !GlicEnabling::IsEnabledAndConsentForProfile(profile_)) {
        return;
      }
      if (context_hub::SkillRecordingService* service =
              SkillRecordingServiceFactory::GetForProfile(profile_)) {
        if (service->is_recording()) {
          service->StopRecording();
        } else {
          service->StartRecording();
        }
      }
      return;
    }
    NOTREACHED();
  }

  bool IsContextMenuShowingForTest() {
    return menu_runner_ && menu_runner_->IsRunning();
  }

  const ui::MenuModel* GetMenuModelForTesting() const {
    return menu_model_.get();
  }

  // Sets the button back to its default colors.
  void SetDefaultColors() {
    SetForegroundFrameActiveColorId(kColorNewTabButtonForegroundFrameActive);
    SetForegroundFrameInactiveColorId(
        kColorNewTabButtonForegroundFrameInactive);
    SetBackgroundFrameActiveColorId(kColorNewTabButtonCRBackgroundFrameActive);
    SetBackgroundFrameInactiveColorId(
        kColorNewTabButtonCRBackgroundFrameInactive);

    UpdateTextAndBackgroundColors();
  }

  // Called when the slide animation finishes.
  void OnAnimationEnded() {
    if (IsHidingNudge()) {
      SetCloseButtonVisible(false);
    }

    last_width_state_ = width_state_;
    OnLabelVisibilityChanged();
  }

  bool GetLabelEnabledForTesting() const { return this->label()->GetEnabled(); }

  // Updates the background painter to match the current border insets.
  void RefreshBackground() { UpdateColors(); }

  // Show or hide the split button styling, used when the task indicator is
  // present.
  virtual void SetSplitButtonCornerStyling() {
    SetLeftRightCornerRadii(GetSplitRoundedEdgeRadius(), kSplitFlatEdgetRadius);
  }

  virtual void ResetSplitButtonCornerStyling() = 0;

  void OnBrowserWindowDidBecomeActive(BrowserWindowInterface* bwi) {
    UpdateInkdropHoverColor(true);
  }

  void OnBrowserWindowDidBecomeInactive(BrowserWindowInterface* bwi) {
    UpdateInkdropHoverColor(false);
  }

  void UpdateInkdropHoverColor(bool is_frame_active) {
    SetInkdropHoverColorId(is_frame_active
                               ? kColorTabBackgroundInactiveHoverFrameActive
                               : kColorTabBackgroundInactiveHoverFrameInactive);
    UpdateColors();
  }

  // Subclasses should override GetWidthFactor with their own implementation of
  // width_factor_.
  float GetWidthFactor() const override { return 0.0f; }

  virtual int GetSplitRoundedEdgeRadius() { return kSplitRoundedEdgeRadius; }

 protected:
  virtual void Init(base::RepeatingClosure expansion_animation_done_callback,
                    const std::u16string& tooltip) {
    // Set the label text if not already set
    if (this->label()->GetText().empty()) {
      this->label()->SetText(GetLabelText());
    }
    width_animation_controller_ =
        std::make_unique<GlicButton<T>::WidthAnimationController>(
            *this, std::move(expansion_animation_done_callback));
    this->SetProperty(views::kElementIdentifierKey, kGlicButtonElementId);
    this->SetPaintToLayer();
    this->layer()->SetFillsBoundsOpaquely(false);

    auto* image_view =
        static_cast<views::ImageView*>(this->image_container_view());
    image_view->SetPaintToLayer();
    image_view->layer()->SetFillsBoundsOpaquely(false);

    this->label()->SetPaintToLayer();
    this->label()->layer()->SetFillsBoundsOpaquely(false);
    this->label()->SetSubpixelRenderingEnabled(false);

    if (!this->label()->layer()) {
      // Make sure label() has a layer even if its text is empty, so we can use
      // the same opacity animation whether or not the label has text.
      this->label()->SetPaintToLayer();
    }
    if (!ShouldShowDefaultLabel()) {
      this->label()->SetVisible(false);
    }
    if (close_button() != nullptr) {
      close_button()->SetProperty(
          views::kMarginsKey,
          gfx::Insets().set_left_right(0, kCloseButtonMargin));
      SetCloseButtonVisible(false);
    }

    this->SetTooltipText(tooltip);
    this->GetViewAccessibility().SetName(tooltip);
    this->SetAppearDisabledInInactiveWidget(
        views::PlatformStyle::kInactiveWidgetControlsAppearDisabled);

    SetDefaultColors();

    this->SetVisible(true);

    this->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);

    auto* const layout_manager =
        this->SetLayoutManager(std::make_unique<views::BoxLayout>());
    layout_manager->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kStart);
  }

  void UpdateIcon() override {
    const ui::ImageModel model = !hidden_icon_.IsEmpty() ? hidden_icon_
                                 : glic_panel_is_open_
                                     ? GetIconForHighlight(icon_size_)
                                     : GetNormalIcon(icon_size_);

    this->SetImageModel(views::Button::STATE_NORMAL, model);
    this->SetImageModel(views::Button::STATE_HOVERED, model);
    this->SetImageModel(views::Button::STATE_PRESSED, model);
    this->SetImageModel(views::Button::STATE_DISABLED, model);
  }

  void SetForegroundFrameActiveColorId(ui::ColorId new_color_id) override {
    GlicBaseShim<T>::SetForegroundFrameActiveColorId(new_color_id);
  }
  void SetForegroundFrameInactiveColorId(ui::ColorId new_color_id) override {
    GlicBaseShim<T>::SetForegroundFrameInactiveColorId(new_color_id);
  }
  void SetBackgroundFrameActiveColorId(ui::ColorId new_color_id) override {
    GlicBaseShim<T>::SetBackgroundFrameActiveColorId(new_color_id);
  }
  void SetBackgroundFrameInactiveColorId(ui::ColorId new_color_id) override {
    GlicBaseShim<T>::SetBackgroundFrameInactiveColorId(new_color_id);
  }

  // Callback when the context menu closes.
  void OnMenuClosed() {
    menu_anchor_higlight_.reset();
    menu_runner_.reset();
  }

  PrefService* GetPrefService() { return profile_->GetPrefs(); }

  // Preferred width multiplier, between 0-1. Used to animate button size.
  raw_ptr<views::View> close_button_;

  views::View* close_button() {
    if constexpr (std::is_same_v<T, TabStripNudgeButton>) {
      return T::close_button();
    }
    return close_button_;
  }

  static bool ShouldShowDefaultLabel() {
    return !base::FeatureList::IsEnabled(features::kAgents);
  }

  bool ShouldShowLabel() const {
    return width_state_ == WidthState::kNudge ||
           (width_state_ == WidthState::kNormal && ShouldShowDefaultLabel());
  }

  bool IsHidingNudge() const {
    return (width_state_ == WidthState::kNormal ||
            width_state_ == WidthState::kCollapsed) &&
           last_width_state_ == WidthState::kNudge;
  }

  static std::u16string GetLabelText() {
    return ShouldShowDefaultLabel()
               ? l10n_util::GetStringUTF16(
                     IDS_GLIC_BUTTON_ENTRYPOINT_ASK_GEMINI_LABEL)
               : std::u16string();
  }

  void SetLeftRightCornerRadii(int left, int right) override {
    GlicBaseShim<T>::SetLeftRightCornerRadii(left, right);
  }

  virtual void SetLabelMargins() {
    int right = kLabelRightMargin;
    if ((!close_button() || !close_button()->GetVisible())) {
      right = kLabelWithCloseButtonRightMargin;
    }
    this->label()->SetProperty(views::kMarginsKey,
                               gfx::Insets().set_right(right));
  }

  // Must be implemented by any subclass that does not have T implementing the
  // class.
  void UpdateColors() override { GlicBaseShim<T>::UpdateColors(); }

  WidthState width_state() { return width_state_; }

  int normal_width() { return normal_width_; }

  virtual int GetCollapsedWidth() const { return kCollapsedWidth; }

  const raw_ptr<BrowserWindowInterface> browser_window_interface_;

  // The model adapter for the context menu.
  std::unique_ptr<views::MenuModelAdapter> menu_model_adapter_;

  // Model for the context menu.
  std::unique_ptr<ui::MenuModel> menu_model_;

  // Used to ensure the button remains highlighted while the menu is active.
  std::optional<views::Button::ScopedAnchorHighlight> menu_anchor_higlight_;

  // The Ask Gemini Wayfinding cue, which shows where Gemini lives after the
  // user leaves its panel, and the open icon it turns away. Created the first
  // time the cue plays.
  std::unique_ptr<WayfindingCue> wayfinding_cue_;
  raw_ptr<views::ImageView> wayfinding_spark_ = nullptr;
  raw_ptr<views::ImageView> wayfinding_open_spark_ = nullptr;
  // Shown in place of the button's icon while the cue's icons turn.
  ui::ImageModel hidden_icon_;
  // Whether the panel closed but the button still shows it open, see
  // `SetGlicPanelIsOpen()`.
  bool pending_panel_closed_ = false;
  // Keeps `pending_panel_closed_` from applying while Wayfinding waits for its
  // tip to decide.
  bool hold_open_look_for_wayfinding_ = false;
  // Whether the Gemini-open highlight stays on while the cue fades it out.
  bool keep_open_highlight_ = false;

  // Menu runner for the context menu.
  std::unique_ptr<views::MenuRunner> menu_runner_;

  // Profile corresponding to the browser that this button is on.
  raw_ptr<Profile> profile_;

  // Icon size for Gemini Button.
  const int icon_size_ = 20;

  std::unique_ptr<WidthAnimationController> width_animation_controller_;

  WidthState width_state_ = WidthState::kNormal;

 private:
  // views::LabelButton:
  void SetText(std::u16string_view text) override {
    T::SetText(text);
    // Setting label text seems to clear the margin. Set it again.
    SetLabelMargins();
    if (ShouldApplyCustomThemeFallback()) {
      UpdateColors();
    }
  }

  void PaintButtonContents(gfx::Canvas* canvas) override {
    T::PaintButtonContents(canvas);
    if (wayfinding_cue_ && wayfinding_cue_->is_animating()) {
      wayfinding_cue_->Paint(*canvas, GetHighlightShape());
    }
  }

  // The shape of the button's highlight. In the tab strip it's inset from the
  // button's bounds and has smaller corners than a pill.
  SkRRect GetHighlightShape() const {
    if (views::HighlightPathGenerator* generator =
            this->GetProperty(views::kHighlightPathGeneratorKey)) {
      const SkPath path = generator->GetHighlightPath(this);
      // Empty before layout, or when the insets fill the button.
      if (path.isEmpty()) {
        return SkRRect::MakeEmpty();
      }
      SkRRect shape;
      SkRect rect;
      if (path.isRRect(&shape)) {
        return shape;
      }
      if (path.isOval(&rect)) {
        return SkRRect::MakeOval(rect);
      }
      if (path.isRect(&rect)) {
        return SkRRect::MakeRect(rect);
      }
    }
    const SkRect bounds = gfx::RectToSkRect(this->GetLocalBounds());
    return SkRRect::MakeRectXY(bounds, bounds.height() / 2,
                               bounds.height() / 2);
  }

  // Shows `icon` at `bounds` on `spark`, an icon the Wayfinding cue turns,
  // first adding it as a hidden child on its own layer if needed.
  void AddOrUpdateWayfindingSpark(raw_ptr<views::ImageView>& spark,
                                  const ui::ImageModel& icon,
                                  const gfx::Size& icon_size,
                                  const gfx::Rect& bounds) {
    if (!spark) {
      auto new_spark = std::make_unique<views::ImageView>();
      new_spark->SetProperty(views::kViewIgnoredByLayoutKey, true);
      new_spark->SetCanProcessEventsWithinSubtree(false);
      new_spark->SetPaintToLayer();
      new_spark->layer()->SetFillsBoundsOpaquely(false);
      new_spark->SetVisible(false);
      spark = this->AddChildView(std::move(new_spark));
    }
    spark->SetImage(icon);
    spark->SetImageSize(icon_size);
    spark->SetBoundsRect(bounds);
  }

  // Stops the Wayfinding cue, if it's playing, and undoes what it changed.
  void StopWayfindingCue() {
    if (!wayfinding_cue_) {
      return;
    }
    wayfinding_cue_->Stop();
    for (ui::Layer* layer : this->ink_drop_container()->GetLayersInOrder(
             views::ViewLayer::kExclude)) {
      layer->SetOpacity(1.0f);
    }
    if (keep_open_highlight_) {
      keep_open_highlight_ = false;
      UpdateTextAndBackgroundColors();
    }
  }

  // Fades the Gemini-open highlight to `opacity`. At 0, the highlight ends.
  void FadeOpenHighlight(float opacity) {
    // Ignore calls after the highlight ended, like a repeat at 0.
    if (!keep_open_highlight_) {
      return;
    }
    // The highlight is the ink drop's activated state. Its layers sit beside
    // the ink drop container's own layer.
    const std::vector<ui::Layer*> layers =
        this->ink_drop_container()->GetLayersInOrder(
            views::ViewLayer::kExclude);
    for (ui::Layer* layer : layers) {
      layer->SetOpacity(opacity);
    }
    if (opacity > 0.0f) {
      return;
    }
    keep_open_highlight_ = false;
    UpdateTextAndBackgroundColors();
    if (!glic_panel_is_open_) {
      views::InkDrop* ink_drop =
          views::InkDrop::Get(this->ink_drop_view())->GetInkDrop();
      ink_drop->SnapToHidden();
      // `SnapToHidden()` only hides the ripple. The highlight starts its own
      // fade out, which would flash once the layers are opaque again.
      // Recreating the ink drop drops it, since it isn't fading in.
      ink_drop->HostViewThemeChanged();
    }
    // The ink drop reuses these layers for hover and later highlights, so make
    // them fully opaque again now that the highlight is hidden.
    for (ui::Layer* layer : layers) {
      layer->SetOpacity(1.0f);
    }
  }

  // The cue's icons are done turning, or the cue stopped, so show the button's
  // own icon again.
  void EndWayfindingSparkTurn() {
    hidden_icon_ = ui::ImageModel();
    UpdateIcon();
  }

  void NotifyClick(const ui::Event& event) override {
    // T likely manipulates the ink drop in its NotifyClick(), so
    // if we're using the ink drop to show the button's pressed state, skip
    // T::NotifyClick() and just call the base
    // NotifyClick().
    views::LabelButton::NotifyClick(event);
  }

  // Creates the model for the context menu.
  std::unique_ptr<ui::SimpleMenuModel> CreateMenuModel() {
    std::unique_ptr<ui::SimpleMenuModel> model =
        std::make_unique<ui::SimpleMenuModel>(this);
    model->AddItemWithStringIdAndIcon(
        IDC_GLIC_TOGGLE_PIN, IDS_GLIC_BUTTON_CXMENU_UNPIN,
        ui::ImageModel::FromVectorIcon(
            features::IsRoundedIconsEnabled() ? kKeepOffIcon : kKeepOffOldIcon,
            ui::kColorIcon, 16));
    // TODO(crbug.com/582753237): Remove once Record & Replay has a dedicated
    // entry point.
    if (base::FeatureList::IsEnabled(
            browser::context_hub::mojom::kRecordReplay) &&
        GlicEnabling::IsEnabledAndConsentForProfile(profile_)) {
      if (context_hub::SkillRecordingService* service =
              SkillRecordingServiceFactory::GetForProfile(profile_)) {
        model->AddSeparator(ui::NORMAL_SEPARATOR);
        if (service->is_recording()) {
          model->AddItemWithStringIdAndIcon(
              kRecordReplayToggleCommandId,
              IDS_GLIC_BUTTON_CXMENU_STOP_RECORDING,
              ui::ImageModel::FromVectorIcon(vector_icons::kStopCircleIcon,
                                             ui::kColorIcon, 16));
        } else {
          model->AddItemWithStringIdAndIcon(
              kRecordReplayToggleCommandId, IDS_GLIC_BUTTON_CXMENU_RECORD_SKILL,
              ui::ImageModel::FromVectorIcon(
                  vector_icons::kRadioButtonCheckedIcon, ui::kColorIcon, 16));
        }
      }
    }
    return model;
  }

  void SetCloseButtonFocusBehavior(
      views::View::FocusBehavior focus_behavior) override {
    GlicBaseShim<T>::SetCloseButtonFocusBehavior(focus_behavior);
  }

  void SetInkdropHoverColorId(const ChromeColorIds new_color_id) override {
    GlicBaseShim<T>::SetInkdropHoverColorId(new_color_id);
  }

  // Called every time the contextual cue is shown to make a screen reader
  // announcement.
  void AnnounceNudgeShown() {
    auto announcement = l10n_util::GetStringFUTF16(
        IDS_GLIC_CONTEXTUAL_CUEING_ANNOUNCEMENT,
        GlicLauncherConfiguration::GetToggleHotkey().GetShortcutText());
    this->GetViewAccessibility().AnnounceAlert(announcement);
  }

  void UpdateTextAndBackgroundColors() {
    if (ShouldApplyCustomThemeFallback()) {
      SetBackgroundFrameActiveColorId(GetCustomThemeBackgroundActiveId());
      SetBackgroundFrameInactiveColorId(GetCustomThemeBackgroundInactiveId());
      SetForegroundFrameActiveColorId(GetCustomThemeForegroundActiveId());
      SetForegroundFrameInactiveColorId(GetCustomThemeForegroundInactiveId());
      if (this->GetColorProvider()) {
        this->SetTextColor(
            views::Button::STATE_NORMAL,
            this->GetColorProvider()->GetColor(GetCustomThemeForegroundId()));
      }
    } else {
      SetBackgroundFrameActiveColorId(ui::kColorSysBase);
      SetForegroundFrameActiveColorId(kForegroundOnAltBackground);
    }
    this->SetTextColor(views::Button::STATE_DISABLED, kTextDisabled);

    if (this->GetWidget()) {
      this->SetHighlighted(glic_panel_is_open_ || keep_open_highlight_);
    }

    UpdateColors();
  }

  void SetCloseButtonVisible(bool visible) {
    if (close_button() == nullptr) {
      return;
    }

    close_button()->SetVisible(visible);
    SetLabelMargins();
    this->PreferredSizeChanged();
  }

  void ShowNudge() {
    WidthState old_width_state = width_state_;
    collapsed_before_nudge_shown_ = width_state_ == WidthState::kCollapsed;
    // Don't restart the animation if already nudging.
    if (width_state_ == WidthState::kNudge) {
      return;
    }
    SetWidthState(WidthState::kNudge);

    // Remember the button's original width before changing the text and showing
    // the close button.
    start_width_ = PreferredSize().width();
    if (!ShouldShowDefaultLabel() && !this->label()->GetVisible()) {
      OnLabelVisibilityChanged();
      this->label()->SetVisible(true);
      this->label()->layer()->SetOpacity(0.0f);
    }
    SetCloseButtonVisible(true);
    end_width_ = CalculateExpandedWidth();

    width_animation_controller_->Start(old_width_state, width_state_);

    const base::TimeDelta kLabelFadeOutDuration = DurationMs(17);
    const base::TimeDelta kNudgeFadeInStart = DurationMs(267);
    const base::TimeDelta kNudgeFadeInDuration = DurationMs(100);
    views::AnimationBuilder()
        .OnEnded(base::BindOnce(&GlicButton<T>::ApplyTextAndFadeIn,
                                weak_ptr_factory_.GetWeakPtr(),
                                /*text=*/std::nullopt,
                                /*delay=*/DurationMs(0), kNudgeFadeInDuration))
        .Once()
        .At(kNudgeFadeInStart - kLabelFadeOutDuration)
        .SetOpacity(this->label(), 0)
        .SetDuration(kLabelFadeOutDuration);
  }

  void HideNudge() {
    WidthState old_width_state = width_state_;
    // Only animate if transitioning from kNudge to kNormal or kCollapsed.
    if (width_state_ != WidthState::kNudge) {
      return;
    }
    // If the label was previously collapsed, return to the collapsed state.
    if (collapsed_before_nudge_shown_) {
      Collapse();
      return;
    }

    // If the button wasn't collapsed, it must be transitioning back to kNormal.
    SetWidthState(WidthState::kNormal);

    start_width_ = PreferredSize().width();
    end_width_ = normal_width_;
    width_animation_controller_->Start(old_width_state, width_state_);

    const base::TimeDelta kNudgeFadeOutStart = DurationMs(0);
    const base::TimeDelta kNudgeFadeOutDuration = DurationMs(133);
    const float kNudgeFinalOpacity = ShouldShowDefaultLabel() ? 0.5f : 0.0f;
    const base::TimeDelta kLabelFadeInStart = DurationMs(34);
    const base::TimeDelta kLabelFadeInDuration = DurationMs(17);

    views::AnimationBuilder()
        .OnEnded(base::BindOnce(&GlicButton<T>::ApplyTextAndFadeIn,
                                weak_ptr_factory_.GetWeakPtr(),
                                std::make_optional(GetLabelText()),
                                kLabelFadeInStart, kLabelFadeInDuration))
        .Once()
        .At(kNudgeFadeOutStart)
        .SetOpacity(this->label(), kNudgeFinalOpacity)
        .SetDuration(kNudgeFadeOutDuration);
  }

  void ApplyTextAndFadeIn(std::optional<std::u16string> text,
                          base::TimeDelta delay,
                          base::TimeDelta duration) {
    if (width_state_ == WidthState::kCollapsed && text && !text->empty()) {
      return;
    }
    if (width_state_ == WidthState::kNudge && pending_text_) {
      SetText(*pending_text_);
    } else if (text) {
      SetText(*text);
    }

    // This moment coincides with the highlight being midway through its opacity
    // animation. Update text and icon for the final highlight state now.
    UpdateTextAndBackgroundColors();
    UpdateIcon();

    if (width_state_ == WidthState::kNudge && ShouldShowDefaultLabel()) {
      // Start at 50% opacity if replacing default label with nudge.
      this->label()->layer()->SetOpacity(0.5);
    }

    views::AnimationBuilder()
        .Once()
        .At(delay)
        .SetOpacity(this->label(), 1)
        .SetDuration(duration);
  }

  int CalculateExpandedWidth() {
    int nudge_text_width = 0;
    // May be unset in tests.
    // TODO(449773402): pending_text_ should always be set here.
    if (pending_text_) {
      // Measure the nudge text.
      auto render_text = gfx::RenderText::CreateRenderText();
      render_text->SetText(*pending_text_);
      render_text->SetFontList(this->label()->font_list());
      nudge_text_width = render_text->GetStringSize().width();
    }

    const int old_width = PreferredSize().width();
    const int current_label_width =
        this->label()->GetVisible() ? this->label()->GetPreferredSize().width()
                                    : 0;
    int label_margin_delta = 0;
    if (current_label_width == 0 && nudge_text_width > 0) {
      // BoxLayout skips a zero-width child's trailing margin (and all margins
      // for a hidden child); include it when expanding from an empty label.
      if (const gfx::Insets* label_margins =
              this->label()->GetProperty(views::kMarginsKey)) {
        label_margin_delta = this->label()->GetVisible()
                                 ? label_margins->right()
                                 : label_margins->width();
      }
    }
    const int extra_label_width =
        nudge_text_width > 0 ? GetExtraNudgeLabelWidth() : 0;
    // Replace old label with new.
    int new_width = old_width - current_label_width + nudge_text_width +
                    label_margin_delta + extra_label_width;
    if (last_width_state_ == WidthState::kCollapsed &&
        ShouldShowDefaultLabel() && label_margin_delta == 0) {
      // Add extra margin if the label was previously collapsed, as the
      // old_width is smaller.
      new_width += kCloseButtonMargin;
    }
    return new_width;
  }

  virtual int GetExtraNudgeLabelWidth() const { return 0; }

  void SetWidthState(WidthState state) {
    last_width_state_ = width_state_;
    width_state_ = state;
  }

  gfx::Size PreferredSize() const {
    return this->GetLayoutManager()->GetPreferredSize(this);
  }

  virtual void OnLabelVisibilityChanged() {}

  static const gfx::VectorIcon& GlicVectorIcon() {
    return GlicVectorIconManager::GetVectorIcon(IDR_GLIC_BUTTON_VECTOR_ICON);
  }

  ui::ImageModel GetNormalIcon(const int icon_size) {
    const int icon_id = GetGlicProviderSpec(profile_).GetEntryPointIconId();
    return ui::ImageModel::FromImageSkia(
        *ui::ResourceBundle::GetSharedInstance().GetImageSkiaNamed(icon_id));
  }

  ui::ImageModel GetIconForHighlight(const int icon_size) {
    ui::ColorId foreground_color_id = kForeground;
    if (ShouldApplyCustomThemeFallback()) {
      foreground_color_id = GetCustomThemeForegroundId();
    }
    return ui::ImageModel::FromVectorIcon(GlicVectorIcon(), foreground_color_id,
                                          icon_size);
  }

  // Helper for making animation durations instant if animations are disabled.
  static base::TimeDelta DurationMs(int duration_ms) {
    return gfx::Animation::ShouldRenderRichAnimation()
               ? base::Milliseconds(duration_ms)
               : base::TimeDelta();
  }

  // Start and end values for width animations.
  int start_width_ = 0;
  int end_width_ = 0;

  // Holds the incoming nudge text until the point in the animation when it can
  // be applied.
  std::optional<std::u16string> pending_text_;

  bool glic_panel_is_open_ = false;

  // Width of the button when in WidthState::kNormal, set in AddedToWidget().
  int normal_width_ = 0;
  WidthState last_width_state_ = WidthState::kNormal;
  // Whether or not the button was collapsed before the nudge was shown.
  bool collapsed_before_nudge_shown_ = false;

  // Window active and inactive subscriptions for changing the hover color.
  base::CallbackListSubscription window_did_become_active_subscription_;
  base::CallbackListSubscription window_did_become_inactive_subscription_;

  // Only for the task that applies a close, so a newer change can cancel it.
  base::WeakPtrFactory<GlicButton> pending_panel_closed_weak_ptr_factory_{this};
  base::WeakPtrFactory<GlicButton> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_UI_VIEWS_GLIC_GLIC_BUTTON_H_
