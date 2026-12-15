// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/file_system_access/file_system_access_restore_permission_bubble_view.h"

#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/picture_in_picture/picture_in_picture_input_protector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/file_system_access/file_system_access_ui_helpers.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/chrome_widget_sublevel.h"
#include "chrome/browser/ui/views/file_system_access/file_system_access_scroll_panel.h"
#include "chrome/browser/ui/views/title_origin_label.h"
#include "chrome/grit/generated_resources.h"
#include "components/permissions/permission_manager.h"
#include "components/permissions/permission_util.h"
#include "components/split_tabs/split_tab_id.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/split_tab_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/permission_controller.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/view_tracker.h"
#include "ui/views/widget/widget.h"
#include "ui/views/window/dialog_client_view.h"

namespace {

bool IsSameTabOrSplitSibling(content::WebContents* owner_contents,
                             content::WebContents* queried_contents) {
  if (!owner_contents || !queried_contents) {
    return false;
  }
  content::WebContents* owner_outermost =
      owner_contents->GetOutermostWebContents();
  content::WebContents* queried_outermost =
      queried_contents->GetOutermostWebContents();
  if (owner_outermost == queried_outermost) {
    return true;
  }
  const tabs::TabInterface* owner_tab =
      tabs::TabInterface::MaybeGetFromContents(owner_outermost);
  const tabs::TabInterface* queried_tab =
      tabs::TabInterface::MaybeGetFromContents(queried_outermost);
  return owner_tab && queried_tab && owner_tab->GetSplit().has_value() &&
         owner_tab->GetSplit() == queried_tab->GetSplit();
}

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(
    FileSystemAccessRestorePermissionBubbleView,
    kFileSystemAccessBubbleElementIdentifier);
FileSystemAccessRestorePermissionBubbleView::
    FileSystemAccessRestorePermissionBubbleView(
        const std::u16string window_title,
        const std::vector<
            FileSystemAccessPermissionRequestManager::FileRequestData>&
            file_data,
        base::OnceCallback<void(permissions::PermissionAction)> callback,
        views::BubbleAnchor anchor,
        content::WebContents* web_contents)
    : LocationBarBubbleDelegateView(anchor, web_contents),
      window_title_(window_title),
      callback_(std::move(callback)) {
  if (web_contents) {
    if (auto* tab_interface =
            tabs::TabInterface::MaybeGetFromContents(web_contents)) {
      tab_deactivation_subscription_ =
          tab_interface->RegisterWillDeactivate(base::BindRepeating(
              [](FileSystemAccessRestorePermissionBubbleView* bubble_view,
                 tabs::TabInterface* tab) { bubble_view->CloseBubble(); },
              base::Unretained(this)));
    }
  }

  // Initial set up.
  views::LayoutProvider* layout_provider = views::LayoutProvider::Get();
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets()));
  set_close_on_deactivate(false);
  set_fixed_width(layout_provider->GetDistanceMetric(
      views::DISTANCE_BUBBLE_PREFERRED_WIDTH));
  SetProperty(views::kElementIdentifierKey,
              kFileSystemAccessBubbleElementIdentifier);
  // To prevent permissions being accepted accidentally, and as a security
  // measure against crbug.com/40084558, permission prompts should not be
  // accepted as the default action.
  SetDefaultButton(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetCloseOnMainFrameOriginNavigation(true);
  DialogDelegate::SetCloseCallback(base::BindOnce(
      &FileSystemAccessRestorePermissionBubbleView::OnPromptDismissed,
      base::Unretained(this)));

  // Add subtitle.
  SetSubtitle(l10n_util::GetStringUTF16(
      IDS_FILE_SYSTEM_ACCESS_RESTORE_PERMISSION_DESCRIPTION));

  // Add file/directory list.
  std::vector<base::FilePath> file_paths;
  for (const auto& file : file_data) {
    file_paths.push_back(file.path_info.path);
  }
  AddChildView(FileSystemAccessScrollPanel::Create(file_paths));

  // Add buttons.
  auto allow_once_button = std::make_unique<views::MdTextButton>(
      base::BindRepeating(
          &FileSystemAccessRestorePermissionBubbleView::OnButtonPressed,
          base::Unretained(this), RestorePermissionButton::kAllowOnce),
      l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_THIS_TIME));
  allow_once_button->SetID(
      static_cast<int>(RestorePermissionButton::kAllowOnce));

  auto allow_always_button = std::make_unique<views::MdTextButton>(
      base::BindRepeating(
          &FileSystemAccessRestorePermissionBubbleView::OnButtonPressed,
          base::Unretained(this), RestorePermissionButton::kAllowAlways),
      l10n_util::GetStringUTF16(IDS_PERMISSION_ALLOW_EVERY_VISIT));
  allow_always_button->SetID(
      static_cast<int>(RestorePermissionButton::kAllowAlways));

  auto deny_button = std::make_unique<views::MdTextButton>(
      base::BindRepeating(
          &FileSystemAccessRestorePermissionBubbleView::OnButtonPressed,
          base::Unretained(this), RestorePermissionButton::kDeny),
      l10n_util::GetStringUTF16(IDS_PERMISSION_DONT_ALLOW));
  deny_button->SetID(static_cast<int>(RestorePermissionButton::kDeny));

  allow_once_button->SetStyle(ui::ButtonStyle::kTonal);
  allow_always_button->SetStyle(ui::ButtonStyle::kTonal);
  deny_button->SetStyle(ui::ButtonStyle::kTonal);

  auto buttons_container = std::make_unique<views::View>();
  buttons_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(),
      DISTANCE_BUTTON_VERTICAL));
  buttons_container->AddChildView(std::move(allow_once_button));
  buttons_container->AddChildView(std::move(allow_always_button));
  buttons_container->AddChildView(std::move(deny_button));
  buttons_container->SetPreferredSize(gfx::Size(
      layout_provider->GetDistanceMetric(
          views::DISTANCE_BUBBLE_PREFERRED_WIDTH) -
          layout_provider->GetInsetsMetric(views::INSETS_DIALOG_BUTTON_ROW)
              .width(),
      buttons_container->GetPreferredSize().height()));
  SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
  SetExtraView(std::move(buttons_container));
}

