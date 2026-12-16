// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/webview/web_dialog_view.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/utf_string_conversions.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_hierarchy_changed_details.h"
#include "ui/views/widget/native_widget_private.h"
#include "ui/views/widget/root_view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/web_dialogs/web_dialog_delegate.h"
#include "ui/web_dialogs/web_dialog_ui.h"

using content::WebContents;
using input::NativeWebKeyboardEvent;
using ui::WebDialogDelegate;
using ui::WebDialogUI;
using ui::WebDialogWebContentsDelegate;

namespace views {

namespace {

// A kind of webview that can notify a callback when its content is ready.
class ObservableWebView : public WebView {
  METADATA_HEADER(ObservableWebView, WebView)

 public:
  ObservableWebView(content::BrowserContext* browser_context,
                    base::RepeatingClosure on_did_finish_load)
      : WebView(browser_context),
        on_did_finish_load_(std::move(on_did_finish_load)) {
    CHECK(on_did_finish_load_);
  }
  ObservableWebView(const ObservableWebView&) = delete;
  ObservableWebView& operator=(const ObservableWebView&) = delete;
  ~ObservableWebView() override = default;

  // content::WebContentsObserver
  void DidFinishLoad(content::RenderFrameHost* render_frame_host,
                     const GURL& validated_url) override {
    // Only listen to the primary main frame.
    if (!render_frame_host->IsInPrimaryMainFrame()) {
      return;
    }

    on_did_finish_load_.Run();
  }

 private:
  base::RepeatingClosure on_did_finish_load_;
};

BEGIN_METADATA(ObservableWebView)
END_METADATA

}  // namespace

////////////////////////////////////////////////////////////////////////////////
// WebDialogView, public:

WebDialogView::WebDialogView(content::BrowserContext* context,
                             WebDialogDelegate* delegate,
                             std::unique_ptr<WebContentsHandler> handler,
                             content::WebContents* web_contents)
    : ClientView(nullptr, nullptr),
      WebContentsDelegateViews(context, std::move(handler)),
      delegate_(delegate) {
  CHECK(delegate);

  SetCanMinimize(delegate_->can_minimize());
  SetCanResize(delegate_->can_resize());
  SetModalType(delegate_->GetDialogModalType());
  // TODO(https://crbug.com/576327952): The name `allow_accelerators()` is
  // inconsistent with how the class has always applied it; the logic below is
  // consistent with what it was doing previously.
  SetAcceleratorHandling(
      delegate_->allow_accelerators()
          ? WebContentsAcceleratorHandling::kProcessBeforeRenderer
          : WebContentsAcceleratorHandling::kEnabled);
  web_view_ = AddChildView(std::make_unique<ObservableWebView>(
      context, base::BindRepeating(&WebDialogView::OnWebContentsFinishedLoad,
                                   weak_ptr_factory_.GetWeakPtr())));
  set_contents_view(web_view_);
  SetLayoutManager(std::make_unique<views::FillLayout>());
  // Pressing the Escape key will close the dialog.
  AddAccelerator(ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE));

  for (const auto& accelerator : delegate_->GetAccelerators()) {
    AddAccelerator(accelerator);
  }
  RegisterWindowWillCloseCallback(
      RegisterWillCloseCallbackPassKey(),
      base::BindOnce(&WebDialogView::NotifyDialogWillClose,
                     base::Unretained(this)));
  delegate_->SetTitleChangedCallback(
      base::BindRepeating(&WebDialogView::UpdateAccessibleNameForRootView,
                          weak_ptr_factory_.GetWeakPtr()));
  delegate_->SetAccessibleTitleChangedCallback(
      base::BindRepeating(&WebDialogView::UpdateAccessibleNameForRootView,
                          weak_ptr_factory_.GetWeakPtr()));
  delegate_->SetOnDialogCloseFromWebUICallback(base::BindRepeating(
      &WebDialogView::OnDialogCloseFromWebUI, weak_ptr_factory_.GetWeakPtr()));

