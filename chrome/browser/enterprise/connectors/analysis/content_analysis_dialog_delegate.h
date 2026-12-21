// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_H_

#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_base.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_views.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/enterprise/connectors/core/content_analysis_delegate_base.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"

namespace views {
class BoundsAnimator;
class BoxLayoutView;
class Label;
class Link;
class ScrollView;
class StyledLabel;
class TableLayoutView;
class Textarea;
}  // namespace views

namespace web_modal {
class WebContentsModalDialogHost;
}  // namespace web_modal

namespace enterprise_connectors {

// Views implementation of `ContentAnalysisDialogDelegateBase`, used to show a
// user the state of content analysis triggered by one of their action.
class ContentAnalysisDialogDelegate : public ContentAnalysisDialogDelegateBase,
                                      public views::DialogDelegate,
                                      public views::TextfieldController,
                                      public ContentAnalysisBaseView::Delegate {
 public:
  ContentAnalysisDialogDelegate(
      ContentAnalysisDelegateBase* delegate,
      content::WebContents::Getter web_contents_getter,
      bool is_cloud,
      DeepScanAccessPoint access_point,
      int files_count,
      FinalContentAnalysisResult final_result);
  ~ContentAnalysisDialogDelegate() override;

  // ContentAnalysisDialogDelegateBase:
  bool CanShowDialog() override;
  void ShowDialog(CloseCallback on_closed) override;
  bool IsDialogShowing() const override;
  void UpdateDialogAppearance() override;
  void Shutdown() override;
  void CancelDialogForTesting() override;
  void AcceptDialogForTesting() override;
  void SetJustificationForTesting(const std::u16string& text) override;
  std::optional<std::u16string> GetJustification() override;

  // views::DialogDelegate:
  std::u16string GetWindowTitle() const override;
  bool ShouldShowCloseButton() const override;
  ui::mojom::ModalType GetModalType() const override;
  views::View* GetContentsView() override;

  // ContentAnalysisBaseView::Delegate:
  int GetTopImageId() const override;
  ui::ColorId GetSideImageLogoColor() const override;
  ui::ColorId GetSideImageBackgroundColor() const override;
  bool is_result() const override;

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override;

  // Accessors used to validate the views in tests.
  views::ImageView* GetTopImageForTesting() const;
  views::Throbber* GetSideIconSpinnerForTesting() const;
  views::StyledLabel* GetMessageForTesting() const;
  views::ScrollView* GetMessageScrollViewForTesting() const;
  views::Link* GetLearnMoreLinkForTesting() const;
  views::Label* GetBypassJustificationLabelForTesting() const;
  views::Textarea* GetBypassJustificationTextareaForTesting() const;
  views::Label* GetJustificationTextLengthForTesting() const;

 private:
  // Helper function to set the buttons depending on the values of
  // `dialog_state()` and `delegate_base()`.
  void SetupButtons();

  // Updates the views in the dialog to put them in the correct state for
  // `dialog_state()`. This doesn't trigger the same events/resizes as
  // UpdateDialog(), and doesn't require the presence of a widget. This is safe
  // to use in the first GetContentsView() call, before the dialog is shown.
  void UpdateViews();

  // Translates the Views close reason and forwards it to `on_closed`.
  void OnWidgetClosed(CloseCallback on_closed,
                      views::Widget::ClosedReason reason);

  // Grows the already shown dialog by `height_to_add`, with an animation, to
  // fit a longer message. Only used with `kEnterpriseCustomMessageImprovements`
  // disabled; with it enabled, `FitDialogToWindow()` resizes the dialog.
  void Resize(int height_to_add);

  // Helper methods to get the admin message shown in dialog.
  void AddLinksToDialogMessage();
  void UpdateDialogMessage(std::u16string new_message);

  // Returns the width of the message column at the dialog's current width.
  int GetMessageWidth() const;

  // Returns whether `message_` is in `message_scroll_view_` and is taller than
  // its max height at the current width.
  bool MessageOverflows() const;

  // Switches the dialog to the large width if `message_` overflows at the
  // current width and `max_dialog_width` fits it, so more of a long message is
  // visible. Returns whether the width changed. The dialog never goes back to
  // the normal width.
  bool UseLargeWidthIfMessageOverflows(int max_dialog_width);

  // Returns the host the dialog is shown in, if any.
  web_modal::WebContentsModalDialogHost* GetDialogHost() const;

  // Fits the dialog to the browser window: lowers `message_scroll_view_`'s max
  // height by however much the dialog is taller than the window allows (keeping
  // a few lines of the message visible), widens to the large width if
  // `is_result()` and the message overflows (when the window is wide enough),
  // and updates scroll view focusability. If `update_position` is true, also
  // resizes and repositions the widget. Called from `ShowDialog()` before the
  // widget is shown and from `UpdateDialogAppearance()` after each verdict
  // update. Does nothing without a widget or `message_scroll_view_` (feature
  // disabled).
  // TODO(b/593191981): Also handle browser window resizes — consider making the
  // view hierarchy itself shrinkable (e.g., flexing `contents_layout_` and the
  // `message_scroll_view_` row down to a minimum height instead of fixed-size
  // TableLayout rows) so
  // `constrained_window::UpdateWebContentsModalDialogPosition()` handles
  // resizes automatically, rather than adding a `ModalDialogHostObserver`.
  void FitDialogToWindow(bool update_position = true);

  // Makes `message_scroll_view_`, if there is one, focusable and named after
  // the message when the message overflows, and unfocusable otherwise.
  void UpdateMessageScrollViewFocus();

  // Helper methods to add views to `contents_view_` and `contents_layout_` that
  // are not used for every state of the dialog.
  void AddLearnMoreLinkToDialog();
  void AddJustificationTextLabelToDialog();
  void AddJustificationTextAreaToDialog();
  void AddJustificationTextLengthToDialog();

  void LearnMoreLinkClickedCallback(const ui::Event& event);

  // Returns a newly created side icon. The created views are set to
  // `side_icon_image_` and `side_icon_spinner_`.
  std::unique_ptr<views::View> CreateSideIcon();

  // Views above the buttons. `contents_view_` owns every other view.
  raw_ptr<views::BoxLayoutView> contents_view_ = nullptr;
  raw_ptr<ContentAnalysisTopImageView> image_ = nullptr;
  raw_ptr<ContentAnalysisSideIconImageView> side_icon_image_ = nullptr;
  raw_ptr<ContentAnalysisSideIconSpinnerView> side_icon_spinner_ = nullptr;
  raw_ptr<views::StyledLabel> message_ = nullptr;

  // Scroll view that contains `message_`, so a long message scrolls instead of
  // pushing the dialog buttons off screen. Only created when
  // `kEnterpriseCustomMessageImprovements` is enabled, nullptr otherwise.
  raw_ptr<views::ScrollView> message_scroll_view_ = nullptr;

  // The following views are also owned by `contents_view_`, but remain nullptr
  // if they aren't required to be initialized.
  raw_ptr<views::Link> learn_more_link_ = nullptr;
  raw_ptr<views::Label> justification_text_label_ = nullptr;
  raw_ptr<views::Textarea> bypass_justification_ = nullptr;
  raw_ptr<views::Label> bypass_justification_text_length_ = nullptr;

  // Table layout owned by `contents_view_`.
  raw_ptr<views::TableLayoutView> contents_layout_ = nullptr;

  // Used to animate dialog height changes.
  std::unique_ptr<views::BoundsAnimator> bounds_animator_;

  // The widget hosting this dialog. Created by `ShowDialog()` and owned by
  // this class (CLIENT_OWNS_WIDGET).
  std::unique_ptr<views::Widget> widget_;

  base::WeakPtrFactory<ContentAnalysisDialogDelegate> weak_ptr_factory_{this};
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_ANALYSIS_DIALOG_DELEGATE_H_
