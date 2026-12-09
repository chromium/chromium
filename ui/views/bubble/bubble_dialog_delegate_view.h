// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_BUBBLE_BUBBLE_DIALOG_DELEGATE_VIEW_H_
#define UI_VIEWS_BUBBLE_BUBBLE_DIALOG_DELEGATE_VIEW_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/functional/callback_forward.h"
#include "base/functional/callback_helpers.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_span.h"
#include "base/memory/weak_ptr.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "ui/accessibility/ax_enums.mojom-forward.h"
#include "ui/base/class_property.h"
#include "ui/base/interaction/anchored_dialog_registry.h"
#include "ui/base/interaction/element_highlighter.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_utils.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/color/color_variant.h"
#include "ui/compositor/layer_type.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_tracker.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"
#include "ui/views/window/dialog_delegate.h"

#if BUILDFLAG(IS_MAC)
#include "ui/base/cocoa/bubble_closer.h"
#endif

class AppDialogView;
class BruschettaUninstallerView;
class ChromeLabsBubbleView;
class ContentSettingBubbleContents;
class CriticalNotificationBubbleView;
class CrostiniForceCloseView;
class CrostiniRecoveryView;
class CrostiniUninstallerView;
class CrostiniUpdateFilesystemView;
class DiceWebSigninInterceptionBubbleView;
class ExtensionInstallDialogView;
class ExtensionPopup;
class ExtensionsMenuView;
class FlyingIndicator;
class GlobalErrorBubbleView;
class HomePageUndoBubble;
class MediaDialogView;
class HatsNextWebDialog;
class IncognitoClearBrowsingDataDialog;
class IOSPromoBubbleView;
class LocationBarBubbleDelegateView;
class NetworkProfileBubbleView;
class PageInfoBubbleViewBase;
class PermissionPromptBaseView;
class ProfileMenuViewBase;
class RemoveSuggestionBubbleDialogDelegateView;
class StoragePressureBubbleView;
class TabGroupEditorBubbleView;
class TabHoverCardBubbleView;
class TestBubbleView;
class ToolbarActionHoverCardBubbleView;
class ScreenshotSurfaceTestDialog;
class WebBubbleView;
class WebUIBubbleDialogView;
FORWARD_DECLARE_TEST(InProcessBrowserTest,
                     RunsScheduledLayoutOnAnchoredBubbles);

namespace arc {
class ArcSplashScreenDialogView;
class BaseDialogDelegateView;
class ResizeConfirmationDialogView;

namespace input_overlay {
class DeleteEditShortcut;
class RichNudge;
}  // namespace input_overlay
}  // namespace arc

namespace ash {
class AnchoredNudge;
class ContextualNudge;
class DictationBubbleView;
class FaceGazeBubbleView;
class GameDashboardMainMenuView;
class HelpBubbleViewAsh;
class ImeModeIndicatorView;
class KioskAppInstructionBubble;
class MouseKeysBubbleView;
class NetworkInfoBubble;
class NetworkStateListInfoBubble;
class PaletteWelcomeBubbleView;
class QuickInsertCapsLockStateView;
class QuickInsertPreviewBubbleView;
class ShelfBubble;
class TestBubbleDialogDelegateView;
class TestBubbleDialogDelegate;
class TrayBubbleView;
FORWARD_DECLARE_TEST(OverviewSessionTest, DoNotHideBubbleTransient);
FORWARD_DECLARE_TEST(SnapGroupOverviewTest, BubbleTransientIsVisibleInOverview);
FORWARD_DECLARE_TEST(
    SnapGroupDesksTest,
    NoCrashWhenDraggingOverviewGroupItemWithBubbleToAnotherDesk);
FORWARD_DECLARE_TEST(SnapGroupTest,
                     NoCrashWhenReSnappingSecondaryToPrimaryWithTransient);

namespace sharesheet {
class SharesheetBubbleView;
}
}  // namespace ash

namespace autofill {
class CardUnmaskAuthenticationSelectionDialogView;
class CardUnmaskPromptViews;
}  // namespace autofill

namespace captions {
class CaptionBubble;
}

namespace chromeos {
class MultitaskMenu;
}

namespace gfx {
class Rect;
}

namespace lens {
class LensPreselectionBubble;
class LensRegionSearchInstructionsView;
}  // namespace lens

namespace media_router {
class CastDialogView;
}  // namespace media_router

namespace toasts {
class ToastView;
}

namespace ui::ime {
class AnnouncementView;
class CandidateWindowView;
class GrammarSuggestionWindow;
class InfolistWindow;
class SuggestionWindowView;
class UndoWindow;
}  // namespace ui::ime

namespace user_education {
class HelpBubbleView;

namespace test {
class TestCustomHelpBubbleView;
}
}  // namespace user_education

