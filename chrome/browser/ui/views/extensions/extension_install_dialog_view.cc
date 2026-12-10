// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/extensions/extension_install_dialog_view.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/message_formatter.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/browser/extensions/extension_install_prompt_show_params.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_input_protector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_web_contents_delegate/browser_web_contents_delegate.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/scoped_tabbed_browser_displayer.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/agents/agent_install_dialog.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/chrome_typography.h"
#include "chrome/browser/ui/views/extensions/expandable_site_list_view.h"
#include "chrome/browser/ui/views/extensions/extension_permissions_view.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/web_modal/web_contents_modal_dialog_host.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_urls.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/native_ui_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/textarea/textarea.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/fill_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/layout/table_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_client_view.h"
#include "ui/views/window/dialog_delegate.h"
#include "ui/views/window/non_client_view.h"

using content::OpenURLParams;
using content::Referrer;
using extensions::InstallPromptData;

namespace {

// Time delay before the install button is enabled after initial display.
int g_install_delay_in_ms = 500;

// Returns the accessible name for the ratings view, which will convey the
// information properly (i.e., "Rated 4.2 stars by 379 reviews" rather than
// "image image...379").
std::u16string GetRatingAccessibleName(double rating, int rating_count) {
  if (rating_count == 0) {
    return l10n_util::GetStringUTF16(
        IDS_EXTENSION_PROMPT_NO_RATINGS_ACCESSIBLE_TEXT);
  }
  return base::i18n::MessageFormatter::FormatWithNumberedArgs(
      l10n_util::GetStringUTF16(IDS_EXTENSION_PROMPT_RATING_ACCESSIBLE_TEXT),
      rating, rating_count);
}

// Returns the vertical space available for the dialog between its top edge and
// the bottom of `work_area`.
int GetAvailableDialogHeight(gfx::NativeWindow parent_window,
                             const gfx::Rect& work_area) {
  if (!parent_window) {
    return work_area.height();
  }
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithWindow(
          parent_window);
  web_modal::WebContentsModalDialogHost* dialog_host =
      browser ? browser->GetWebContentsModalDialogHostForWindow() : nullptr;
  if (!dialog_host) {
    return work_area.height();
  }

  // `GetDialogPosition()` returns the dialog's top-left offset relative to the
  // host view.
  const int dialog_offset_y = dialog_host->GetDialogPosition(gfx::Size()).y();
  if (constrained_window::SupportsGlobalScreenCoordinates()) {
    // When global screen coordinates are supported, convert the host-relative
    // offset into screen coordinates so it can be compared directly against
    // `work_area.bottom()`.
    if (views::Widget* host_widget =
            views::Widget::GetWidgetForNativeView(dialog_host->GetHostView())) {
      const int dialog_top_y =
          host_widget->GetClientAreaBoundsInScreen().y() + dialog_offset_y;
      return work_area.bottom() - dialog_top_y;
    }
  }
  // On platforms without global screen coordinates (e.g. Ozone/Wayland),
  // window bounds are local to the root window while `work_area` may have a
  // non-zero origin on multi-monitor setups, so subtract the widget-local
  // offset from `work_area.height()`.
  return work_area.height() - dialog_offset_y;
}

void ShowExtensionInstallDialogImpl(
    std::unique_ptr<ExtensionInstallPromptShowParams> show_params,
    ExtensionInstallPrompt::DoneCallback done_callback,
    std::unique_ptr<InstallPromptData> prompt) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  // If the dialog has to be parented to WebContents, force activate the
  // contents. See crbug.com/40059470.
  content::WebContents* web_contents = show_params->GetParentWebContents();
  BrowserWindowInterface* browser =
      web_contents ? GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
                         web_contents)
                   : nullptr;

  if (browser &&
      browser->GetTabStripModel()->GetActiveWebContents() != web_contents) {
    BrowserWebContentsDelegate::From(browser)->ActivateContents(web_contents);
  }

  gfx::NativeWindow parent_window = show_params->GetParentWindow();
  if (agents::ShouldShowAgentInstallDialog(*prompt)) {
    agents::ShowAgentInstallDialog(parent_window, std::move(done_callback),
                                   std::move(prompt));
    return;
  }

  auto dialog = std::make_unique<ExtensionInstallDialogView>(
      std::move(show_params), std::move(done_callback), std::move(prompt));
  constrained_window::CreateBrowserModalDialogViews(std::move(dialog),
                                                    parent_window)
      ->Show();
}

}  // namespace

// A custom view for the justification section of the extension info. It
// contains a text field into which users can enter their justification for
// requesting an extension.
class ExtensionJustificationView : public views::BoxLayoutView {
  METADATA_HEADER(ExtensionJustificationView, views::View)

 public:
  explicit ExtensionJustificationView(views::TextfieldController* controller) {
    SetOrientation(views::BoxLayout::Orientation::kVertical);
    SetBetweenChildSpacing(ChromeLayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_RELATED_CONTROL_VERTICAL));

