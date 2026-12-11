// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/simple_web_view_dialog.h"

#include <memory>

#include "base/memory/ptr_util.h"
#include "base/notimplemented.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/command_updater_impl.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/themes/theme_properties.h"
#include "chrome/browser/ui/autofill/chrome_autofill_client.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model_delegate.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/toolbar/reload_button.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/theme_resources.h"
#include "components/omnibox/browser/location_bar_model_impl.h"
#include "components/password_manager/core/browser/password_manager.h"
#include "components/safe_browsing/buildflags.h"
#include "components/strings/grit/components_strings.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_constants.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/theme_provider.h"
#include "ui/color/color_id.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/controls/webview/simple_web_view_dialog_delegate.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/layout_provider.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
#include "chrome/browser/safe_browsing/password_protection/chrome_password_reuse_detection_manager_client.h"
#endif

namespace {

using ::content::WebContents;

// Margin between screen edge and SimpleWebViewDialog border.
const int kExternalMargin = 60;

// Margin between WebView and SimpleWebViewDialog border.
const int kInnerMargin = 2;

class ToolbarRowView : public views::View {
  METADATA_HEADER(ToolbarRowView, views::View)

 public:
  ToolbarRowView() {
    SetBackground(views::CreateSolidBackground(ui::kColorDialogBackground));
  }

  ToolbarRowView(const ToolbarRowView&) = delete;
  ToolbarRowView& operator=(const ToolbarRowView&) = delete;
  ~ToolbarRowView() override = default;

  void Init(std::unique_ptr<views::View> back,
            std::unique_ptr<views::View> forward,
            std::unique_ptr<views::View> reload,
            std::unique_ptr<views::View> location_bar) {
    auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>());
    layout->set_main_axis_alignment(
        views::BoxLayout::MainAxisAlignment::kCenter);
    layout->set_cross_axis_alignment(
        views::BoxLayout::CrossAxisAlignment::kCenter);
    layout->set_between_child_spacing(
        views::LayoutProvider::Get()->GetDistanceMetric(
            views::DISTANCE_RELATED_CONTROL_HORIZONTAL));

    AddChildView(std::move(back));
    AddChildView(std::move(forward));
    AddChildView(std::move(reload));
    layout->SetFlexForView(AddChildView(std::move(location_bar)), 1);
  }
};

BEGIN_METADATA(ToolbarRowView)
END_METADATA

}  // namespace

// Stub implementation of ContentSettingBubbleModelDelegate.
class StubBubbleModelDelegate : public ContentSettingBubbleModelDelegate {
 public:
  StubBubbleModelDelegate() = default;
  StubBubbleModelDelegate(const StubBubbleModelDelegate&) = delete;
  StubBubbleModelDelegate& operator=(const StubBubbleModelDelegate&) = delete;
  ~StubBubbleModelDelegate() override = default;

 private:
  // ContentSettingBubbleModelDelegate implementation:
  void ShowCollectedCookiesDialog(content::WebContents* web_contents) override {
  }
  void ShowContentSettingsPage(ContentSettingsType type) override {}
  void ShowMediaSettingsPage() override {}
  void ShowLearnMorePage(ContentSettingsType type) override {}
};

// SimpleWebViewDialog class ---------------------------------------------------

SimpleWebViewDialog::SimpleWebViewDialog(Profile* profile)
    : SimpleWebViewDialog(profile, nullptr) {}

SimpleWebViewDialog::SimpleWebViewDialog(
    Profile* profile,
    views::SimpleWebViewDialogDelegate* delegate)
    : profile_(profile),
      delegate_(delegate),
      bubble_model_delegate_(new StubBubbleModelDelegate) {
  command_updater_ = std::make_unique<CommandUpdaterImpl>(this);
  command_updater_->UpdateCommandEnabled(IDC_BACK, true);
  command_updater_->UpdateCommandEnabled(IDC_FORWARD, true);
  command_updater_->UpdateCommandEnabled(IDC_STOP, true);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD, true);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_BYPASSING_CACHE, true);
  command_updater_->UpdateCommandEnabled(IDC_RELOAD_CLEARING_CACHE, true);
}