FileSystemAccessRestorePermissionBubbleView::
    ~FileSystemAccessRestorePermissionBubbleView() = default;

// static
FileSystemAccessRestorePermissionBubbleView*
FileSystemAccessRestorePermissionBubbleView::CreateAndShow(
    const FileSystemAccessPermissionRequestManager::RequestData& request,
    base::OnceCallback<void(permissions::PermissionAction)> callback,
    content::WebContents* web_contents) {
  CHECK(request.request_type == FileSystemAccessPermissionRequestManager::
                                    RequestType::kRestorePermissions,
        base::NotFatalUntil::M162);

  auto* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents);
  if (!browser || !browser->GetWindow() || !browser->GetActiveTabInterface() ||
      browser->GetActiveTabInterface()->GetContents() != web_contents) {
    return nullptr;
  }

  Profile* profile =
      web_contents
          ? Profile::FromBrowserContext(web_contents->GetBrowserContext())
          : nullptr;
  std::u16string window_title = l10n_util::GetStringFUTF16(
      IDS_PERMISSIONS_BUBBLE_PROMPT,
      file_system_access_ui_helper::GetUrlIdentityName(
          profile, request.origin.GetURL()));
  auto* bubble_view = new FileSystemAccessRestorePermissionBubbleView(
      window_title, request.file_request_data, std::move(callback),
      bubble_anchor_util::GetPageInfoAnchorConfiguration(browser).anchor,
      web_contents);
  bubble_view->UpdateAnchor(browser);
  views::Widget* widget =
      views::BubbleDialogDelegateView::CreateBubble(bubble_view);
  if (widget) {
    widget->SetZOrderSublevel(ChromeWidgetSublevel::kSublevelSecurity);
  }
  views::ViewTracker bubble_tracker(bubble_view);
  bubble_view->ShowForReason(
      FileSystemAccessRestorePermissionBubbleView::AUTOMATIC);
  auto* shown_bubble =
      static_cast<FileSystemAccessRestorePermissionBubbleView*>(
          bubble_tracker.view());
  if (shown_bubble) {
    shown_bubble->NotifyExclusionAreaChanged();
  }
  return shown_bubble;
}

void FileSystemAccessRestorePermissionBubbleView::CloseBubble() {
  tab_deactivation_subscription_ = {};
  exclusion_area_cleanup_.RunAndReset();
  LocationBarBubbleDelegateView::CloseBubble();
}

void FileSystemAccessRestorePermissionBubbleView::AddedToWidget() {
  SetTitleView(CreateTitleOriginLabel(GetWindowTitle()));
  // TODO(crbug.com/467460499): Replace this with the new Input Protection
  // System once that is enabled by default.
  picture_in_picture_input_protector_ =
      std::make_unique<PictureInPictureInputProtector>(this);

  content::WebContents* contents = web_contents();
  if (GetWidget() && contents && contents->GetBrowserContext()) {
    // `base::Unretained(this)` is safe because `exclusion_area_cleanup_` is
    // owned by `this` and synchronously unregisters the callback on bubble
    // closure or destruction.
    exclusion_area_cleanup_ =
        permissions::PermissionManager::RegisterExclusionAreaProvider(
            contents->GetBrowserContext(),
            base::BindRepeating(&FileSystemAccessRestorePermissionBubbleView::
                                    GetExclusionAreaBoundsInScreen,
                                base::Unretained(this)));
  }
}

bool FileSystemAccessRestorePermissionBubbleView::ShouldShowCloseButton()
    const {
  return true;
}

std::u16string FileSystemAccessRestorePermissionBubbleView::GetWindowTitle()
    const {
  return window_title_;
}

void FileSystemAccessRestorePermissionBubbleView::OnAnchorBoundsChanged() {
  LocationBarBubbleDelegateView::OnAnchorBoundsChanged();
  NotifyExclusionAreaChanged();
}

void FileSystemAccessRestorePermissionBubbleView::OnBubbleWidgetClosing() {
  exclusion_area_cleanup_.RunAndReset();
  LocationBarBubbleDelegateView::OnBubbleWidgetClosing();
}