    justification_field_label_ = AddChildView(std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(
            IDS_ENTERPRISE_EXTENSION_REQUEST_JUSTIFICATION),
        views::style::CONTEXT_DIALOG_BODY_TEXT));
    justification_field_label_->SetMultiLine(true);
    justification_field_label_->SetHorizontalAlignment(gfx::ALIGN_LEFT);

    justification_field_ = AddChildView(std::make_unique<views::Textarea>());
    justification_field_->SetPreferredSize(gfx::Size(0, 60));
    justification_field_->SetPlaceholderText(l10n_util::GetStringUTF16(
        IDS_ENTERPRISE_EXTENSION_REQUEST_JUSTIFICATION_PLACEHOLDER));
    justification_field_->set_controller(controller);

    justification_text_length_ = AddChildView(std::make_unique<views::Label>());
    justification_text_length_->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    justification_text_length_->SetText(l10n_util::GetStringFUTF16(
        IDS_ENTERPRISE_EXTENSION_REQUEST_JUSTIFICATION_LENGTH_LIMIT,
        base::NumberToString16(0),
        base::NumberToString16(kMaxJustificationTextLength)));
  }
  ExtensionJustificationView(const ExtensionJustificationView&) = delete;
  ExtensionJustificationView& operator=(const ExtensionJustificationView&) =
      delete;
  ~ExtensionJustificationView() override = default;

  // Get the text currently present in the justification text field.
  std::u16string_view GetJustificationText() {
    CHECK(justification_field_, base::NotFatalUntil::M162);
    return justification_field_->GetText();
  }

  void SetJustificationTextForTesting(const std::u16string& new_text) {
    CHECK(justification_field_, base::NotFatalUntil::M162);
    // Resets the text field to an empty string so that InsertOrReplaceText()
    // below does not append to the already entered text. Does not trigger
    // UpdateAfterChange().
    justification_field_->SetText(std::u16string());
    // Triggers UpdateAfterChange() to update the state of DialogButton::OK.
    justification_field_->InsertOrReplaceText(new_text);
  }

  bool IsJustificationLengthWithinLimit() {
    return justification_field_->GetText().length() <=
           kMaxJustificationTextLength;
  }

  void UpdateLengthLabel() {
    justification_text_length_->SetText(l10n_util::GetStringFUTF16(
        IDS_ENTERPRISE_EXTENSION_REQUEST_JUSTIFICATION_LENGTH_LIMIT,
        base::NumberToString16(justification_field_->GetText().length()),
        base::NumberToString16(kMaxJustificationTextLength)));

    // The original color is not stored because the theme may change while the
    // dialog is visible. To get around this, another label is used as the color
    // reference.
    if (IsJustificationLengthWithinLimit()) {
      justification_text_length_->SetEnabledColor(
          justification_field_label_->GetEnabledColor());
    } else {
      justification_text_length_->SetEnabledColor(ui::kColorAlertHighSeverity);
    }
  }

  void ChildPreferredSizeChanged(views::View* child) override {
    PreferredSizeChanged();
  }

 private:
  const size_t kMaxJustificationTextLength = 280;

  raw_ptr<views::Label> justification_field_label_;
  raw_ptr<views::Textfield> justification_field_;
  raw_ptr<views::Label> justification_text_length_;
};

BEGIN_VIEW_BUILDER(/* No Export */,
                   ExtensionJustificationView,
                   views::BoxLayoutView)
END_VIEW_BUILDER

DEFINE_VIEW_BUILDER(/* No Export */, ExtensionJustificationView)

BEGIN_METADATA(, ExtensionJustificationView)
END_METADATA

// TODO(crbug.com/355018927): Remove this when we implement in views::Label.
class TitleLabelWrapper : public views::View {
  METADATA_HEADER(TitleLabelWrapper, views::View)

 public:
  explicit TitleLabelWrapper(std::unique_ptr<views::View> title) {
    SetUseDefaultFillLayout(true);
    title_ = AddChildView(std::move(title));
  }

 private:
  // View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    gfx::Size preferred_size = title_->GetPreferredSize(available_size);
    if (!available_size.width().is_bounded()) {
      preferred_size.set_width(title_->GetMinimumSize().width());
    }
    return preferred_size;
  }

  raw_ptr<views::View> title_ = nullptr;
};

BEGIN_VIEW_BUILDER(/* No Export */, TitleLabelWrapper, views::View)
END_VIEW_BUILDER

DEFINE_VIEW_BUILDER(/* No Export */, TitleLabelWrapper)

BEGIN_METADATA(TitleLabelWrapper)
END_METADATA

