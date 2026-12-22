// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_PERMISSIONS_EMBEDDED_PERMISSION_PROMPT_CONTENT_SCRIM_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_PERMISSIONS_EMBEDDED_PERMISSION_PROMPT_CONTENT_SCRIM_VIEW_H_

#include <memory>
#include <optional>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/ui/views/permissions/embedded_permission_prompt_view_delegate.h"
#include "components/permissions/embedded_permission_prompt_flow_model.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/events/event.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/view.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_observer.h"

namespace tabs {
class ScopedTabModalUI;
}  // namespace tabs

// The view class, which is owned by the `EmbeddedPermissionPrompt`, applies a
// scrim to the contents view on the root window while the permission prompt is
// presenting. This view will always float above and cover entirely the root
// window's content view, the intention is to obscure the content UI and prevent
// web-content interaction while the user is interacting with the permission
// prompt.

// The `EmbeddedPermissionPrompt` is responsible for managing the lifetime of
// the scrim view and the in-progress `EmbeddedPermissionPromptBaseView`. When
// the prompt view is destroyed, the scrim is automatically removed. Clicking on
// this scrim view will destroy both the scrim view and the in-progress
// `EmbeddedPermissionPromptBaseView`.

// The scrim changes size with respect to the window (`views::WidgetObserver`)
// and any side panel or popup it is in (`WebContentsObserver`).
class EmbeddedPermissionPromptContentScrimView
    : public views::View,
      public views::WidgetObserver,
      public content::WebContentsObserver {
  METADATA_HEADER(EmbeddedPermissionPromptContentScrimView, views::View)

 public:
  DECLARE_CLASS_ELEMENT_IDENTIFIER_VALUE(kContentScrimViewId);

  class Delegate {
   public:
    virtual void DismissScrim() = 0;
    virtual base::WeakPtr<permissions::PermissionPrompt::Delegate>
    GetPermissionPromptDelegate() const = 0;
  };

  EmbeddedPermissionPromptContentScrimView(base::WeakPtr<Delegate> delegate,
                                           content::WebContents& web_contents,
                                           bool should_dismiss_on_click);

  ~EmbeddedPermissionPromptContentScrimView() override;

  EmbeddedPermissionPromptContentScrimView(
      const EmbeddedPermissionPromptContentScrimView&) = delete;
  EmbeddedPermissionPromptContentScrimView& operator=(
      const EmbeddedPermissionPromptContentScrimView&) = delete;

  // Create and returns the widget that contains this scrim view.
  static std::unique_ptr<views::Widget> CreateScrimWidget(
      base::WeakPtr<Delegate> delegate,
      SkColor color,
      bool should_dismiss_on_click);

  // Views::View
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;

  // content::WebContentsObserver
  void FrameSizeChanged(content::RenderFrameHost* render_frame_host,
                        const gfx::Size& frame_size) override;

  // views::WidgetObserver
  void OnWidgetDestroyed(views::Widget* widget) override;
  void OnWidgetBoundsChanged(views::Widget* widget,
                             const gfx::Rect& new_bounds) override;

 private:
  base::ScopedObservation<views::Widget, views::WidgetObserver>
      widget_observation_{this};
  base::WeakPtr<Delegate> delegate_;
  bool should_dismiss_on_click_;

  static constexpr int kOmniboxEverywherePadding = 24;
  static constexpr int kOmniboxEverywhereDynamicSizingHorizontalPadding = 32;
  static constexpr float kOmniboxEverywhereCornerRadius = 16.0f;

  static gfx::Rect GetScrimBounds(content::WebContents& web_contents);
  static bool IsOmniboxEverywhere(content::WebContents& web_contents);
  friend class EmbeddedPermissionPromptLoomniboxInteractiveTest;
  FRIEND_TEST_ALL_PREFIXES(EmbeddedPermissionPromptLoomniboxInteractiveTest,
                           ScrimRoundedCornersLoomnibox);
  FRIEND_TEST_ALL_PREFIXES(EmbeddedPermissionPromptLoomniboxInteractiveTest,
                           ScrimBoundsLoomnibox);
  FRIEND_TEST_ALL_PREFIXES(
      EmbeddedPermissionPromptLoomniboxDynamicSizingDisabledInteractiveTest,
      ScrimBoundsLoomnibox);
  FRIEND_TEST_ALL_PREFIXES(EmbeddedPermissionPromptInteractiveTest,
                           ScrimRoundedCornersNonLoomnibox);
  FRIEND_TEST_ALL_PREFIXES(EmbeddedPermissionPromptInteractiveTest,
                           ScrimBoundsNonLoomnibox);
  FRIEND_TEST_ALL_PREFIXES(EmbeddedPermissionPromptInteractiveTest,
                           ScrimBoundsOmniboxPopupWithWebUIShadow);
};

// The concrete implementation of `permissions::PromptContentScrim` that creates
// and owns the content scrim widget, modal UI state, and input event
// blocking across multiple prompts during an embedded permission prompt flow.
class EmbeddedPermissionPromptContentScrim
    : public permissions::EmbeddedPermissionPromptFlowModel::PromptContentScrim,
      public EmbeddedPermissionPromptContentScrimView::Delegate {
 public:
  EmbeddedPermissionPromptContentScrim(
      content::WebContents& web_contents,
      permissions::EmbeddedPermissionPromptFlowModel* flow_model);
  ~EmbeddedPermissionPromptContentScrim() override;
  EmbeddedPermissionPromptContentScrim(
      const EmbeddedPermissionPromptContentScrim&) = delete;
  EmbeddedPermissionPromptContentScrim& operator=(
      const EmbeddedPermissionPromptContentScrim&) = delete;

  // EmbeddedPermissionPromptContentScrimView::Delegate:
  void DismissScrim() override;
  base::WeakPtr<permissions::PermissionPrompt::Delegate>
  GetPermissionPromptDelegate() const override;

  views::Widget* GetWidget() { return content_scrim_widget_.get(); }

 private:
  void FocusThenClose();

  raw_ptr<content::WebContents> web_contents_ = nullptr;
  raw_ptr<permissions::EmbeddedPermissionPromptFlowModel> flow_model_ = nullptr;
  std::unique_ptr<views::Widget> content_scrim_widget_;
  views::ViewTracker previously_focused_view_tracker_;
  std::unique_ptr<tabs::ScopedTabModalUI> scoped_tab_modal_ui_;
  std::optional<content::WebContents::ScopedIgnoreInputEvents>
      scoped_ignore_input_events_;

  base::WeakPtrFactory<EmbeddedPermissionPromptContentScrim> weak_factory_{
      this};
};

#endif  // CHROME_BROWSER_UI_VIEWS_PERMISSIONS_EMBEDDED_PERMISSION_PROMPT_CONTENT_SCRIM_VIEW_H_