  if (web_contents) {
    web_view_->SetWebContents(web_contents);
  }
  web_view_->SetProperty(views::kElementIdentifierKey,
                         delegate_->web_view_element_id());
}

WebDialogView::~WebDialogView() = default;

content::WebContents* WebDialogView::web_contents() {
  return web_view_->web_contents();
}

////////////////////////////////////////////////////////////////////////////////
// WebDialogView, views::View implementation:

void WebDialogView::AddedToWidget() {
  ClientView::AddedToWidget();
  InitDialog();

  gfx::RoundedCornersF corner_radii(
      GetWebDialogFrameKind() == WebDialogDelegate::FrameKind::kDialog
          ? GetCornerRadius()
          : 0);

  SetWebViewCornersRadii(corner_radii);
}

gfx::Size WebDialogView::CalculatePreferredSize(
    const SizeBounds& available_size) const {
  gfx::Size out;
  if (delegate_) {
    delegate_->GetDialogSize(&out);
  }
  return out;
}

gfx::Size WebDialogView::GetMinimumSize() const {
  gfx::Size out;
  if (delegate_) {
    delegate_->GetMinimumDialogSize(&out);
  }
  return out;
}

bool WebDialogView::AcceleratorPressed(const ui::Accelerator& accelerator) {
  if (delegate_ && delegate_->AcceleratorPressed(accelerator)) {
    return true;
  }

  CHECK_EQ(ui::VKEY_ESCAPE, accelerator.key_code(), base::NotFatalUntil::M163);
  if (delegate_ && !delegate_->ShouldCloseDialogOnEscape()) {
    return false;
  }

  // Pressing Escape closes the dialog.
  if (GetWidget()) {
    // Contents must be closed first, or the dialog will not close.
    CloseContents(web_view_->web_contents());
    GetWidget()->CloseWithReason(views::Widget::ClosedReason::kEscKeyPressed);
  }
  return true;
}

void WebDialogView::ViewHierarchyChanged(
    const ViewHierarchyChangedDetails& details) {
  // Intentionally do not call ClientView::ViewHierarchyChanged(), which
  // CHECKs GetWidget() and re-adds `contents_view_`: `web_view_` is already
  // added as a child in the constructor, and subclasses (e.g.
  // OobeWebDialogView) may be added to a parent View before being attached to
  // a Widget.
}

views::CloseRequestResult WebDialogView::OnWindowCloseRequested() {
  // Don't close UI if |delegate_| does not allow users to close it by
  // clicking on "x" button or pressing Escape shortcut key on hosting
  // dialog.
  if (!is_attempting_close_dialog_ && !delegate_->OnDialogCloseRequested()) {
    if (!close_contents_called_) {
      return views::CloseRequestResult::kCannotClose;
    }
    // This is a web dialog, if the WebContents has been closed, there is no
    // reason to keep the dialog alive.
    LOG(ERROR) << "delegate tries to stop closing when CloseContents() has "
                  "been called";
  }

  // If CloseContents() is called before CanClose(), which is called by
  // RenderViewHostImpl::ClosePageIgnoringUnloadEvents, it indicates
  // beforeunload event should not be fired during closing.
  if ((is_attempting_close_dialog_ && before_unload_fired_) ||
      close_contents_called_) {
    is_attempting_close_dialog_ = false;
    before_unload_fired_ = false;
    return views::CloseRequestResult::kCanClose;
  }

  if (!is_attempting_close_dialog_) {
    // Fire beforeunload event when user attempts to close the dialog.
    is_attempting_close_dialog_ = true;
    web_view_->web_contents()->DispatchBeforeUnload(false /* auto_cancel */);
  }
  return views::CloseRequestResult::kCannotClose;
}

////////////////////////////////////////////////////////////////////////////////
// WebDialogView, views::WidgetDelegate implementation:

bool WebDialogView::CanMaximize() const {
  if (delegate_) {
    return delegate_->CanMaximizeDialog();
  }
  return false;
}

std::u16string WebDialogView::GetWindowTitle() const {
  if (delegate_) {
    return delegate_->GetDialogTitle();
  }
  return std::u16string();
}