ExtensionInstallDialogView::ExtensionInstallDialogView(
    std::unique_ptr<ExtensionInstallPromptShowParams> show_params,
    ExtensionInstallPrompt::DoneCallback done_callback,
    std::unique_ptr<InstallPromptData> prompt)
    : profile_(show_params->profile()),
      show_params_(std::move(show_params)),
      done_callback_(std::move(done_callback)),
      prompt_(std::move(prompt)),
      scroll_view_(nullptr),
      install_button_enabled_(false) {
  CHECK(prompt_->extension(), base::NotFatalUntil::M162);

  extensions::ExtensionRegistry* extension_registry =
      extensions::ExtensionRegistry::Get(profile_);
  extension_registry_observation_.Observe(extension_registry);

  int buttons = prompt_->GetDialogButtons();
  CHECK(buttons & static_cast<int>(ui::mojom::DialogButton::kCancel),
        base::NotFatalUntil::M162);

  int default_button = static_cast<int>(ui::mojom::DialogButton::kCancel);

  // If the prompt is related to requesting an extension, set the default button
  // to OK.
  if (prompt_->type() == InstallPromptData::EXTENSION_REQUEST_PROMPT) {
    default_button = static_cast<int>(ui::mojom::DialogButton::kOk);
  }

  // When we require parent permission next, we
  // set the default button to OK.
  if (prompt_->requires_parent_permission()) {
    default_button = static_cast<int>(ui::mojom::DialogButton::kOk);
  }

  SetModalType(ui::mojom::ModalType::kWindow);
  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_PREFERRED_WIDTH));

  SetDefaultButton(default_button);
  SetButtons(buttons);
  SetAcceptCallback(base::BindOnce(
      &ExtensionInstallDialogView::OnDialogAccepted, base::Unretained(this)));
  SetCancelCallback(base::BindOnce(
      &ExtensionInstallDialogView::OnDialogCanceled, base::Unretained(this)));
  set_draggable(true);
  if (prompt_->has_webstore_data()) {
    auto store_link = std::make_unique<views::Link>(
        l10n_util::GetStringUTF16(IDS_EXTENSION_PROMPT_STORE_LINK));
    store_link->SetCallback(base::BindRepeating(
        &ExtensionInstallDialogView::LinkClicked, base::Unretained(this)));
    SetExtraView(std::move(store_link));
  }

  SetButtonLabel(ui::mojom::DialogButton::kOk, prompt_->GetAcceptButtonLabel());
  SetButtonLabel(ui::mojom::DialogButton::kCancel,
                 prompt_->GetAbortButtonLabel());
  set_close_on_deactivate(false);
  SetShowCloseButton(false);
  CreateContents();
}

ExtensionInstallDialogView::~ExtensionInstallDialogView() {
  if (done_callback_) {
    OnDialogCanceled();
  }
}

ExtensionInstallPromptShowParams*
ExtensionInstallDialogView::GetShowParamsForTesting() {
  return show_params_.get();
}

void ExtensionInstallDialogView::ClickLinkForTesting() {
  LinkClicked();
}

void ExtensionInstallDialogView::SetInstallButtonDelayForTesting(
    int delay_in_ms) {
  g_install_delay_in_ms = delay_in_ms;
}

bool ExtensionInstallDialogView::IsJustificationFieldVisibleForTesting() {
  return justification_view_ != nullptr;
}

void ExtensionInstallDialogView::SetJustificationTextForTesting(
    const std::u16string& new_text) {
  CHECK(justification_view_ != nullptr, base::NotFatalUntil::M162);
  justification_view_->SetJustificationTextForTesting(new_text);  // IN-TEST
}

bool ExtensionInstallDialogView::
    ShouldIgnoreButtonPressedEventHandlingForTesting(
        View* button,
        const ui::Event& event) const {
  return ShouldIgnoreButtonPressedEventHandling(button, event);
}

bool ExtensionInstallDialogView::
    ShouldAllowKeyEventsDuringInputProtectionForTesting() const {
  return ShouldAllowKeyEventsDuringInputProtection();
}

void ExtensionInstallDialogView::VisibilityChanged(views::View* starting_from,
                                                   bool is_visible) {
  // VisibilityChanged() might spuriously fire more than once on some platforms,
  // for example, when Widget::Show() and Widget::Activate() are called
  // sequentially. Timers should be started only at the first notification of
  // visibility change.
  if (is_visible && !install_result_timer_) {
    install_result_timer_ = base::ElapsedTimer();

    if (!install_button_enabled_) {
      // This base::Unretained is safe because the task is owned by the timer,
      // which is in turn owned by this object.
      enable_install_timer_.Start(
          FROM_HERE, base::Milliseconds(g_install_delay_in_ms),
          base::BindOnce(&ExtensionInstallDialogView::EnableInstallButton,
                         base::Unretained(this)));
    }
  }
}