SimpleWebViewDialog::~SimpleWebViewDialog() {
  for (auto& observer : observers_) {
    observer.OnHostDestroying();
  }

  if (web_view_ && web_view_->web_contents()) {
    if (web_view_->web_contents()->GetDelegate() == this) {
      web_view_->web_contents()->SetDelegate(nullptr);
    }
    if (auto* manager =
            web_modal::WebContentsModalDialogManager::FromWebContents(
                web_view_->web_contents())) {
      if (manager->delegate() == this) {
        manager->SetDelegate(nullptr);
      }
    }
  }

  // Destroy child views (including ReloadButton and LocationBarView) before
  // `command_updater_` and `location_bar_model_` are destroyed.
  back_ = nullptr;
  forward_ = nullptr;
  reload_ = nullptr;
  location_bar_ = nullptr;
  web_view_ = nullptr;
  RemoveAllChildViews();
}

// views::View:
void SimpleWebViewDialog::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  views::View::OnBoundsChanged(previous_bounds);
  NotifyPositionRequiresUpdate();
}

// views::SimpleWebView:
views::View* SimpleWebViewDialog::GetView() {
  return this;
}

content::WebContents* SimpleWebViewDialog::GetWebViewWebContents() {
  if (!web_view_) {
    if (!web_view_container_) {
      web_view_container_ = std::make_unique<views::WebView>(profile_);
    }
    web_view_ = web_view_container_.get();
    if (content::WebContents* web_contents = web_view_->GetWebContents()) {
      web_contents->SetDelegate(this);
      web_modal::WebContentsModalDialogManager::CreateForWebContents(
          web_contents);
      web_modal::WebContentsModalDialogManager::FromWebContents(web_contents)
          ->SetDelegate(this);
    }
  }
  return web_view_->GetWebContents();
}

void SimpleWebViewDialog::Init() {
  // Create the security state model that the location bar model needs.
  location_bar_model_ = std::make_unique<LocationBarModelImpl>(
      this, content::kMaxURLDisplayChars);

  SetBackground(views::CreateSolidBackground(ui::kColorDialogBackground));

  // Back/Forward buttons.
  auto back = std::make_unique<views::ImageButton>(base::BindRepeating(
      [](CommandUpdater* updater) { updater->ExecuteCommand(IDC_BACK); },
      command_updater_.get()));
  back->SetTriggerableEventFlags(ui::EF_LEFT_MOUSE_BUTTON |
                                 ui::EF_MIDDLE_MOUSE_BUTTON);
  back->SetImageHorizontalAlignment(views::ImageButton::ALIGN_RIGHT);
  back->SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_BACK));
  back->SetFocusBehavior(views::View::FocusBehavior::ACCESSIBLE_ONLY);
  back->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_ACCNAME_BACK));
  back->SetID(VIEW_ID_BACK_BUTTON);
  back_ = back.get();

  auto forward = std::make_unique<views::ImageButton>(base::BindRepeating(
      [](CommandUpdater* updater) { updater->ExecuteCommand(IDC_FORWARD); },
      command_updater_.get()));
  forward->SetTriggerableEventFlags(ui::EF_LEFT_MOUSE_BUTTON |
                                    ui::EF_MIDDLE_MOUSE_BUTTON);
  forward->SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_FORWARD));
  forward->SetFocusBehavior(views::View::FocusBehavior::ACCESSIBLE_ONLY);
  forward->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_ACCNAME_FORWARD));
  forward->SetID(VIEW_ID_FORWARD_BUTTON);
  forward_ = forward.get();

  // Location bar. Passing in nullptr as there's no browser in this case. This
  // may lead to crash, which was discussed in crbug.com/379534750 and was
  // mitigated in crrev.com/c/6043176. So far simple_web_view_dialog, which is
  // specifically for ChromeOS, is one of the only two classes that passes in
  // nullptr as the browser argument, when initiating a location_bar_view in
  // production code. The other known case is presentation_receiver_window_view.
  // There is discussion to move simple_web_view_dialog away from using
  // location_bar_view to avoid this unwanted nullptr situation. As for
  // presentation_receiver_window_view, it is about to be sunsetted in a year or
  // so.
  auto location_bar = std::make_unique<LocationBarView>(
      /*browser=*/nullptr, profile_, command_updater_.get(), this, true);
  location_bar_ = location_bar.get();

  // Reload button.
  auto reload = std::make_unique<ReloadButton>(
      /*profile=*/nullptr, command_updater_.get(),
      /*metrics_dispatcher=*/nullptr);
  reload->SetTriggerableEventFlags(ui::EF_LEFT_MOUSE_BUTTON |
                                   ui::EF_MIDDLE_MOUSE_BUTTON);
  reload->SetTooltipText(l10n_util::GetStringUTF16(IDS_TOOLTIP_RELOAD));
  reload->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_ACCNAME_RELOAD));
  reload->SetID(VIEW_ID_RELOAD_BUTTON);
  reload_ = reload.get();

  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>());
  layout->SetOrientation(views::BoxLayout::Orientation::kVertical);

  // Use separate view to setup custom background.
  auto toolbar_row = std::make_unique<ToolbarRowView>();
  toolbar_row->Init(std::move(back), std::move(forward), std::move(reload),
                    std::move(location_bar));
  AddChildView(std::move(toolbar_row));

  web_view_container_->SetProperty(views::kMarginsKey,
                                   gfx::Insets(kInnerMargin));
  layout->SetFlexForView(AddChildView(std::move(web_view_container_)), 1);

  LoadImages();

  location_bar_->Init();
  UpdateReload(GetWebViewWebContents()->IsLoading(), true);

  gfx::Rect screen_bounds =
      display::Screen::Get()->GetPrimaryDisplay().bounds();
  screen_bounds.Inset(kExternalMargin);
  SetPreferredSize(screen_bounds.size());
}