void FileSystemAccessRestorePermissionBubbleView::UpdateAnchor(
    BrowserWindowInterface* browser) {
  auto configuration =
      bubble_anchor_util::GetPageInfoAnchorConfiguration(browser);
  SetAnchor(configuration.anchor);
  if (configuration.highlighted_element) {
    SetHighlightedElement(*configuration.highlighted_element);
  }
  if (configuration.anchor.IsNull()) {
    SetAnchorRect(bubble_anchor_util::GetPageInfoAnchorRect(browser));
  }
  SetArrow(configuration.bubble_arrow);
}

void FileSystemAccessRestorePermissionBubbleView::OnButtonPressed(
    RestorePermissionButton button,
    const ui::Event& event) {
  if (!callback_) {
    return;
  }
  // Extra-view buttons bypass DialogClientView::ButtonPressed, so check for
  // unintended input and PiP occlusion before handling the choice.
  CHECK(picture_in_picture_input_protector_);
  if (GetDialogClientView()->IsPossiblyUnintendedInteraction(
          event, /*allow_key_events=*/false) ||
      picture_in_picture_input_protector_->OccludedByPictureInPicture()) {
    return;
  }

  exclusion_area_cleanup_.RunAndReset();
  switch (button) {
    case RestorePermissionButton::kAllowOnce:
      AcceptDialog();
      std::move(callback_).Run(permissions::PermissionAction::GRANTED_ONCE);
      return;
    case RestorePermissionButton::kAllowAlways:
      AcceptDialog();
      std::move(callback_).Run(permissions::PermissionAction::GRANTED);
      return;
    case RestorePermissionButton::kDeny:
      CancelDialog();
      std::move(callback_).Run(permissions::PermissionAction::DENIED);
      return;
  }
  NOTREACHED();
}

void FileSystemAccessRestorePermissionBubbleView::OnPromptDismissed() {
  exclusion_area_cleanup_.RunAndReset();
  if (!callback_) {
    return;
  }

  std::move(callback_).Run(permissions::PermissionAction::DISMISSED);
}

std::optional<gfx::Rect>
FileSystemAccessRestorePermissionBubbleView::GetExclusionAreaBoundsInScreen(
    content::WebContents* queried_web_contents) const {
  const views::Widget* widget = GetWidget();
  if (!widget || !widget->IsVisible() || widget->IsClosed()) {
    return std::nullopt;
  }
  if (!IsSameTabOrSplitSibling(web_contents(), queried_web_contents)) {
    return std::nullopt;
  }
  return widget->GetWindowBoundsInScreen();
}

void FileSystemAccessRestorePermissionBubbleView::NotifyExclusionAreaChanged() {
  const views::Widget* widget = GetWidget();
  content::WebContents* contents = web_contents();
  if (!exclusion_area_cleanup_ || !widget || !widget->IsVisible() ||
      widget->IsClosed() || !contents) {
    return;
  }

  std::vector<base::WeakPtr<content::WebContents>> targets;
  content::WebContents* owner_outermost = contents->GetOutermostWebContents();
  tabs::TabInterface* owner_tab =
      tabs::TabInterface::MaybeGetFromContents(owner_outermost);
  if (owner_tab && owner_tab->GetSplit().has_value()) {
    if (BrowserWindowInterface* browser =
            owner_tab->GetBrowserWindowInterface();
        browser && browser->GetTabStripModel()) {
      if (split_tabs::SplitTabData* split_data =
              browser->GetTabStripModel()->GetSplitData(
                  *owner_tab->GetSplit())) {
        for (tabs::TabInterface* split_tab : split_data->ListTabs()) {
          if (split_tab && split_tab->GetContents()) {
            targets.push_back(split_tab->GetContents()->GetWeakPtr());
          }
        }
      }
    }
  }
  if (targets.empty()) {
    targets.push_back(owner_outermost->GetWeakPtr());
  }

  for (base::WeakPtr<content::WebContents>& target : targets) {
    if (!target || !target->GetBrowserContext()) {
      continue;
    }
    if (content::PermissionController* controller =
            target->GetBrowserContext()->GetPermissionController()) {
      controller->NotifyExclusionAreaChanged(target.get());
    }
  }
}

void ShowFileSystemAccessRestorePermissionDialog(
    const FileSystemAccessPermissionRequestManager::RequestData& request,
    base::OnceCallback<void(permissions::PermissionAction)> callback,
    content::WebContents* web_contents) {
  FileSystemAccessRestorePermissionBubbleView::CreateAndShow(
      request, std::move(callback), web_contents);
}

FileSystemAccessRestorePermissionBubbleView*
GetFileSystemAccessRestorePermissionDialogForTesting(  // IN-TEST
    const FileSystemAccessPermissionRequestManager::RequestData& request,
    base::OnceCallback<void(permissions::PermissionAction)> callback,
    content::WebContents* web_contents) {
  return FileSystemAccessRestorePermissionBubbleView::CreateAndShow(
      request, std::move(callback), web_contents);
}

BEGIN_METADATA(FileSystemAccessRestorePermissionBubbleView)
END_METADATA