void ExtensionInstallDialogView::AddedToWidget() {
  auto title_container = CreateTitleContainer();
  GetBubbleFrameView()->SetTitleView(std::move(title_container));

  if (scroll_view_ && GetDialogClientView()) {
    // `AddedToWidget()` is called on children before their parent
    // `DialogClientView` initializes its button row in
    // `ViewHierarchyChanged()`. Wait for `OnViewAddedToWidget()` on
    // `DialogClientView` so `UpdateScrollViewMaxHeight()` includes the button
    // row height.
    dialog_client_view_observation_.Observe(GetDialogClientView());
  }

  picture_in_picture_input_protector_ =
      std::make_unique<PictureInPictureInputProtector>(
          GetWidget()->widget_delegate()->AsDialogDelegate());
}

void ExtensionInstallDialogView::OnDialogCanceled() {
  CHECK(done_callback_, base::NotFatalUntil::M162);

  // The dialog will be closed, so stop observing for any extension changes
  // that could potentially crop up during that process (like the extension
  // being uninstalled).
  extension_registry_observation_.Reset();

  prompt_->OnDialogCanceled();
  std::move(done_callback_)
      .Run(ExtensionInstallPrompt::DoneCallbackPayload(
          ExtensionInstallPrompt::Result::USER_CANCELED));
}

void ExtensionInstallDialogView::OnDialogAccepted() {
  CHECK(done_callback_, base::NotFatalUntil::M162);

  // The dialog will be closed, so stop observing for any extension changes
  // that could potentially crop up during that process (like the extension
  // being uninstalled).
  extension_registry_observation_.Reset();

  bool expect_justification =
      prompt_->type() == InstallPromptData::EXTENSION_REQUEST_PROMPT;
  CHECK(expect_justification == !!justification_view_,
        base::NotFatalUntil::M162);

  prompt_->OnDialogAccepted();

  // Permissions are withheld at installation when the prompt specifies it and
  // the "On click" site access radio button is selected.
  auto result =
      (prompt_->ShouldWithheldPermissionsOnDialogAccept() &&
       on_click_radio_button_ && on_click_radio_button_->GetChecked())
          ? ExtensionInstallPrompt::Result::ACCEPTED_WITH_WITHHELD_PERMISSIONS
          : ExtensionInstallPrompt::Result::ACCEPTED;

  std::move(done_callback_)
      .Run(ExtensionInstallPrompt::DoneCallbackPayload(
          result,
          justification_view_
              ? base::UTF16ToUTF8(justification_view_->GetJustificationText())
              : std::string()));
}

bool ExtensionInstallDialogView::IsDialogButtonEnabled(
    ui::mojom::DialogButton button) const {
  if (button == ui::mojom::DialogButton::kOk) {
    return install_button_enabled_ && request_button_enabled_;
  }
  return true;
}

std::u16string ExtensionInstallDialogView::GetAccessibleWindowTitle() const {
  return prompt_->GetDialogTitle();
}

bool ExtensionInstallDialogView::ShouldIgnoreButtonPressedEventHandling(
    View* button,
    const ui::Event& event) const {
  // Ignore button pressed events whenever we are occluded by a
  // Picture-in-Picture window.
  return picture_in_picture_input_protector_ &&
         picture_in_picture_input_protector_->OccludedByPictureInPicture();
}

bool ExtensionInstallDialogView::ShouldAllowKeyEventsDuringInputProtection()
    const {
  return false;
}

void ExtensionInstallDialogView::CloseDialog() {
  GetWidget()->Close();
}

void ExtensionInstallDialogView::OnExtensionUninstalled(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UninstallReason reason) {
  // Extra checks for https://crbug.com/40797383.
  // TODO(devlin): Remove these when we've validated there's no longer a crash.
  CHECK(extension);
  CHECK(prompt_);
  CHECK(prompt_->extension());
  // Close the dialog if the extension is uninstalled.
  if (extension->id() != prompt_->extension()->id()) {
    return;
  }
  CloseDialog();
}

void ExtensionInstallDialogView::OnShutdown(
    extensions::ExtensionRegistry* registry) {
  extensions::ExtensionRegistry* extension_registry =
      extensions::ExtensionRegistry::Get(profile_);
  CHECK_EQ(extension_registry, registry, base::NotFatalUntil::M162);
  CHECK(extension_registry_observation_.IsObservingSource(extension_registry),
        base::NotFatalUntil::M162);
  extension_registry_observation_.Reset();
  CloseDialog();
}

void ExtensionInstallDialogView::LinkClicked() {
  GURL store_url(extension_urls::GetWebstoreItemDetailURLPrefix() +
                 prompt_->extension()->id());
  OpenURLParams params = OpenURLParams::CreateBrowserInitiated(
      store_url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK);

  CHECK(show_params_, base::NotFatalUntil::M162);
  if (show_params_->GetParentWebContents()) {
    show_params_->GetParentWebContents()->OpenURL(
        params, /*navigation_handle_callback=*/{});
  } else {
    chrome::ScopedTabbedBrowserDisplayer displayer(profile_);
    displayer.browser_window_interface()->OpenURL(
        params, /*navigation_handle_callback=*/{});
  }
  CloseDialog();
}