namespace views {

class AnchorTestBubbleDialogDelegateView;
class Button;
class FocusManagerTestBubbleDialogDelegateView;
class FrameViewTestBubbleDialogDelegateView;
class InfoBubble;
class InteractionSequenceViewsTest;
class TestBubbleDialogDelegateView;
class TestBubbleView;
class TouchSelectionMenuViews;

namespace examples {
template <class DialogType>
class DialogExampleDelegate;
class ExampleBubble;
class LoginBubbleDialogView;
}  // namespace examples

namespace test {
class SimpleBubbleView;
class TestBubbleView;
class WidgetTestBubbleDialogDelegateView;
FORWARD_DECLARE_TEST(DesktopWidgetTestInteractive, FocusChangesOnBubble);
FORWARD_DECLARE_TEST(InteractionTestUtilViewsTest, ActivateSurface);
FORWARD_DECLARE_TEST(InteractionTestUtilViewsTest, Confirm);
}  // namespace test

class VIEWS_EXPORT BubbleDialogDelegate
    : public DialogDelegate,
      public ui::AnchoredDialogRegistry::FocusTarget {
 public:
  // Creates a bubble anchored to `anchor` with a TOP_LEFT arrow. Use
  // SetArrow(), set_shadow_config() and SetAutosize() to configure the bubble
  // before its widget is created.
  explicit BubbleDialogDelegate(BubbleAnchor anchor = {});
  explicit BubbleDialogDelegate(View* anchor_view);

  // DEPRECATED: Use the constructors above with SetArrow(),
  // set_shadow_config() and SetAutosize() instead. Existing callers will be
  // migrated and these constructors removed.
  BubbleDialogDelegate(
      BubbleAnchor anchor,
      BubbleBorder::Arrow arrow,
      BubbleBorder::Shadow shadow = BubbleBorder::DIALOG_SHADOW,
      bool autosize = false);
  BubbleDialogDelegate(
      View* anchor_view,
      BubbleBorder::Arrow arrow,
      BubbleBorder::Shadow shadow = BubbleBorder::DIALOG_SHADOW,
      bool autosize = false);
  BubbleDialogDelegate(const BubbleDialogDelegate& other) = delete;
  BubbleDialogDelegate& operator=(const BubbleDialogDelegate& other) = delete;
  ~BubbleDialogDelegate() override;

  // DialogDelegate:
  BubbleDialogDelegate* AsBubbleDialogDelegate() final;
  std::unique_ptr<FrameView> CreateFrameView(Widget* widget) override;
  ClientView* CreateClientView(Widget* widget) final;
  ax::mojom::Role GetAccessibleWindowRole() final;

  // ui::AnchoredDialogRegistry::FocusTarget:
  // Moves focus into the bubble the same way views::FocusManager does when
  // focus traversal enters a dialog anchored to a View: to the first focusable
  // view, or to the last one if `reverse` is true.
  bool FocusFromAnchor(bool reverse) override;

  // Create and initialize the bubble Widget with proper bounds.
  // It's preferred to used `CLIENT_OWNS_WIDGET` as ownership. With
  // `CLIENT_OWNS_WIDGET` as ownership, the returned Widget's lifetime must be
  // managed by the caller. This is usually done by wrapping the pointer as a
  // unique_ptr using base::WrapUnique().
  //
  //  If you encounter problems with this ownership mode, please file a bug.
  //
  // STRONGLY DISCOURAGED - USE CreateBubble() BELOW.
  static Widget* CreateBubbleDeprecated(
      std::unique_ptr<BubbleDialogDelegate> bubble_delegate,
      Widget::InitParams::Ownership ownership);

  // STRONGLY DISCOURAGED - USE CreateBubble() BELOW.
  static Widget* CreateBubbleDeprecated(
      BubbleDialogDelegate* bubble_delegate,
      Widget::InitParams::Ownership ownership);

  // Preferred factory for bubbles. Creates a `CLIENT_OWNS_WIDGET` bubble
  // wrapped in a `ScopedWidget` owning `delegate`, or transfers View-derived
  // delegates to the bubble's View tree. For `ui::DialogModel` bubbles, prefer
  // `BubbleDialogModelHost::CreateScopedBubble`.
  static ScopedWidget CreateScopedBubble(
      std::unique_ptr<BubbleDialogDelegate> delegate,
      ScopedWidget::OnCloseCallback on_close = base::DoNothing());

  // Creates a bubble whose `delegate` is owned by the caller and outlives the
  // returned `ScopedWidget`.
  static ScopedWidget CreateScopedBubbleWithUnownedDelegate(
      BubbleDialogDelegate* delegate,
      ScopedWidget::OnCloseCallback on_close = base::DoNothing());

  // Legacy CLIENT_OWNS_WIDGET factory. Prefer `CreateScopedBubble` above.
  // `delegate` MUST outlive the returned `Widget`.
  static std::unique_ptr<Widget> CreateBubble(
      BubbleDialogDelegate* delegate,
      Widget::ClosedCallback on_close = base::NullCallback());

  //////////////////////////////////////////////////////////////////////////////
  // The anchor view and rectangle:
  //
  // The anchor view takes priority over the anchor rectangle.
  // If the anchor moves, BubbleDialogDelegate will move its Widget to maintain
  // the same position relative to its anchor. If an anchor view is used this
  // happens automatically; if an anchor rect is used, the new anchor rect needs
  // to be supplied via SetAnchorRect().

  void SetAnchorView(View* view);
  View* GetAnchorView() const;

  // `main_image` must be empty or a `gfx::Image`, not a `VectorIconModel`.
  void SetMainImage(ui::ImageModel main_image);
  const ui::ImageModel& GetMainImage() const { return main_image_; }

  // GetAnchorRect() takes into account the presence of an anchor view, while
  // anchor_rect() always returns the configured anchor rect, regardless of
  // whether there is also an anchor view. While it is possible to override
  // GetAnchorRect(), you should not need to do so; if you do, you must remember
  // to call OnAnchorBoundsChanged() when the return value of GetAnchorRect()
  // changes.
  //
  // TODO(ellyjones): Remove overrides of GetAnchorRect() and make this not
  // virtual.
  virtual gfx::Rect GetAnchorRect() const;
  const std::optional<gfx::Rect>& anchor_rect() const { return anchor_rect_; }
  void SetAnchorRect(const gfx::Rect& rect);

  // Whether the bubble will try to stay inside the bounds of its anchor
  // view/rect.
  bool use_anchor_window_bounds() const { return use_anchor_window_bounds_; }
  void SetUseAnchorWindowBounds(bool use_anchor_bounds);

  //////////////////////////////////////////////////////////////////////////////
  // The generic anchor:
  //
  // Use this when you want to anchor the bubble to a DOM element in WebUI,
  // represented by a TrackedElementWebUI.
  //
  // The BubbleAnchor is a generic type that can be constructed from a
  // views::View* or a ui::TrackedElement*. This is designed to be transparently
  // constructed from a views::View*, so that code that previously uses an
  // anchor view can easily migrate to accept a WebUI anchor.
  void SetAnchor(BubbleAnchor anchor);
  BubbleAnchor GetAnchor() const;

  // Returns the focus-traversable BubbleDialogDelegate anchored to `anchor`, or
  // nullptr if none exists.
  static BubbleDialogDelegate* GetAnchoredDialog(BubbleAnchor anchor);

  // Returns true when this is anchored on the same thing in `anchor`; this is
  // needed since GetAnchor() can return different representations than what
  // was initially passed in.
  bool IsSameAnchor(BubbleAnchor anchor) const;

  //////////////////////////////////////////////////////////////////////////////
  // The anchor widget:
  //
  // The bubble will close when the anchor widget closes. Also, when the anchor
  // widget moves, the bubble will recompute its location from its anchor view.
  // The bubble will also cause its anchor widget to paint as active when the
  // bubble is active, and will optionally resize itself to fit within the
  // anchor widget if the anchor widget's size changes.
  //
  // The anchor widget can be explicitly set, or is implied by the anchor view
  // or by the generic anchor.
  void SetAnchorWidget(views::Widget* anchor_widget);
  Widget* anchor_widget() { return anchor_widget_; }
  const Widget* anchor_widget() const { return anchor_widget_; }

  //////////////////////////////////////////////////////////////////////////////
  // The arrow:
  //
  // Each bubble has an "arrow", which describes the relationship between the
  // bubble's position and the position of its anchor view. The arrow also
  // supplies the - anchor offset eg, a top-left arrow puts the bubble below and
  // to the right of the anchor view, and so on. The "arrow" name is a holdover
  // from an earlier time when the arrow was an actual visual marker on the
  // bubble's border as well, but these days the arrow has no visual presence.
  //
  // The arrow is automatically flipped in RTL locales, and by default is
  // manually adjusted if necessary to fit the bubble on screen.

  // Sets the desired arrow for the bubble and updates the bubble's bounds.
  void SetArrow(BubbleBorder::Arrow arrow);
  BubbleBorder::Arrow arrow() const { return arrow_; }

  // Sets the arrow without recalculating or updating bounds. This could be used
  // before another function call which also sets bounds, so that bounds are
  // not set multiple times in a row. When animating bounds changes, setting
  // bounds twice in a row can make the widget position jump.
  // TODO(crbug.com/41470150) It would be good to be able to re-target the
  // animation rather than expect callers to use SetArrowWithoutResizing if they
  // are also changing the anchor rect, or similar.
  void SetArrowWithoutResizing(BubbleBorder::Arrow arrow);

  // Whether the arrow will be automatically adjusted and the bubble bounds
  // clamped if needed to fit the bubble within the available screen bounds
  // (work area).
  bool adjust_if_offscreen() const { return adjust_if_offscreen_; }
  void set_adjust_if_offscreen(bool adjust) {
    adjust_if_offscreen_ = adjust;
    adjust_if_offscreen_explicitly_set_ = true;
  }

  //////////////////////////////////////////////////////////////////////////////
  // Shadows:
  //
  // Bubbles may optionally have a shadow. Only some platforms support drawing
  // custom shadows on a bubble.

  struct ShadowConfiguration {
    BubbleBorder::Shadow shadow_type = BubbleBorder::DIALOG_SHADOW;
    // Custom MD shadow elevation. A null value yields the default BubbleBorder
    // MD shadow.
    std::optional<int> elevation = std::nullopt;
    // Whether to avoid the bubble's shadow overlapping the anchor.
    bool avoid_overlap_shadow = false;
  };

  BubbleBorder::Shadow GetShadow() const;
  // Returns the shadow configuration as set. Unlike GetShadow(), this does not
  // account for platform support (e.g. window compositing).
  const ShadowConfiguration& shadow_config() const { return shadow_config_; }
  // Must be called before the bubble's widget is created.
  void set_shadow_config(const ShadowConfiguration& shadow_config) {
    CHECK(!GetWidget());
    shadow_config_ = shadow_config;
  }

  //////////////////////////////////////////////////////////////////////////////
  // Border style:
  //
  // Bubbles may optionally customize the insets and stroke of their border.

  struct BorderStyle {
    // Explicit border insets. A null value yields the default BubbleBorder
    // insets, which are derived from the shadow and elevation.
    std::optional<gfx::Insets> insets = std::nullopt;
    // Whether to draw the border stroke. If null, the stroke is drawn only when
    // the bubble has a shadow (i.e. GetShadow() is not NO_SHADOW) and no custom
    // ShadowConfiguration::elevation is set.
    std::optional<bool> draw_border_stroke = std::nullopt;
  };

  const BorderStyle& border_style() const { return border_style_; }
  // Must be called before the bubble's widget is created (i.e. before
  // CreateBubble()).
  void set_border_style(const BorderStyle& style) {
    CHECK(!GetWidget());
    border_style_ = style;
  }

  // Call this method to inform BubbleDialogDelegate that the return value of
  // GetAnchorRect() has changed. You only need to do this if you have
  // overridden GetAnchorRect(); if you are using an anchor view, tracked
  // element, or anchor rect normally, do not call this.
  virtual void OnAnchorBoundsChanged();

  // Call this method to update view shown time stamp of underneath input
  // protectors.
  void UpdateInputProtectorsTimeStamp();

  //////////////////////////////////////////////////////////////////////////////
  // Subtitle:
  //
  // Bubbles have an optional a Subtitle label under the Title.
  // This subtitle label is represented in BubbleFrameView.

  // This method is virtual for BubbleFrameViewUnitTest purposes.
  // Not intended to be overridden in production.
  virtual std::u16string GetSubtitle() const;
  void SetSubtitle(const std::u16string& subtitle);

  bool GetSubtitleAllowCharacterBreak() const;
  void SetSubtitleAllowCharacterBreak(bool allow);

  bool is_autosized() const { return autosize_; }
  // Sets whether the bubble's widget resizes itself to fit its contents. Must
  // be called before the bubble's widget is created (i.e. before
  // CreateBubble()).
  void SetAutosize(bool autosize);

  //////////////////////////////////////////////////////////////////////////////
  // Miscellaneous bubble behaviors:
  //

  // Represents a pin that prevents a widget from closing on deactivation, even
  // if `close_on_deactivate` is set to true. Prevents closing on deactivation
  // until its destruction; if it outlives the widget it does nothing.
  class VIEWS_EXPORT CloseOnDeactivatePin {
   public:
    virtual ~CloseOnDeactivatePin();

    CloseOnDeactivatePin(const CloseOnDeactivatePin&) = delete;
    void operator=(const CloseOnDeactivatePin&) = delete;

   private:
    class Pins;
    friend class BubbleDialogDelegate;
    explicit CloseOnDeactivatePin(base::WeakPtr<Pins> pins);

    const base::WeakPtr<Pins> pins_;
  };

  // Whether the bubble closes when it ceases to be the active window.
  void set_close_on_deactivate(bool close) { close_on_deactivate_ = close; }

  // Returns whether the bubble should close on deactivation. May not match
  // `close_on_deactivate` if PreventCloseOnDeactivate() has been called.
  bool ShouldCloseOnDeactivate() const;

  // Prevents close-on-deactivate for the duration of the lifetime of the pin
  // that is returned. The pin does nothing after the widget is closed.
  std::unique_ptr<CloseOnDeactivatePin> PreventCloseOnDeactivate();

  // Explicitly set the element to automatically highlight when the bubble is
  // shown. By default the anchor is highlighted, if it is highlightable
  // (e.g. a button). The element is looked up by `id`, in the context based on
  // the anchor widget.
  void SetHighlightedElement(ui::ElementIdentifier id);

  // Same as above, but looks up `id` in `context` instead of the context based
  // on the anchor widget. Use this when the element lives in a different
  // context than the anchor widget, e.g. an element in a WebUI that has its own
  // element context.
  void SetHighlightedElement(ui::ElementIdentifier id,
                             ui::ElementContext context);

  // The bubble's parent window - this can only be usefully set before creating
  // the bubble's widget. If there is one, the bubble will be stacked above it,
  // and it will become the Views parent window for the bubble.
  //
  // TODO(ellyjones):
  // - When does one actually need to call this?
  // - Why is it separate from the anchor widget?
  // - Why do most bubbles seem to work fine without this?
  gfx::NativeView parent_window() const { return parent_window_; }
  void set_parent_window(gfx::NativeView window) { parent_window_ = window; }

  bool has_parent() { return has_parent_; }
  // Must be called before the bubble's widget is created.
  void set_has_parent(bool has_parent) {
    CHECK(!GetWidget());
    has_parent_ = has_parent;
  }

  // Whether the bubble accepts mouse events or not.
  bool accept_events() const { return accept_events_; }
  void set_accept_events(bool accept_events) { accept_events_ = accept_events; }

  // Whether the bubble accepts drag and drop.
  bool accept_drag_drop() const { return accept_drag_drop_; }
  void set_accept_drag_drop(bool accept_drag_drop) {
    accept_drag_drop_ = accept_drag_drop;
  }

  // Whether focus can traverse from the anchor into the bubble. Only meaningful
  // if there is an anchor view, or an anchor that is a non-Views TrackedElement
  // (see ui::AnchoredDialogRegistry).
  // TODO(pbos): See if this can be inferred from if the bubble is activatable
  // or if there's anything focusable within the dialog. This is currently used
  // for bubbles that should never receive focus and we should be able have
  // focus go through a bubble if nothing's focusable within it. Without this
  // set to `false`, the existence of an InfoBubble in the QR reader bubble will
  // break focus order in the parent dialog. This is a bug for which
  // set_focus_traversable_from_anchor_view(false) is used as a workaround. See
  // if fixing that bug removes the need for this for other dialogs.
  void set_focus_traversable_from_anchor_view(bool focusable) {
    focus_traversable_from_anchor_view_ = focusable;
    UpdateAnchoredDialogRegistration();
  }

  // If this is true and either:
  // - The anchor View is a Button, or
  // - The anchor is a TrackedElement that can be highlighted, or
  // - The highlighted Button or the highlighted element are set,
  // then BubbleDialogDelegate will ask the anchor View / highlighted button to
  // highlight itself when the BubbleDialogDelegate's Widget is shown.
  void set_highlight_button_when_shown(bool highlight) {
    highlight_button_when_shown_ = highlight;
  }

  //////////////////////////////////////////////////////////////////////////////
  // Layout & colors:
  //
  // In general you shouldn't need to call any setters. If the default bubble
  // look and feel does not work for your use case, BubbleDialogDelegate may not
  // be a good fit for the UI you are building.

  ui::ColorVariant background_color() const { return background_color_; }
  void SetBackgroundColor(ui::ColorVariant color);

  // Sets the content margins to a default picked for smaller bubbles.
  void UseCompactMargins();

  // Set/Get the layer type of the bubble widget and client view. The setter
  // must be called before the bubble's widget is created.
  ui::LayerType layer_type() const { return layer_type_; }
  void set_layer_type(ui::LayerType layer_type) {
    CHECK(!GetWidget());
    CHECK(layer_type == ui::LAYER_TEXTURED ||
          layer_type == ui::LAYER_NOT_DRAWN);
    layer_type_ = layer_type;
  }

  // Override to provide custom parameters before widget initialization.
  virtual void OnBeforeBubbleWidgetInit(Widget::InitParams* params,
                                        Widget* widget) const {}

  // Get the maximum available screen space to place a bubble anchored to
  // |anchor| at |arrow|. If offscreen adjustment is on, this would return
  // the max space corresponding to the possible arrow positions of the bubble.
  // NOTE: This function should not be called in ozone platforms where global
  // screen coordinates are not available.
  static gfx::Size GetMaxAvailableScreenSpaceToPlaceBubble(
      BubbleAnchor anchor,
      BubbleBorder::Arrow arrow,
      bool adjust_if_offscreen,
      BubbleFrameView::PreferredArrowAdjustment arrow_adjustment);

  // Get the available space to place a bubble anchored to |anchor_rect| at
  // |arrow| inside |screen_rect|.
  static gfx::Size GetAvailableSpaceToPlaceBubble(BubbleBorder::Arrow arrow,
                                                  gfx::Rect anchor_rect,
                                                  gfx::Rect screen_rect);

  // Resize the bubble to fit its contents, and maybe move it if needed to keep
  // it anchored properly. This does not need to be invoked normally. This
  // should be called only if you need to force update the bounds of the widget
  // and/or position of the bubble, for example if the size of the bubble's
  // content view changed.
  // TODO(crbug.com/41493925) Not recommended; Use SetAutosize() instead.
  void SizeToContents();

  // Override this method if you want to position the bubble regardless of its
  // anchor, while retaining the other anchor view logic.
  virtual gfx::Rect GetBubbleBounds();

  using GetAvailableScreenBoundsCallback =
      BubbleFrameView::GetAvailableScreenBoundsCallback;

  // This sets the callback to customize how the BubbleFrameView calculates the
  // available screen bounds. When it is not set, the default implementation in
  // BubbleFrameView is used. Must be called before the bubble's widget is
  // created.
  void set_available_screen_bounds_callback(
      GetAvailableScreenBoundsCallback callback) {
    CHECK(!GetWidget());
    available_screen_bounds_callback_ = std::move(callback);
  }

 protected:
  // A helper class for logging UMA metrics related to bubbles.
  // The class logs metrics to:
  // 1. An aggregated histogram for all bubbles.
  // 2. A histogram specific to a bubble subclass when its name is provided.
  class VIEWS_EXPORT BubbleUmaLogger {
   public:
    BubbleUmaLogger();
    ~BubbleUmaLogger();

    void set_delegate(views::BubbleDialogDelegate* delegate) {
      delegate_ = delegate;
    }
    void set_bubble_view(views::View* view) { bubble_view_ = view; }

    void set_allowed_class_names_for_testing(
        const base::span<const char* const>& value) {
      allowed_class_names_for_testing_ = value;
    }

    std::optional<std::string> GetBubbleName() const;

    base::WeakPtr<BubbleUmaLogger> GetWeakPtr();

    // Logs a metric value to UMA histograms. This method logs to:
    // - "Bubble.All.{histogram_name}" for the general bubble metric.
    // - "Bubble.{bubble_name}.{histogram_name}" for a specific bubble
    //   subclass, if `bubble_name` is set.
    template <typename Value>
    void LogMetric(void (*uma_func)(const std::string&, Value),
                   std::string_view histogram_name,
                   Value value) const;

   private:
    std::optional<raw_ptr<views::View>> bubble_view_;
    std::optional<raw_ptr<views::BubbleDialogDelegate>> delegate_;
    std::optional<base::raw_span<const char* const>>
        allowed_class_names_for_testing_;
    base::WeakPtrFactory<BubbleUmaLogger> weak_factory_{this};
  };

  // Override this to perform initialization after the Widget is created but
  // before it is shown.
  // TODO(pbos): Turn this into a (Once?)Callback and add set_init(cb).
  virtual void Init() {}

  BubbleUmaLogger& bubble_uma_logger() { return bubble_uma_logger_; }

  // Redeclarations of virtuals that BubbleDialogDelegate used to inherit from
  // WidgetObserver. These should not exist; do not add new overrides of them.
  // They exist to allow the WidgetObserver helper classes inside
  // BubbleDialogDelegate (AnchorWidgetObserver and BubbleWidgetObserver) to
  // forward specific events to BubbleDialogDelegate subclasses that were
  // overriding WidgetObserver methods from BubbleDialogDelegate. Whether they
  // are called for the anchor widget or the bubble widget and when is
  // deliberately unspecified.
  //
  // TODO(ellyjones): Get rid of these.
  virtual void OnWidgetDestroying(Widget* widget) {}
  virtual void OnWidgetActivationChanged(Widget* widget, bool active) {}
  virtual void OnWidgetDestroyed(Widget* widget) {}
  virtual void OnWidgetBoundsChanged(Widget* widget, const gfx::Rect& bounds) {}
  virtual void OnWidgetVisibilityChanged(Widget* widget, bool visible) {}

  // Called once when the bubble widget begins closing. Subclasses that override
  // this must call the base implementation.
  virtual void OnBubbleWidgetClosing();

 private:
  static Widget* CreateBubbleInternal(
      BubbleDialogDelegate* delegate,
      Widget::InitParams::Ownership ownership,
      base::OnceCallback<void(Widget::ClosedReason)> on_close =
          base::NullCallback());

  class AnchorViewObserver;
  class AnchorWidgetObserver;
  class BubbleWidgetObserver;

  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           VisibleWidgetShowsInkDropOnAttaching);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           AttachedWidgetShowsInkDropWhenVisible);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest, HighlightPriority);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           DelayedHighlightByElement);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           HighlightByElementInExplicitContext);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           AnchorChangeChangesHighlight);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           MultipleBubbleAnchorHighlightTestInOrder);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           MultipleBubbleAnchorHighlightTestOutOfOrder);

  friend class AnchorViewObserver;
  friend class AnchorWidgetObserver;
  friend class BubbleWidgetObserver;
  friend class TestBubbleUmaLogger;

  // Notify the BubbleDialogDelegate about changes in the anchor Widget. You do
  // not need to call these yourself.
  void OnAnchorWidgetDestroying();
  void OnAnchorWidgetBoundsChanged();

  // Notify the BubbleDialogDelegate about changes in the bubble Widget. You do
  // not need to call these yourself.
  void HandleBubbleWidgetClosing();
  void OnBubbleWidgetVisibilityChanged(bool visible);
  void OnBubbleWidgetActivationChanged(bool active);

  void OnDeactivate();
  void UpdateFrameColor();

  // Notify this bubble that it is now the primary anchored bubble. When a new
  // bubble becomes the primary anchor, the previous primary silently loses its
  // primary status. This method is only called when this bubble becomes primary
  // after losing it.
  void NotifyAnchoredBubbleIsPrimary();

  void UpdateHighlightedButton(bool highlight);

  void SetAnchoredDialogKey();
  void ClearAnchoredDialogKey();

  // Updates bubble placement when `anchor_tracked_element_` reports new bounds.
  void OnTrackedElementAnchorBoundsChanged(ui::TrackedElement* element);

  // Keeps `anchored_dialog_registration_` in sync: a bubble that is anchored to
  // a non-Views TrackedElement is inserted into that element's focus order
  // while it is visible and focus-traversable from its anchor. Called whenever
  // any of these might have changed.
  void UpdateAnchoredDialogRegistration();

  gfx::Rect GetDesiredBubbleBounds();

  // Can be called with nullptr.
  void SetResolvedHighlightedElement(ui::TrackedElement* element);

  BubbleBorder::Arrow arrow_ = BubbleBorder::NONE;
  ShadowConfiguration shadow_config_;
  BorderStyle border_style_;
  ui::ColorVariant background_color_ = ui::kColorBubbleBackground;
  raw_ptr<Widget> anchor_widget_ = nullptr;
  ui::SafeElementReference anchor_tracked_element_;
  // Subscription for bounds updates on `anchor_tracked_element_`.
  std::optional<ui::ElementTracker::Subscription>
      anchor_tracked_element_bounds_subscription_;
  // Set while this bubble is in the focus order of `anchor_tracked_element_`.
  std::unique_ptr<ui::AnchoredDialogRegistry::Registration>
      anchored_dialog_registration_;
  std::unique_ptr<AnchorViewObserver> anchor_view_observer_;
  std::unique_ptr<AnchorWidgetObserver> anchor_widget_observer_;
  std::unique_ptr<BubbleWidgetObserver> bubble_widget_observer_;
  bool bubble_widget_closing_handled_ = false;
  bool adjust_if_offscreen_ = true;
  bool adjust_if_offscreen_explicitly_set_ = false;
  bool focus_traversable_from_anchor_view_ = true;
  bool use_anchor_window_bounds_ = true;
  std::optional<ui::ElementTracker::Subscription>
      highlighted_element_shown_subscription_;
  ui::SafeElementReference highlighted_element_tracker_;
  ui::ImageModel main_image_;
  std::u16string subtitle_;
  bool subtitle_allow_character_break_ = false;
  ui::LayerType layer_type_ = ui::LayerType::LAYER_TEXTURED;

  // Whether the bubble should automatically resize to match its contents'
  // preferred size.
  bool autosize_ = false;

  // A flag controlling bubble closure on deactivation.
  bool close_on_deactivate_ = true;
  std::unique_ptr<CloseOnDeactivatePin::Pins> close_on_deactivate_pins_;

  // Whether the anchor (or the `highlighted_element_tracker_`, when
  // provided) should be highlighted when this bubble is shown.
  bool highlight_button_when_shown_ = true;

  mutable std::optional<gfx::Rect> anchor_rect_;

  bool accept_events_ = true;
  bool accept_drag_drop_ = true;
  gfx::NativeView parent_window_ = gfx::NativeView();

  // By default, all BubbleDialogDelegates have parent windows.
  bool has_parent_ = true;