std::unique_ptr<views::WidgetDelegate>
SimpleWebViewDialog::MakeWidgetDelegate() {
  auto delegate = std::make_unique<views::WidgetDelegate>();
  delegate->SetInitiallyFocusedView(web_view_);
  if (delegate_) {
    delegate = delegate_->MakeWidgetDelegate(std::move(delegate));
  }
  return delegate;
}

void SimpleWebViewDialog::StartLoad(const GURL& url) {
  WebContents* web_contents = GetWebViewWebContents();
  CHECK(web_contents, base::NotFatalUntil::M162);

  // Create the password manager and autofill client that are needed.
  autofill::ChromeAutofillClient::CreateForWebContents(web_contents);
  ChromePasswordManagerClient::CreateForWebContents(web_contents);

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  // Create the password reuse detection manager for simple web view dialog.
  ChromePasswordReuseDetectionManagerClient::CreateForWebContents(web_contents);
#endif

  web_view_->LoadInitialURL(url,
                            views::WebView::HttpsUpgradePolicy::kNoUpgrade);
}

std::unique_ptr<views::View> SimpleWebViewDialog::TakeView(
    std::unique_ptr<views::SimpleWebView> self) {
  CHECK_EQ(this, self.get(), base::NotFatalUntil::M162);
  self.release();
  return base::WrapUnique<views::View>(this);
}

content::WebContents* SimpleWebViewDialog::OpenURL(
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  // As there are no Browsers right now, this could not actually ever work.
  NOTIMPLEMENTED();
  return nullptr;
}

void SimpleWebViewDialog::NavigationStateChanged(
    WebContents* source,
    content::InvalidateTypes changed_flags) {
  if (location_bar_) {
    location_bar_->Update(nullptr);
    UpdateButtons();
  }
  if (delegate_) {
    delegate_->OnNavigationStateChanged(source, changed_flags);
  }
}

void SimpleWebViewDialog::LoadingStateChanged(WebContents* source,
                                              bool should_show_loading_ui) {
  bool is_loading = source->IsLoading();
  UpdateReload(is_loading && should_show_loading_ui, false);
  command_updater_->UpdateCommandEnabled(IDC_STOP, is_loading);

  if (delegate_) {
    delegate_->OnLoadingStateChanged(source, should_show_loading_ui);
  }
}

// LocationBarView::Delegate:
// Return nullptr to prevent LocationBarView from querying non-existent tab
// helpers on captive portal and OOBE web contents.
content::WebContents* SimpleWebViewDialog::GetWebContents() {
  return nullptr;
}

LocationBarModel* SimpleWebViewDialog::GetLocationBarModel() {
  return location_bar_model_.get();
}

const LocationBarModel* SimpleWebViewDialog::GetLocationBarModel() const {
  return location_bar_model_.get();
}

ContentSettingBubbleModelDelegate*
SimpleWebViewDialog::GetContentSettingBubbleModelDelegate() {
  return bubble_model_delegate_.get();
}

