// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/data_sharing/data_sharing_bubble_controller.h"

#include <memory>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/data_sharing/data_sharing_utils.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/tab_strip_region_view.h"
#include "chrome/browser/ui/views/web_dialogs/chrome_webui_dialog.h"
#include "chrome/grit/generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/tab_groups/tab_group_id.h"
#include "net/base/url_util.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/scoped_widget.h"
#include "ui/views/widget/widget.h"

namespace {

// Opens a link from the hosted WebUI in a new window, for better visibility
// because the dialog lays on top of the current window.
content::WebContents* OpenLinkInNewWindow(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture) {
  NavigateParams params(/*a_browser=*/nullptr, std::move(new_contents));
  params.initiating_profile =
      Profile::FromBrowserContext(source->GetBrowserContext());
  params.disposition = ui::mojom::WindowOpenDisposition::kNewWindow;
  Navigate(&params);
  return params.navigated_or_inserted_contents;
}

class DataSharingBubbleDialogView : public WebUIBubbleDialogView {
  METADATA_HEADER(DataSharingBubbleDialogView, WebUIBubbleDialogView)
 public:
  DataSharingBubbleDialogView(
      views::BubbleAnchor anchor,
      std::unique_ptr<WebUIContentsWrapper> contents_wrapper)
      : WebUIBubbleDialogView(anchor,
                              contents_wrapper->GetWeakPtr(),
                              std::nullopt,
                              views::BubbleBorder::Arrow::TOP_LEFT),
        contents_wrapper_(std::move(contents_wrapper)) {}

  // WebUIContentsWrapper::Host override. Handle opening WebUI href links into
  // browser.
  content::WebContents* AddNewContents(
      content::WebContents* source,
      std::unique_ptr<content::WebContents> new_contents,
      const GURL& target_url,
      ui::mojom::WindowOpenDisposition disposition,
      const blink::mojom::WindowFeatures& window_features,
      bool user_gesture,
      bool* was_blocked) override;

 private:
  std::unique_ptr<WebUIContentsWrapper> contents_wrapper_;
};

content::WebContents* DataSharingBubbleDialogView::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  return OpenLinkInNewWindow(source, std::move(new_contents), target_url,
                             disposition, window_features, user_gesture);
}

BEGIN_METADATA(DataSharingBubbleDialogView)
END_METADATA

views::BubbleAnchor GetAnchorForShare(BrowserWindowInterface* browser,
                                      const BrowserView* browser_view,
                                      tab_groups::LocalTabGroupID group_id) {
  if (browser_view) {
    if (!browser_view->tab_strip_view()) {
      return views::BubbleAnchor();
    }
    views::View* const group_header =
        browser_view->tab_strip_view()->GetTabGroupAnchorView(group_id);
    return group_header ? views::BubbleAnchor(group_header)
                        : views::BubbleAnchor();
  }

  if (BrowserElements* const elements = BrowserElements::From(browser)) {
    for (const ui::ElementIdentifier id :
         {kTabGroupHeaderElementId, kLocationBarElementId}) {
      if (ui::TrackedElement* const element = elements->GetElement(id)) {
        return views::BubbleAnchor(element);
      }
    }
  }
  return views::BubbleAnchor();
}

}  // namespace

DEFINE_USER_DATA(DataSharingBubbleController);

DataSharingBubbleController::~DataSharingBubbleController() {
  if (data_sharing_ui_) {
    data_sharing_ui_->SetDelegate(nullptr);
  }
}