#if BUILDFLAG(IS_MAC)
  // Special handler for close_on_deactivate() on Mac. Window (de)activation is
  // suppressed by the WindowServer when clicking rapidly, so the bubble must
  // monitor clicks as well for the desired behavior.
  std::unique_ptr<ui::BubbleCloser> mac_bubble_closer_;
#endif

  // Used to ensure the button remains highlighted while this dialog is open.
  std::optional<Button::ScopedAnchorHighlight> button_anchor_highlight_;
  // Same if going via TrackedElement.
  std::unique_ptr<ui::ElementHighlighter::Highlight> element_anchor_highlight_;

  // The helper class that logs common bubble metrics.
  BubbleUmaLogger bubble_uma_logger_;

  std::optional<base::TimeTicks> bubble_created_time_;

  // Timestamp when the bubble turns visible.
  std::optional<base::TimeTicks> bubble_shown_time_;

  // Cumulated time of bubble being visible.
  base::TimeDelta bubble_shown_duration_;

  GetAvailableScreenBoundsCallback available_screen_bounds_callback_;
};

// BubbleDialogDelegateView is a BubbleDialogDelegate that is also a View.
//
// DEPRECATED: Using this class makes it more challenging to reason about object
// ownership/lifetimes and promotes writing "fat" views that also contain
// business logic. Instead, use DialogModel if possible; otherwise, use separate
// subclasses of BubbleDialogDelegate and View to handle those interfaces'
// respective concerns.
//
// TODO(pbos): Migrate existing uses of BubbleDialogDelegateView to directly
// inherit or use BubbleDialogDelegate.
class VIEWS_EXPORT BubbleDialogDelegateView : public View,
                                              public BubbleDialogDelegate {
  METADATA_HEADER(BubbleDialogDelegateView, View)

 public:
  // Not named `PassKey` as `View::PassKey` already exists in this hierarchy.
  using BddvPassKey = base::PassKey<BubbleDialogDelegateView>;

  template <typename T>
  static bool IsBubbleDialogDelegateView(const BubbleDialogDelegateView* view) {
    return ui::metadata::IsClass<T, BubbleDialogDelegateView>(view);
  }

  // Create and initialize the bubble Widget(s) with proper bounds.
  // Like BubbleDialogDelegate::CreateBubbleDeprecated, the default ownership
  // for now is NATIVE_WIDGET_OWNS_WIDGET. If any other ownership mode is used,
  // the returned Widget's lifetime must be managed by the caller. This is
  // usually done by wrapping the pointer as a unique_ptr using
  // base::WrapUnique().
  template <typename T>
  static Widget* CreateBubble(
      std::unique_ptr<T> delegate,
      Widget::InitParams::Ownership ownership =
          Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET) {
    CHECK(IsBubbleDialogDelegateView<T>(delegate.get()));
    return BubbleDialogDelegate::CreateBubbleDeprecated(std::move(delegate),
                                                        ownership);
  }
  static Widget* CreateBubble(
      BubbleDialogDelegateView* bubble_delegate,
      Widget::InitParams::Ownership ownership =
          Widget::InitParams::NATIVE_WIDGET_OWNS_WIDGET);

  // For use with std::make_unique<>(). Callers still must be in the friend list
  // below, just as with the private constructor.
  explicit BubbleDialogDelegateView(BddvPassKey, View* anchor_view = nullptr)
      : BubbleDialogDelegateView(BubbleAnchor(anchor_view)) {}
  // DEPRECATED: Use the constructor above with SetArrow(), set_shadow_config()
  // and SetAutosize() instead.
  BubbleDialogDelegateView(
      BddvPassKey,
      View* anchor_view,
      BubbleBorder::Arrow arrow,
      BubbleBorder::Shadow shadow = BubbleBorder::DIALOG_SHADOW,
      bool autosize = false)
      : BubbleDialogDelegateView(BubbleAnchor(anchor_view),
                                 arrow,
                                 shadow,
                                 autosize) {}

  BubbleDialogDelegateView(const BubbleDialogDelegateView&) = delete;
  BubbleDialogDelegateView& operator=(const BubbleDialogDelegateView&) = delete;
  ~BubbleDialogDelegateView() override;

  // BubbleDialogDelegate:
  View* GetContentsView() override;
  const View* AsView(AsViewPassKey) const override;

  // View:
  Widget* GetWidget() override;
  const Widget* GetWidget() const override;

 protected:
  // Disallow overrides of GetMinimumSize and GetMaximumSize(). These would only
  // be called by the FrameView, but the BubbleFrameView ignores these. Bubbles
  // are not user-sizable and always size to their preferred size (plus any
  // border / frame).
  // View:
  gfx::Size GetMinimumSize() const final;
  gfx::Size GetMaximumSize() const final;

 private:
  // DO NOT ADD TO THIS LIST!
  // These existing cases are "grandfathered in", but there shouldn't be more.
  // See comments atop class.
  friend class ::AppDialogView;
  friend class ::BruschettaUninstallerView;
  friend class ::ChromeLabsBubbleView;
  friend class ::ContentSettingBubbleContents;
  friend class ::CriticalNotificationBubbleView;
  friend class ::CrostiniForceCloseView;
  friend class ::CrostiniRecoveryView;
  friend class ::CrostiniUninstallerView;
  friend class ::CrostiniUpdateFilesystemView;
  friend class ::DiceWebSigninInterceptionBubbleView;
  friend class ::ExtensionInstallDialogView;
  friend class ::ExtensionPopup;
  friend class ::ExtensionsMenuView;
  friend class ::FlyingIndicator;
  friend class ::GlobalErrorBubbleView;
  friend class ::HomePageUndoBubble;
  friend class ::IOSPromoBubbleView;
  friend class ::MediaDialogView;
  friend class ::HatsNextWebDialog;
  friend class ::IncognitoClearBrowsingDataDialog;
  friend class ::LocationBarBubbleDelegateView;
  friend class ::NetworkProfileBubbleView;
  friend class ::PageInfoBubbleViewBase;
  friend class ::PermissionPromptBaseView;
  friend class ::ProfileMenuViewBase;
  friend class ::RemoveSuggestionBubbleDialogDelegateView;
  friend class ::StoragePressureBubbleView;
  friend class ::TabGroupEditorBubbleView;
  friend class ::TabHoverCardBubbleView;
  friend class ::TestBubbleView;
  friend class ::ToolbarActionHoverCardBubbleView;
  friend class ::ScreenshotSurfaceTestDialog;
  friend class ::WebBubbleView;
  friend class ::WebUIBubbleDialogView;
  FRIEND_TEST_ALL_PREFIXES(::InProcessBrowserTest,
                           RunsScheduledLayoutOnAnchoredBubbles);
  friend class ::arc::ArcSplashScreenDialogView;
  friend class ::arc::BaseDialogDelegateView;
  friend class ::arc::ResizeConfirmationDialogView;
  friend class ::arc::input_overlay::DeleteEditShortcut;
  friend class ::arc::input_overlay::RichNudge;
  friend class ::ash::AnchoredNudge;
  friend class ::ash::ContextualNudge;
  friend class ::ash::DictationBubbleView;
  friend class ::ash::FaceGazeBubbleView;
  friend class ::ash::GameDashboardMainMenuView;
  friend class ::ash::HelpBubbleViewAsh;
  friend class ::ash::ImeModeIndicatorView;
  friend class ::ash::KioskAppInstructionBubble;
  friend class ::ash::MouseKeysBubbleView;
  friend class ::ash::NetworkInfoBubble;
  friend class ::ash::NetworkStateListInfoBubble;
  friend class ::ash::PaletteWelcomeBubbleView;
  friend class ::ash::QuickInsertCapsLockStateView;
  friend class ::ash::QuickInsertPreviewBubbleView;
  friend class ::ash::ShelfBubble;
  friend class ::ash::TestBubbleDialogDelegateView;
  friend class ::ash::TestBubbleDialogDelegate;
  friend class ::ash::TrayBubbleView;
  FRIEND_TEST_ALL_PREFIXES(::ash::OverviewSessionTest,
                           DoNotHideBubbleTransient);
  FRIEND_TEST_ALL_PREFIXES(::ash::SnapGroupOverviewTest,
                           BubbleTransientIsVisibleInOverview);
  FRIEND_TEST_ALL_PREFIXES(
      ::ash::SnapGroupDesksTest,
      NoCrashWhenDraggingOverviewGroupItemWithBubbleToAnotherDesk);
  FRIEND_TEST_ALL_PREFIXES(
      ::ash::SnapGroupTest,
      NoCrashWhenReSnappingSecondaryToPrimaryWithTransient);
  friend class ::ash::sharesheet::SharesheetBubbleView;
  friend class ::autofill::CardUnmaskAuthenticationSelectionDialogView;
  friend class ::autofill::CardUnmaskPromptViews;
  friend class ::captions::CaptionBubble;
  friend class ::chromeos::MultitaskMenu;
  friend class ::lens::LensPreselectionBubble;
  friend class ::lens::LensRegionSearchInstructionsView;
  friend class ::media_router::CastDialogView;
  friend class ::toasts::ToastView;
  friend class ::ui::ime::AnnouncementView;
  friend class ::ui::ime::CandidateWindowView;
  friend class ::ui::ime::GrammarSuggestionWindow;
  friend class ::ui::ime::InfolistWindow;
  friend class ::ui::ime::SuggestionWindowView;
  friend class ::ui::ime::UndoWindow;
  friend class ::user_education::HelpBubbleView;
  friend class ::user_education::test::TestCustomHelpBubbleView;
  friend class AnchorTestBubbleDialogDelegateView;
  friend class FocusManagerTestBubbleDialogDelegateView;
  friend class FrameViewTestBubbleDialogDelegateView;
  friend class InfoBubble;
  friend class InteractionSequenceViewsTest;
  friend class TestBubbleDialogDelegateView;
  friend class TestBubbleView;
  friend class TouchSelectionMenuViews;
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewInteractiveTest,
                           BubbleAndParentNotActiveSimultaneously);
  FRIEND_TEST_ALL_PREFIXES(BubbleDialogDelegateViewTest,
                           ClientViewIsPaintedToLayer);
  FRIEND_TEST_ALL_PREFIXES(WidgetFocusObserverTest, Bubble);
  friend class examples::DialogExampleDelegate<BubbleDialogDelegateView>;
  friend class examples::ExampleBubble;
  friend class examples::LoginBubbleDialogView;
  friend class test::SimpleBubbleView;
  friend class test::TestBubbleView;
  friend class test::WidgetTestBubbleDialogDelegateView;
  FRIEND_TEST_ALL_PREFIXES(test::DesktopWidgetTestInteractive,
                           FocusChangesOnBubble);
  FRIEND_TEST_ALL_PREFIXES(test::InteractionTestUtilViewsTest, ActivateSurface);
  FRIEND_TEST_ALL_PREFIXES(test::InteractionTestUtilViewsTest, Confirm);

  // Creates a bubble anchored to `anchor` with a TOP_LEFT arrow. Use
  // SetArrow(), set_shadow_config() and SetAutosize() to configure the bubble
  // before its widget is created.
  explicit BubbleDialogDelegateView(BubbleAnchor anchor = {});
  explicit BubbleDialogDelegateView(views::View* anchor_view)
      : BubbleDialogDelegateView(BubbleAnchor(anchor_view)) {}

  // DEPRECATED: Use the constructors above with SetArrow(),
  // set_shadow_config() and SetAutosize() instead. Existing callers will be
  // migrated and these constructors removed.
  BubbleDialogDelegateView(
      BubbleAnchor anchor,
      BubbleBorder::Arrow arrow,
      BubbleBorder::Shadow shadow = BubbleBorder::DIALOG_SHADOW,
      bool autosize = false);
  BubbleDialogDelegateView(
      views::View* anchor_view,
      BubbleBorder::Arrow arrow,
      BubbleBorder::Shadow shadow = BubbleBorder::DIALOG_SHADOW,
      bool autosize = false)
      : BubbleDialogDelegateView(BubbleAnchor(anchor_view),
                                 arrow,
                                 shadow,
                                 autosize) {}

  static BddvPassKey CreatePassKey() { return BddvPassKey(); }
};