void ExtensionInstallDialogView::CreateContents() {
  SetLayoutManager(std::make_unique<views::FillLayout>());

  bool has_site_access_options =
      prompt_->ShouldWithheldPermissionsOnDialogAccept();
  bool has_permissions = has_site_access_options
                             ? prompt_->GetNonHostPermissionCount() > 0
                             : prompt_->GetPermissionCount() > 0;
  bool requires_justification =
      prompt_->type() == InstallPromptData::EXTENSION_REQUEST_PROMPT;

  if (!has_permissions && !requires_justification && !has_site_access_options) {
    // Use a smaller margin between the title area and buttons, since there
    // isn't any content.
    set_margins(
        gfx::Insets::TLBR(ChromeLayoutProvider::Get()->GetDistanceMetric(
                              views::DISTANCE_UNRELATED_CONTROL_VERTICAL),
                          0, 0, 0));
    return;
  }

  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  const gfx::Insets content_insets = provider->GetDialogInsetsForContentType(
      views::DialogContentType::kControl, views::DialogContentType::kControl);
  set_margins(
      gfx::Insets::TLBR(content_insets.top(), 0, content_insets.bottom(), 0));

  std::unique_ptr<views::ScrollView> scroll_view = CreateExtensionInfoContainer(
      has_permissions, requires_justification, has_site_access_options);
  scroll_view_ = scroll_view.get();
  AddChildView(std::move(scroll_view));
}

std::unique_ptr<views::ScrollView>
ExtensionInstallDialogView::CreateExtensionInfoContainer(
    bool has_permissions,
    bool requires_justification,
    bool has_site_access_options) {
  CHECK(has_permissions || requires_justification || has_site_access_options);
  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  const gfx::Insets content_insets = provider->GetDialogInsetsForContentType(
      views::DialogContentType::kControl, views::DialogContentType::kControl);

  auto extension_info_container =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kVertical)
          .SetInsideBorderInsets(gfx::Insets::TLBR(0, content_insets.left(), 0,
                                                   content_insets.right()))
          .SetBetweenChildSpacing(provider->GetDistanceMetric(
              views::DISTANCE_UNRELATED_CONTROL_VERTICAL));

  if (has_permissions || has_site_access_options) {
    auto permissions_section =
        views::Builder<views::BoxLayoutView>()
            .SetOrientation(views::BoxLayout::Orientation::kVertical)
            .SetBetweenChildSpacing(provider->GetDistanceMetric(
                views::DISTANCE_RELATED_CONTROL_VERTICAL))
            .Build();
    auto* permissions_heading_label = permissions_section->AddChildView(
        // Permissions header ("It can:").
        views::Builder<views::Label>()
            .SetText(prompt_->GetPermissionsHeading())
            .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
            .SetHorizontalAlignment(gfx::ALIGN_LEFT)
            .SetMultiLine(true)
            .Build());

    if (has_site_access_options) {
      auto permissions_list = std::make_unique<views::BoxLayoutView>();
      permissions_list->SetOrientation(
          views::BoxLayout::Orientation::kVertical);
      permissions_list->SetBetweenChildSpacing(provider->GetDistanceMetric(
          views::DISTANCE_RELATED_CONTROL_VERTICAL));
      permissions_list->GetViewAccessibility().SetRole(ax::mojom::Role::kList);
      permissions_list->GetViewAccessibility().SetName(
          *permissions_heading_label);

      permissions_list->AddChildView(CreateSiteAccessSection());
      if (has_permissions) {
        auto permissions_view = std::make_unique<ExtensionPermissionsView>(
            prompt_->GetNonHostPermissions(),
            /*show_bullet_points=*/true);
        preferred_size_observations_.AddObservation(permissions_view.get());
        permissions_list->AddChildView(std::move(permissions_view));
      }
      permissions_section->AddChildView(std::move(permissions_list));
    } else {
      auto permissions_view = std::make_unique<ExtensionPermissionsView>(
          prompt_->GetPermissions(),
          /*show_bullet_points=*/false);
      preferred_size_observations_.AddObservation(permissions_view.get());
      permissions_section->AddChildView(std::move(permissions_view));
    }

    extension_info_container.AddChild(
        views::Builder<views::BoxLayoutView>(std::move(permissions_section)));
  }

  if (requires_justification) {
    auto justification_view =
        std::make_unique<ExtensionJustificationView>(this);
    justification_view_ = justification_view.get();
    extension_info_container.AddChild(
        views::Builder<ExtensionJustificationView>(
            std::move(justification_view)));
  }

  return views::Builder<views::ScrollView>()
      .SetHorizontalScrollBarMode(views::ScrollView::ScrollBarMode::kDisabled)
      .ClipHeightTo(
          0, provider->GetDistanceMetric(
                 views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT))
      .SetContents(extension_info_container)
      .Build();
}