void DataSharingBubbleController::Show(data_sharing::RequestInfo request_info) {
  // Guard on the widget rather than the bubble view: the modal flows no longer
  // create a view, and only one dialog may be open at a time.
  if (bubble_widget_) {
    return;
  }

  auto url = data_sharing::GenerateWebUIUrl(request_info, GetProfile());
  if (!url) {
    CancelPendingCallbacks();
    on_error_callback_.Reset();
    return;
  }

  std::string flow_value;
  CHECK(net::GetValueForKeyInQuery(url.value(), data_sharing::kQueryParamFlow,
                                   &flow_value));

  const BrowserView* const browser_view =
      BrowserView::GetBrowserViewForBrowser(&browser_.get());

  views::BubbleAnchor anchor_for_share;
  gfx::NativeWindow parent_window = gfx::NativeWindow();
  if (flow_value == data_sharing::kFlowShare) {
    anchor_for_share =
        GetAnchorForShare(&browser_.get(), browser_view,
                          std::get<tab_groups::TabGroupId>(request_info.id));
    if (!anchor_for_share) {
      // The share bubble has nothing to anchor from; cancel pending callbacks
      // and return early.
      CancelPendingCallbacks();
      on_error_callback_.Reset();
      return;
    }
  } else {
    parent_window =
        browser_view
            ? browser_view->GetNativeWindow()
            : (browser_->GetWindow() ? browser_->GetWindow()->GetNativeWindow()
                                     : gfx::NativeWindow());
    if (!parent_window) {
      CancelPendingCallbacks();
      on_error_callback_.Reset();
      return;
    }
  }

  auto contents_wrapper =
      std::make_unique<WebUIContentsWrapperT<DataSharingUI>>(
          url.value(), GetProfile(), IDS_DATA_SHARING_BUBBLE_DIALOG_TITLE,
          /*esc_closes_ui=*/true,
          /*supports_draggable_regions=*/false);
  data_sharing_ui_ = contents_wrapper->GetWebUIController();
  data_sharing_ui_->SetDelegate(this);

  views::ScopedWidget::OnCloseCallback on_close = base::BindOnce(
      &DataSharingBubbleController::OnWidgetClosing, base::Unretained(this));

  views::ScopedWidget widget;
  if (flow_value == data_sharing::kFlowShare) {
    // The share flow is anchored to the tab group header, so it stays a bubble.
    auto bubble_view = std::make_unique<DataSharingBubbleDialogView>(
        anchor_for_share, std::move(contents_wrapper));
    bubble_view->SetProperty(views::kElementIdentifierKey,
                             kDataSharingBubbleElementId);
    bubble_view->SetOwnershipOfNewWidget(
        views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    bubble_view_ = bubble_view->GetWeakPtr();
    widget = views::BubbleDialogDelegate::CreateScopedBubble(
        std::move(bubble_view), std::move(on_close));
  } else {
    // Every other flow is an unanchored browser-modal, which is what
    // ChromeWebUIDialog provides. Sizing stays content-driven:
    // DataSharingUIConfig::ShouldAutoResizeHost() is already true.
    webui_dialog::WebDialogSpec spec;
    spec.modal_type = ui::mojom::ModalType::kWindow;
    spec.dialog_element_identifier = kDataSharingBubbleElementId;
    spec.add_new_contents_callback = base::BindRepeating(&OpenLinkInNewWindow);
    widget = webui_dialog::ChromeWebUIDialog::Show(
        parent_window, std::move(contents_wrapper), spec, std::move(on_close));
  }

  CHECK(widget);
  bubble_widget_ = std::move(widget);
}

void DataSharingBubbleController::Close() {
  if (!bubble_widget_) {
    return;
  }

  CancelPendingCallbacks();

  bubble_view_ = nullptr;

  if (data_sharing_ui_) {
    data_sharing_ui_->SetDelegate(nullptr);
    data_sharing_ui_ = nullptr;
  }

  bubble_widget_.Close(views::Widget::ClosedReason::kUnspecified,
                       /*call_callback=*/false);
}

void DataSharingBubbleController::SetOnCloseCallback(OnCloseCallback callback) {
  on_close_callback_ = std::move(callback);
}

void DataSharingBubbleController::SetShowErrorDialogCallback(
    base::OnceCallback<void()> callback) {
  on_error_callback_ = std::move(callback);
}

void DataSharingBubbleController::SetOnShareLinkRequestedCallback(
    collaboration::CollaborationControllerDelegate::ResultWithGroupTokenCallback
        callback) {
  on_share_link_requested_callback_ = std::move(callback);
}

void DataSharingBubbleController::SetJoinCallback(
    collaboration::CollaborationControllerDelegate::ResultCallback callback) {
  join_callback_ = std::move(callback);
}

void DataSharingBubbleController::OnUrlReadyToShare(GURL url) {
  if (share_link_callback_) {
    std::move(share_link_callback_).Run(url);
  }
}

void DataSharingBubbleController::OnWidgetClosing(
    views::Widget::ClosedReason closed_reason) {
  // Because MakeCloseSynchronous intercepted the original close request, we
  // must explicitly tell it to proceed with destroying the widget.
  Close();
}

void DataSharingBubbleController::ApiInitComplete() {
  // No-op for this class.
}

void DataSharingBubbleController::ShowErrorDialog(int status_code) {
  if (share_link_callback_) {
    // On error case, if the share link callback is present, return an empty url
    // which will close the share dialog.
    std::move(share_link_callback_).Run(std::nullopt);
  }

  if (on_error_callback_) {
    std::move(on_error_callback_).Run();
  }
}

void DataSharingBubbleController::OnShareLinkRequested(
    const std::string& group_id,
    const std::string& access_token,
    base::OnceCallback<void(const std::optional<GURL>&)> callback) {
  if (on_share_link_requested_callback_) {
    share_link_callback_ = std::move(callback);
    std::move(on_share_link_requested_callback_)
        .Run(collaboration::CollaborationControllerDelegate::Outcome::kSuccess,
             data_sharing::GroupToken(data_sharing::GroupId(group_id),
                                      access_token));
  }
}

void DataSharingBubbleController::OnGroupAction(
    data_sharing::mojom::GroupAction action,
    data_sharing::mojom::GroupActionProgress progress) {
  group_action_ = action;
  group_action_progress_ = progress;

  MaybeRunJoinCallback(/*on_close=*/false);
}

void DataSharingBubbleController::MaybeRunJoinCallback(bool on_close) {
  // Joins flow should end when the shared tab group is open after join
  // or cancel without joining.
  if (join_callback_) {
    if (group_action_ == data_sharing::mojom::GroupAction::kJoinGroup &&
        group_action_progress_ ==
            data_sharing::mojom::GroupActionProgress::kSuccess) {
      std::move(join_callback_)
          .Run(collaboration::CollaborationControllerDelegate::Outcome::
                   kSuccess);
    } else if (on_close) {
      // Only run cancel on close if not success.
      std::move(join_callback_)
          .Run(
              collaboration::CollaborationControllerDelegate::Outcome::kCancel);
    }
  }
}

void DataSharingBubbleController::CancelPendingCallbacks() {
  if (on_share_link_requested_callback_) {
    std::move(on_share_link_requested_callback_)
        .Run(collaboration::CollaborationControllerDelegate::Outcome::kCancel,
             std::nullopt);
  }

  MaybeRunJoinCallback(/*on_close=*/true);

  if (on_close_callback_) {
    std::move(on_close_callback_).Run(group_action_, group_action_progress_);
  }

  // Keep on_error_callback_; callers may call ShowErrorDialog() after Close().

  // Reset progress when the dialog closes or fails to open.
  group_action_ = std::nullopt;
  group_action_progress_ = std::nullopt;
}

Profile* DataSharingBubbleController::GetProfile() {
  return &profile_.get();
}

DataSharingBubbleController::DataSharingBubbleController(
    BrowserWindowInterface* browser,
    Profile* profile,
    TabStripModel* tab_strip_model)
    : browser_(CHECK_DEREF(browser)),
      profile_(CHECK_DEREF(profile)),
      tab_strip_model_(CHECK_DEREF(tab_strip_model)),
      scoped_unowned_user_data_(browser->GetUnownedUserDataHost(), *this) {}

DataSharingBubbleController* DataSharingBubbleController::From(
    BrowserWindowInterface* browser_window_interface) {
  return Get(browser_window_interface->GetUnownedUserDataHost());
}