BEGIN_VIEW_BUILDER(VIEWS_EXPORT, BubbleDialogDelegateView, View)
VIEW_BUILDER_PROPERTY(ax::mojom::Role, AccessibleWindowRole)
VIEW_BUILDER_PROPERTY(std::u16string, AccessibleTitle)
VIEW_BUILDER_PROPERTY(bool, CanMaximize)
VIEW_BUILDER_PROPERTY(bool, CanMinimize)
VIEW_BUILDER_PROPERTY(bool, CanResize)
VIEW_BUILDER_VIEW_TYPE_PROPERTY(views::View, ExtraView)
VIEW_BUILDER_VIEW_TYPE_PROPERTY(views::View, FootnoteView)
VIEW_BUILDER_PROPERTY(bool, FocusTraversesOut)
VIEW_BUILDER_PROPERTY(bool, EnableArrowKeyTraversal)
VIEW_BUILDER_PROPERTY(ui::ImageModel, Icon)
VIEW_BUILDER_PROPERTY(ui::ImageModel, AppIcon)
VIEW_BUILDER_PROPERTY(ui::ImageModel, MainImage)
VIEW_BUILDER_PROPERTY(ui::mojom::ModalType, ModalType)
VIEW_BUILDER_PROPERTY(WidgetDelegate::OwnedByWidgetPassKey, OwnedByWidget)
VIEW_BUILDER_PROPERTY(bool, ShowCloseButton)
VIEW_BUILDER_PROPERTY(bool, ShowIcon)
VIEW_BUILDER_PROPERTY(bool, ShowTitle)
VIEW_BUILDER_OVERLOAD_METHOD_CLASS(WidgetDelegate,
                                   SetTitle,
                                   const std::u16string&)