std::unique_ptr<views::View>
ExtensionInstallDialogView::CreateSiteAccessSection() {
  constexpr int kRadioGroupId = 0;
  constexpr int kRadioButtonIconDipSize = 20;
  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  const int radio_text_indent =
      provider->GetInsetsMetric(views::INSETS_CHECKBOX_RADIO_BUTTON).left() +
      kRadioButtonIconDipSize +
      provider->GetDistanceMetric(views::DISTANCE_RELATED_LABEL_HORIZONTAL);

  auto section = std::make_unique<views::BoxLayoutView>();
  section->SetOrientation(views::BoxLayout::Orientation::kVertical);
  section->SetBetweenChildSpacing(
      provider->GetDistanceMetric(DISTANCE_RELATED_CONTROL_VERTICAL_SMALL));
  section->GetViewAccessibility().SetRole(ax::mojom::Role::kListItem);
  section->GetViewAccessibility().SetName(prompt_->GetSiteAccessHeader());

  auto header_row = std::make_unique<views::BoxLayoutView>();
  header_row->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
  header_row->SetCrossAxisAlignment(
      views::BoxLayout::CrossAxisAlignment::kStart);
  header_row->GetViewAccessibility().SetIsIgnored(true);

  auto* bullet = header_row->AddChildView(
      views::Builder<views::Label>()
          .SetText(u"• ")
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_PRIMARY)
          .Build());
  bullet->GetViewAccessibility().SetIsIgnored(true);

  auto* header_label = header_row->AddChildView(
      views::Builder<views::Label>()
          .SetText(prompt_->GetSiteAccessHeader())
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_PRIMARY)
          .SetHorizontalAlignment(gfx::ALIGN_LEFT)
          .SetMultiLine(true)
          .Build());
  header_label->GetViewAccessibility().SetIsIgnored(true);
  header_row->SetFlexForView(header_label, 1);

  const int bullet_indent = bullet->GetPreferredSize().width();
  section->AddChildView(std::move(header_row));

  auto radio_group = std::make_unique<views::BoxLayoutView>();
  radio_group->SetOrientation(views::BoxLayout::Orientation::kVertical);
  radio_group->SetInsideBorderInsets(gfx::Insets::TLBR(0, bullet_indent, 0, 0));
  radio_group->GetViewAccessibility().SetRole(ax::mojom::Role::kRadioGroup);
  radio_group->GetViewAccessibility().SetName(prompt_->GetSiteAccessHeader());

  on_click_radio_button_ = radio_group->AddChildView(
      views::Builder<views::RadioButton>()
          .SetText(prompt_->GetSiteAccessOnClickOptionText())
          .SetGroup(kRadioGroupId)
          .SetChecked(true)
          .SetMultiLine(true)
          .Build());
  auto* on_click_subtext = radio_group->AddChildView(
      views::Builder<views::Label>()
          .SetText(prompt_->GetSiteAccessOnClickOptionSubtext())
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_SECONDARY)
          .SetHorizontalAlignment(gfx::ALIGN_LEFT)
          .SetMultiLine(true)
          .SetBorder(views::CreateEmptyBorder(
              gfx::Insets::TLBR(0, radio_text_indent, 0, 0)))
          .Build());
  on_click_radio_button_->GetViewAccessibility().SetDescription(
      *on_click_subtext);

  always_on_sites_radio_button_ = radio_group->AddChildView(
      views::Builder<views::RadioButton>()
          .SetText(prompt_->GetSiteAccessAlwaysOptionText())
          .SetGroup(kRadioGroupId)
          .SetChecked(false)
          .SetMultiLine(true)
          .SetProperty(
              views::kMarginsKey,
              gfx::Insets::TLBR(provider->GetDistanceMetric(
                                    views::DISTANCE_RELATED_CONTROL_VERTICAL),
                                0, 0, 0))
          .Build());
  auto* always_subtext = radio_group->AddChildView(
      views::Builder<views::Label>()
          .SetText(prompt_->GetSiteAccessAlwaysOptionSubtext())
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_SECONDARY)
          .SetHorizontalAlignment(gfx::ALIGN_LEFT)
          .SetMultiLine(true)
          .SetBorder(views::CreateEmptyBorder(
              gfx::Insets::TLBR(0, radio_text_indent, 0, 0)))
          .Build());

  if (prompt_->has_all_hosts_permission()) {
    always_on_sites_radio_button_->GetViewAccessibility().SetDescription(
        *always_subtext);
  } else {
    auto site_list = std::make_unique<ExpandableSiteListView>(
        prompt_->GetVisibleHostPermissions(),
        prompt_->GetCollapsedHostPermissions(),
        base::BindRepeating(&ExtensionInstallDialogView::
                                UpdateAlwaysOnSitesAccessibleDescription,
                            base::Unretained(this)));
    site_list->SetProperty(
        views::kMarginsKey,
        gfx::Insets::TLBR(provider->GetDistanceMetric(
                              DISTANCE_RELATED_CONTROL_VERTICAL_SMALL),
                          0, 0, 0));
    site_list->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(0, radio_text_indent, 0, 0)));
    site_list_view_ = site_list.get();
    preferred_size_observations_.AddObservation(site_list_view_);
    radio_group->AddChildView(std::move(site_list));
    UpdateAlwaysOnSitesAccessibleDescription();
  }

  section->AddChildView(std::move(radio_group));
  return section;
}