std::u16string WebDialogView::GetAccessibleWindowTitle() const {
  if (delegate_) {
    return delegate_->GetAccessibleDialogTitle();
  }
  return GetWindowTitle();
}

std::string WebDialogView::GetWindowName() const {
  if (delegate_) {
    return delegate_->GetDialogName();
  }
  return std::string();
}

void WebDialogView::WindowClosing() {
  // If we still have a delegate that means we haven't notified it of the
  // dialog closing. This happens if the user clicks the Close button on the
  // dialog.
  if (delegate_) {
    OnDialogClosed("");
  }
}

views::View* WebDialogView::GetContentsView() {
  return this;
}

views::ClientView* WebDialogView::CreateClientView(views::Widget* widget) {
  return this;
}

std::unique_ptr<FrameView> WebDialogView::CreateFrameView(Widget* widget) {
  if (!delegate_) {
    return WidgetDelegate::CreateFrameView(widget);
  }

  switch (delegate_->GetWebDialogFrameKind()) {
    case WebDialogDelegate::FrameKind::kNonClient:
      return WidgetDelegate::CreateFrameView(widget);
    case WebDialogDelegate::FrameKind::kDialog:
      return DialogDelegate::CreateDialogFrameView(widget);
    default:
      NOTREACHED() << "Unknown frame kind type enum specified.";
  }
}

views::View* WebDialogView::GetInitiallyFocusedView() {
  return web_view_;
}

bool WebDialogView::ShouldShowWindowTitle() const {
  return delegate_ ? delegate_->ShouldShowDialogTitle() : true;
}

bool WebDialogView::ShouldShowCloseButton() const {
  return delegate_ ? delegate_->ShouldShowCloseButton() : true;
}

views::Widget* WebDialogView::GetWidget() {
  return View::GetWidget();
}

const views::Widget* WebDialogView::GetWidget() const {
  return View::GetWidget();
}

bool WebDialogView::HandleContextMenu(
    content::RenderFrameHost& render_frame_host,
    const content::ContextMenuParams& params) {
  if (delegate_) {
    return delegate_->HandleContextMenu(render_frame_host, params);
  }
  return WebDialogWebContentsDelegate::HandleContextMenu(render_frame_host,
                                                         params);
}

WebDialogView::FrameKind WebDialogView::GetWebDialogFrameKind() const {
  if (delegate_) {
    return delegate_->GetWebDialogFrameKind();
  }
  return WebDialogDelegate::FrameKind::kNonClient;
}

////////////////////////////////////////////////////////////////////////////////
// content::WebContentsDelegate implementation:

void WebDialogView::CanDownload(const GURL& url,
                                const std::string& request_method,
                                base::OnceCallback<void(bool)> callback) {
  // Do not fall through to WebContentsDelegate's permissive default. Web
  // dialogs render no download UI, so a download triggered by dialog content
  // would be written to disk invisibly. Dialogs that host untrusted web
  // content (e.g. captive portal sign-in on the login/lock screen or in
  // kiosk sessions) must not allow this; the delegate decides.
  const bool can_download = delegate_ ? delegate_->CanDialogDownload() : true;
  std::move(callback).Run(can_download);
}

void WebDialogView::SetContentsBounds(WebContents* source,
                                      const gfx::Rect& bounds) {
  // The contained web page wishes to resize itself. We let it do this because
  // if it's a dialog we know about, we trust it not to be mean to the user.
  GetWidget()->SetBounds(bounds);
}

void WebDialogView::CloseContents(WebContents* source) {
  close_contents_called_ = true;
  bool close_dialog = false;
  if (delegate_) {
    delegate_->OnCloseContents(source, &close_dialog);
  }
  if (close_dialog) {
    OnDialogClosed(closed_via_webui_ ? dialog_close_retval_ : std::string());
  }
}

content::WebContents* WebDialogView::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  content::WebContents* new_contents = nullptr;
  auto split_navigation_handle_callback =
      base::SplitOnceCallback(std::move(navigation_handle_callback));
  if (delegate_ &&
      delegate_->HandleOpenURLFromTab(
          source, params, std::move(split_navigation_handle_callback.first),
          &new_contents)) {
    return new_contents;
  }
  return WebDialogWebContentsDelegate::OpenURLFromTab(
      source, params, std::move(split_navigation_handle_callback.second));
}