content::WebContents* SimpleWebViewDialog::GetActiveWebContents() const {
  return web_view_->web_contents();
}

void SimpleWebViewDialog::HandleCommandWithDisposition(
    int id,
    ui::mojom::WindowOpenDisposition,
    base::TimeTicks) {
  WebContents* web_contents = web_view_->web_contents();
  switch (id) {
    case IDC_BACK:
      if (web_contents->GetController().CanGoBack()) {
        location_bar_->Revert();
        web_contents->GetController().GoBack();
      }
      break;
    case IDC_FORWARD:
      if (web_contents->GetController().CanGoForward()) {
        location_bar_->Revert();
        web_contents->GetController().GoForward();
      }
      break;
    case IDC_STOP:
      web_contents->Stop();
      break;
    case IDC_RELOAD:
    // Always reload bypassing cache.
    case IDC_RELOAD_BYPASSING_CACHE:
    case IDC_RELOAD_CLEARING_CACHE:
      location_bar_->Revert();
      web_contents->GetController().Reload(content::ReloadType::BYPASSING_CACHE,
                                           true);
      break;
    default:
      NOTREACHED();
  }
}

void SimpleWebViewDialog::LoadImages() {
  const ui::ThemeProvider* tp = GetThemeProvider();

  auto set_image_model = [=](views::ImageButton* button,
                             views::Button::ButtonState state, int idr) {
    gfx::ImageSkia* image = tp->GetImageSkiaNamed(idr);
    button->SetImageModel(state, image ? ui::ImageModel::FromImageSkia(*image)
                                       : ui::ImageModel());
  };

  set_image_model(back_, views::Button::STATE_NORMAL, IDR_BACK);
  set_image_model(back_, views::Button::STATE_HOVERED, IDR_BACK_H);
  set_image_model(back_, views::Button::STATE_PRESSED, IDR_BACK_P);
  set_image_model(back_, views::Button::STATE_DISABLED, IDR_BACK_D);

  set_image_model(forward_, views::Button::STATE_NORMAL, IDR_FORWARD);
  set_image_model(forward_, views::Button::STATE_HOVERED, IDR_FORWARD_H);
  set_image_model(forward_, views::Button::STATE_PRESSED, IDR_FORWARD_P);
  set_image_model(forward_, views::Button::STATE_DISABLED, IDR_FORWARD_D);
}

void SimpleWebViewDialog::UpdateButtons() {
  content::NavigationController& navigation_controller =
      web_view_->web_contents()->GetController();
  back_->SetEnabled(navigation_controller.CanGoBack());
  forward_->SetEnabled(navigation_controller.CanGoForward());
}

void SimpleWebViewDialog::UpdateReload(bool is_loading, bool force) {
  if (reload_) {
    reload_->ChangeMode(
        is_loading ? ReloadButton::Mode::kStop : ReloadButton::Mode::kReload,
        force);
  }
}

web_modal::WebContentsModalDialogHost*
SimpleWebViewDialog::GetWebContentsModalDialogHost(
    content::WebContents* web_contents) {
  return this;
}

gfx::NativeView SimpleWebViewDialog::GetHostView() const {
  return GetWidget()->GetNativeView();
}

gfx::Point SimpleWebViewDialog::GetDialogPosition(const gfx::Size& size) {
  views::View* host = web_view_ ? static_cast<views::View*>(web_view_) : this;
  const gfx::Size& host_size = host->size();
  gfx::Point position(host_size.width() / 2 - size.width() / 2,
                      host_size.height() / 2 - size.height() / 2);
  views::View::ConvertPointToWidget(host, &position);
  return position;
}

gfx::Size SimpleWebViewDialog::GetMaximumDialogSize() {
  return web_view_ ? web_view_->size() : size();
}

void SimpleWebViewDialog::AddObserver(
    web_modal::ModalDialogHostObserver* observer) {
  observers_.AddObserver(observer);
}

void SimpleWebViewDialog::RemoveObserver(
    web_modal::ModalDialogHostObserver* observer) {
  observers_.RemoveObserver(observer);
}

void SimpleWebViewDialog::NotifyPositionRequiresUpdate() {
  for (auto& observer : observers_) {
    observer.OnPositionRequiresUpdate();
  }
}

BEGIN_METADATA(SimpleWebViewDialog)
END_METADATA