void ExtensionInstallDialogView::UpdateAlwaysOnSitesAccessibleDescription() {
  if (!always_on_sites_radio_button_ || !site_list_view_) {
    return;
  }
  always_on_sites_radio_button_->GetViewAccessibility().SetDescription(
      base::StrCat({prompt_->GetSiteAccessAlwaysOptionSubtext(), u"\n",
                    site_list_view_->GetSitesText()}));
}

std::unique_ptr<views::TableLayoutView>
ExtensionInstallDialogView::CreateTitleContainer() {
  ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  constexpr int icon_size = extension_misc::EXTENSION_ICON_SMALL;

  auto title_container =
      views::Builder<views::TableLayoutView>()
          .AddColumn(views::LayoutAlignment::kCenter,
                     views::LayoutAlignment::kStart,
                     views::TableLayout::kFixedSize,
                     views::TableLayout::ColumnSize::kFixed, icon_size, 0)
          // Equalize padding on the left and the right of the icon.
          .AddPaddingColumn(
              views::TableLayout::kFixedSize,
              provider->GetInsetsMetric(views::INSETS_DIALOG).left())
          // Set a resize weight so that the message label will be expanded to
          // the available width.
          .AddColumn(views::LayoutAlignment::kStretch,
                     views::LayoutAlignment::kStart, 1.0,
                     views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
          .AddRows(1, views::TableLayout::kFixedSize, 0);

  // Scale down to icon size, but allow smaller icons (don't scale up).
  const gfx::ImageSkia* image = prompt_->icon().ToImageSkia();
  gfx::Size size(image->width(), image->height());
  size.SetToMin(gfx::Size(icon_size, icon_size));
  title_container.AddChild(views::Builder<views::ImageView>()
                               .SetImage(ui::ImageModel::FromImageSkia(*image))
                               .SetImageSize(size));

  if (prompt_->has_webstore_data()) {
    title_container.AddChild(CreateWebstoreDataBuilder());
  } else {
    title_container.AddChild(
        views::Builder<TitleLabelWrapper>(std::make_unique<TitleLabelWrapper>(
            views::BubbleFrameView::CreateDefaultTitleLabel(
                prompt_->GetDialogTitle()))));
  }

  return std::move(title_container).Build();
}

views::Builder<views::BoxLayoutView>
ExtensionInstallDialogView::CreateWebstoreDataBuilder() {
  ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();

  // Title
  auto title_label_builder =
      views::Builder<TitleLabelWrapper>(std::make_unique<TitleLabelWrapper>(
          views::BubbleFrameView::CreateDefaultTitleLabel(
              prompt_->GetDialogTitle())));

  // Rating
  auto rating_builder =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetID(ExtensionInstallDialogView::kRatingsViewId)
          .SetAccessibleRole(ax::mojom::Role::kStaticText)
          .SetAccessibleName(GetRatingAccessibleName(prompt_->average_rating(),
                                                     prompt_->rating_count()));

  auto [full_stars, rating_fractional] = prompt_->GetRatingStars();

  std::vector<const gfx::ImageSkia*> rating_stars;
  ui::ResourceBundle& rb = ui::ResourceBundle::GetSharedInstance();
  int i = 0;
  while (i < full_stars) {
    rating_stars.push_back(rb.GetImageSkiaNamed(IDR_EXTENSIONS_RATING_STAR_ON));
    i++;
  }
  if (rating_fractional) {
    rating_stars.push_back(
        rb.GetImageSkiaNamed(IDR_EXTENSIONS_RATING_STAR_HALF_LEFT));
    i++;
  }
  while (i < kMaxExtensionRating) {
    rating_stars.push_back(
        rb.GetImageSkiaNamed(IDR_EXTENSIONS_RATING_STAR_OFF));
    i++;
  }

  for (auto star : rating_stars) {
    rating_builder.AddChild(views::Builder<views::ImageView>()
                                .SetImage(ui::ImageModel::FromImageSkia(*star))
                                .SetAccessibleRole(ax::mojom::Role::kNone));
  }

  auto rating_count_builder =
      views::Builder<views::Label>()
          .SetText(prompt_->GetRatingCount())
          .SetTextContext(views::style::CONTEXT_DIALOG_BODY_TEXT)
          .SetTextStyle(views::style::STYLE_PRIMARY)
          .SetAccessibleRole(ax::mojom::Role::kNone)
          .SetAccessibleName(std::u16string(),
                             ax::mojom::NameFrom::kAttributeExplicitlyEmpty)
          .SetHorizontalAlignment(gfx::ALIGN_LEFT);

  auto rating_container_builder =
      views::Builder<views::BoxLayoutView>()
          .SetOrientation(views::BoxLayout::Orientation::kHorizontal)
          .SetBetweenChildSpacing(provider->GetDistanceMetric(
              views::DISTANCE_RELATED_LABEL_HORIZONTAL))
          .AddChildren(rating_builder, rating_count_builder);

  // User count
  auto user_count_builder = views::Builder<views::Label>()
                                .SetText(prompt_->GetUserCount())
                                .SetTextContext(CONTEXT_DIALOG_BODY_TEXT_SMALL)
                                .SetTextStyle(views::style::STYLE_SECONDARY)
                                .SetAutoColorReadabilityEnabled(false)
                                .SetHorizontalAlignment(gfx::ALIGN_LEFT);

  return views::Builder<views::BoxLayoutView>()
      .SetOrientation(views::BoxLayout::Orientation::kVertical)
      .SetInsideBorderInsets(gfx::Insets())
      .SetBetweenChildSpacing(
          provider->GetDistanceMetric(DISTANCE_RELATED_CONTROL_VERTICAL_SMALL))
      .AddChildren(title_label_builder, rating_container_builder,
                   user_count_builder);
}

void ExtensionInstallDialogView::ContentsChanged(
    views::Textfield* sender,
    const std::u16string& new_contents) {
  // This should never be triggered if justification_view_ is not initialized.
  CHECK(justification_view_, base::NotFatalUntil::M162);

  justification_view_->UpdateLengthLabel();

  // Check if the request button state should actually be updated before calling
  // DialogModeChanged().
  bool is_justification_length_within_limit =
      justification_view_->IsJustificationLengthWithinLimit();
  if (request_button_enabled_ != is_justification_length_within_limit) {
    request_button_enabled_ = is_justification_length_within_limit;
    DialogModelChanged();
  }
}

void ExtensionInstallDialogView::UpdateScrollViewMaxHeight() {
  if (!scroll_view_ || !GetWidget() || !GetWidget()->non_client_view()) {
    return;
  }

  const views::LayoutProvider* provider = views::LayoutProvider::Get();
  const int modal_max_height = provider->GetDistanceMetric(
      views::DISTANCE_MODAL_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);
  const int min_max_height = provider->GetDistanceMetric(
      views::DISTANCE_DIALOG_SCROLLABLE_AREA_MAX_HEIGHT);

  gfx::NativeWindow parent_window =
      show_params_ ? show_params_->GetParentWindow() : gfx::NativeWindow();
  display::Screen* screen = display::Screen::Get();
  const gfx::Rect work_area =
      (parent_window
           ? screen->GetDisplayNearestWindow(parent_window)
           : screen->GetDisplayNearestView(GetWidget()->GetNativeView()))
          .work_area();
  if (work_area.IsEmpty()) {
    scroll_view_->ClipHeightTo(0, modal_max_height);
    return;
  }

  const int available_dialog_height =
      GetAvailableDialogHeight(parent_window, work_area);

  const int content_width = fixed_width() - margins().width();
  const int non_scroll_height =
      GetWidget()->non_client_view()->GetPreferredSize().height() -
      scroll_view_->GetPreferredSize(views::SizeBounds(content_width, {}))
          .height();

  const int max_scroll_height =
      std::clamp(available_dialog_height - non_scroll_height, min_max_height,
                 modal_max_height);
  scroll_view_->ClipHeightTo(0, max_scroll_height);
}

void ExtensionInstallDialogView::OnViewAddedToWidget(
    views::View* observed_view) {
  if (observed_view == GetDialogClientView()) {
    dialog_client_view_observation_.Reset();
    UpdateScrollViewMaxHeight();
  }
}

void ExtensionInstallDialogView::OnViewPreferredSizeChanged(
    views::View* observed_view) {
  if (GetWidget() && !GetWidget()->IsClosed()) {
    UpdateScrollViewMaxHeight();
    GetWidget()->SetSize(GetWidget()->non_client_view()->GetPreferredSize());
  }
}

void ExtensionInstallDialogView::OnViewIsDeleting(views::View* observed_view) {
  if (observed_view == site_list_view_) {
    site_list_view_ = nullptr;
  }
  if (preferred_size_observations_.IsObservingSource(observed_view)) {
    preferred_size_observations_.RemoveObservation(observed_view);
  }
  if (dialog_client_view_observation_.IsObservingSource(observed_view)) {
    dialog_client_view_observation_.Reset();
  }
}

void ExtensionInstallDialogView::EnableInstallButton() {
  install_button_enabled_ = true;
  DialogModelChanged();
}

BEGIN_METADATA(ExtensionInstallDialogView)
END_METADATA

// static
ExtensionInstallPrompt::ShowDialogCallback
ExtensionInstallPrompt::GetDefaultShowDialogCallback() {
  return base::BindRepeating(&ShowExtensionInstallDialogImpl);
}