content::WebContents* WebDialogView::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  WebDialogWebContentsDelegate::AddNewContents(
      source, std::move(new_contents), target_url, disposition, window_features,
      user_gesture, was_blocked);
  return nullptr;
}

void WebDialogView::LoadingStateChanged(content::WebContents* source,
                                        bool should_show_loading_ui) {
  if (delegate_) {
    delegate_->OnLoadingStateChanged(source);
  }
}

void WebDialogView::BeforeUnloadFired(content::WebContents* tab,
                                      bool proceed,
                                      bool* proceed_to_fire_unload) {
  before_unload_fired_ = true;
  *proceed_to_fire_unload = proceed;
}

bool WebDialogView::IsWebContentsCreationOverridden(
    content::RenderFrameHost* opener,
    content::SiteInstance* source_site_instance,
    content::mojom::WindowContainerType window_container_type,
    const GURL& opener_url,
    const std::string& frame_name,
    const GURL& target_url) {
  if (delegate_) {
    return delegate_->HandleShouldOverrideWebContentsCreation();
  }
  return false;
}

void WebDialogView::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (delegate_) {
    delegate_->RequestMediaAccessPermission(web_contents, request,
                                            std::move(callback));
  }
}

bool WebDialogView::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  if (delegate_) {
    return delegate_->CheckMediaAccessPermission(render_frame_host,
                                                 security_origin, type);
  }
  return false;
}

void WebDialogView::SetWebViewCornersRadii(const gfx::RoundedCornersF& radii) {
  views::NativeViewHost* host = web_view_->holder();
  CHECK(host, base::NotFatalUntil::M163);

  host->SetNativeViewCornerRadii(radii);
}

////////////////////////////////////////////////////////////////////////////////
// WebDialogView, private:

void WebDialogView::InitDialog() {
  content::WebContents* web_contents = web_view_->GetWebContents();
  if (web_contents->GetDelegate() == this) {
    return;
  }

  web_contents->SetDelegate(this);
  web_contents->SetIgnoreZoomGestures(true);
  // Set the delegate. This must be done before loading the page. See
  // the comment above WebDialogUI in its header file for why.
  WebDialogUI::SetDelegate(web_contents, delegate_);

  // Must precede the initial load so that anything the embedder attaches here
  // sees the dialog's first navigation.
  OnDialogWebContentsCreated(web_contents);

  if (!disable_url_load_for_test_) {
    web_view_->LoadInitialURL(delegate_->GetDialogContentURL());
  }
}

void WebDialogView::OnWebContentsFinishedLoad() {
  if (delegate_) {
    delegate_->OnWebContentsFinishedLoad();
  }
}

void WebDialogView::OnDialogClosed(const std::string& json_retval) {
  Detach();

  if (GetWidget()) {
    GetWidget()->Close();
  }

  if (delegate_) {
    if (web_view_->web_contents()) {
      WebDialogUI::SetDelegate(web_view_->web_contents(), nullptr);
    }
    delegate_->OnDialogClosed(json_retval);
    delegate_ = nullptr;  // We will not communicate further with the delegate.
  }
}

void WebDialogView::OnDialogCloseFromWebUI(const std::string& json_retval) {
  closed_via_webui_ = true;
  dialog_close_retval_ = json_retval;
  if (GetWidget()) {
    GetWidget()->Close();
  }
}

void WebDialogView::NotifyDialogWillClose() {
  if (delegate_) {
    delegate_->OnDialogWillClose();
  }
}

void WebDialogView::UpdateAccessibleNameForRootView() {
  if (GetWidget()) {
    GetWidget()->UpdateAccessibleNameForRootView();
  }
}

BEGIN_METADATA(WebDialogView)
ADD_READONLY_PROPERTY_METADATA(WebView*, WebView);
END_METADATA

}  // namespace views