VIEW_BUILDER_OVERLOAD_METHOD_CLASS(WidgetDelegate, SetTitle, int)
VIEW_BUILDER_PROPERTY(int, Buttons)
VIEW_BUILDER_PROPERTY(int, DefaultButton)
VIEW_BUILDER_METHOD(SetButtonLabel, ui::mojom::DialogButton, std::u16string)
VIEW_BUILDER_METHOD(SetButtonEnabled, ui::mojom::DialogButton, bool)
VIEW_BUILDER_METHOD(set_margins, gfx::Insets)
VIEW_BUILDER_METHOD(set_frame_margins,
                    const DialogDelegate::FrameMarginsParams&)
VIEW_BUILDER_METHOD(set_use_round_corners, bool)
VIEW_BUILDER_METHOD(set_corner_radius, int)
VIEW_BUILDER_METHOD(set_draggable, bool)
VIEW_BUILDER_METHOD(set_fixed_width, int)
VIEW_BUILDER_METHOD(set_highlight_button_when_shown, bool)
VIEW_BUILDER_PROPERTY(base::OnceClosure, AcceptCallback)
VIEW_BUILDER_PROPERTY(base::OnceClosure, CancelCallback)
VIEW_BUILDER_PROPERTY(base::OnceClosure, CloseCallback)
VIEW_BUILDER_PROPERTY(const gfx::Insets&, ButtonRowInsets)
END_VIEW_BUILDER

}  // namespace views

DEFINE_VIEW_BUILDER(VIEWS_EXPORT, BubbleDialogDelegateView)

#endif  // UI_VIEWS_BUBBLE_BUBBLE_DIALOG_DELEGATE_VIEW_H_
