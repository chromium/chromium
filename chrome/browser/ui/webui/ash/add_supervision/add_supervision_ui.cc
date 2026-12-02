// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/ash/add_supervision/add_supervision_ui.h"

#include <memory>
#include <utility>

#include "ash/constants/webui_url_constants.h"
#include "ash/strings/grit/ash_strings.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/system/sys_info.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/ash/add_supervision/add_supervision.mojom.h"
#include "chrome/browser/ui/webui/ash/add_supervision/add_supervision_handler_utils.h"
#include "chrome/browser/ui/webui/ash/add_supervision/add_supervision_metrics_recorder.h"
#include "chrome/browser/ui/webui/ash/add_supervision/confirm_signout_dialog.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/grit/add_supervision_resources.h"
#include "chrome/grit/add_supervision_resources_map.h"
#include "chrome/grit/supervision_resources.h"
#include "chrome/grit/supervision_resources_map.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/browser_context_helper/browser_context_helper.h"
#include "chromeos/ash/components/signin/identity_manager_provider.h"
#include "chromeos/ash/components/supervised_user/supervised_user_service_provider.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/google/core/common/google_util.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/supervised_user/core/browser/supervised_user_service.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/ui_base_types.mojom-shared.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/resources/grit/ui_resources.h"
#include "ui/web_dialogs/web_dialog_delegate.h"
#include "ui/webui/webui_util.h"

namespace ash {

namespace {

constexpr int kDialogHeightPx = 608;
constexpr int kDialogWidthPx = 768;

// Shows the dialog indicating that user has to sign out if supervision has been
// enabled for their account.  Returns a boolean indicating whether the
// ConfirmSignoutDialog is being shown.
bool MaybeShowConfirmSignoutDialog() {
  if (EnrollmentCompleted()) {
    ConfirmSignoutDialog::Show();
    return true;
  }
  return false;
}

const char kAddSupervisionDefaultURL[] =
    "https://families.google.com/supervision/setup";
const char kAddSupervisionFlowType[] = "1";
const char kAddSupervisionSwitch[] = "add-supervision-url";

}  // namespace

// AddSupervisionDialog implementations.

// static
void AddSupervisionDialog::Show() {
  // Get the system singleton instance of the AddSupervisionDialog.
  SystemWebDialogDelegate* current_instance = GetInstance();
  if (current_instance) {
    // Focus the dialog if it is already there.  Currently, this is
    // effectively a no-op, since the dialog is system-modal, but
    // it's here nonethless so that if the dialog becomes non-modal
    // at some point, the correct focus behavior occurs.
    current_instance->Focus();
    return;
  }
  // Note:  |current_instance|'s memory is freed when
  // SystemWebDialogDelegate::OnDialogClosed() is called.
  current_instance = new AddSupervisionDialog();

  // TODO(crbug.com/278643115): Take the account_id from the callers.
  const auto* primary_session =
      session_manager::SessionManager::Get()->GetPrimarySession();
  CHECK(primary_session);
  current_instance->ShowSystemDialogForBrowserContext(
      BrowserContextHelper::Get()->GetBrowserContextByAccountId(
          primary_session->account_id()));

  // Record UMA metric that user has initiated the Add Supervision process.
  AddSupervisionMetricsRecorder::GetInstance()->RecordAddSupervisionEnrollment(
      AddSupervisionMetricsRecorder::EnrollmentState::kInitiated);
}

// static
AddSupervisionDialog* AddSupervisionDialog::GetInstance() {
  return static_cast<AddSupervisionDialog*>(
      SystemWebDialogDelegate::FindInstance(ash::kChromeUIAddSupervisionURL));
}

// static
void AddSupervisionDialog::Close() {
  SystemWebDialogDelegate* current_instance = GetInstance();
  if (current_instance) {
    current_instance->Close();
  }
}

// static
void AddSupervisionDialog::SetCloseOnEscape(bool enabled) {
  AddSupervisionDialog* current_instance = GetInstance();
  if (current_instance) {
    current_instance->should_close_on_escape_ = enabled;
  }
}

void AddSupervisionDialog::CloseNowForTesting() {
  SystemWebDialogDelegate* current_instance = GetInstance();
  if (current_instance) {
    DCHECK(dialog_window()) << "No dialog window instance currently set.";
    views::Widget::GetWidgetForNativeWindow(dialog_window())->CloseNow();
  }
}

ui::mojom::ModalType AddSupervisionDialog::GetDialogModalType() const {
  return ui::mojom::ModalType::kWindow;
}

void AddSupervisionDialog::GetDialogSize(gfx::Size* size) const {
  size->SetSize(kDialogWidthPx, kDialogHeightPx);
}

bool AddSupervisionDialog::OnDialogCloseRequested() {
  bool showing_confirm_dialog = MaybeShowConfirmSignoutDialog();
  return !showing_confirm_dialog;
}

void AddSupervisionDialog::OnDialogWillClose() {
  // Record UMA metric that user has closed the Add Supervision dialog.
  AddSupervisionMetricsRecorder::GetInstance()->RecordAddSupervisionEnrollment(
      AddSupervisionMetricsRecorder::EnrollmentState::kClosed);
}

bool AddSupervisionDialog::ShouldCloseDialogOnEscape() const {
  return should_close_on_escape_;
}

bool AddSupervisionDialog::ShouldShowDialogTitle() const {
  return false;
}

AddSupervisionDialog::AddSupervisionDialog()
    : SystemWebDialogDelegate(
          GURL(ash::kChromeUIAddSupervisionURL),
          l10n_util::GetStringUTF16(IDS_ADD_SUPERVISION_PAGE_TITLE)) {}

AddSupervisionDialog::~AddSupervisionDialog() = default;

AddSupervisionUIConfig::AddSupervisionUIConfig(
    const ApplicationLocaleStorage* application_locale_storage)
    : WebUIConfig(content::kChromeUIScheme, ash::kChromeUIAddSupervisionHost),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)) {}

AddSupervisionUIConfig::~AddSupervisionUIConfig() = default;

std::unique_ptr<content::WebUIController>
AddSupervisionUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                              const GURL& url) {
  return std::make_unique<AddSupervisionUI>(
      web_ui, application_locale_storage_->GetTag());
}

// AddSupervisionUI implementations.

AddSupervisionUI::AddSupervisionUI(content::WebUI* web_ui,
                                   const base::i18n::LanguageTag& app_locale)
    : ui::MojoWebUIController(web_ui) {
  // Set up the basic page framework.
  SetUpResources(app_locale);
}

WEB_UI_CONTROLLER_TYPE_IMPL(AddSupervisionUI)

AddSupervisionUI::~AddSupervisionUI() = default;

// AddSupervisionHandler::Delegate:
bool AddSupervisionUI::CloseDialog() {
  bool showing_confirm_dialog = MaybeShowConfirmSignoutDialog();
  if (!showing_confirm_dialog) {
    // We aren't showing the confirm dialog, so close the AddSupervisionDialog.
    AddSupervisionDialog::Close();
  }
  return !showing_confirm_dialog;
}

// AddSupervisionHandler::Delegate:
void AddSupervisionUI::SetCloseOnEscape(bool enabled) {
  AddSupervisionDialog::SetCloseOnEscape(enabled);
}

void AddSupervisionUI::BindInterface(
    mojo::PendingReceiver<add_supervision::mojom::AddSupervisionHandler>
        receiver) {
  const AccountId& account_id =
      CHECK_DEREF(AnnotatedAccountId::Get(Profile::FromWebUI(web_ui())));
  signin::IdentityManager* identity_manager =
      IdentityManagerProvider::Get().Find(account_id);
  supervised_user::SupervisedUserService* supervised_user_service =
      SupervisedUserServiceProvider::Get().Find(account_id);
  apps::AppService* app_service =
      apps::AppServiceRegistry::Get()->Find(account_id);

  mojo_api_handler_ = std::make_unique<AddSupervisionHandler>(
      std::move(receiver), web_ui(), identity_manager, supervised_user_service,
      app_service, this);
}

void AddSupervisionUI::SetUpResources(
    const base::i18n::LanguageTag& app_locale) {
  Profile* profile = Profile::FromWebUI(web_ui());
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, ash::kChromeUIAddSupervisionHost);
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
  webui::EnableTrustedTypesCSP(source);

  // Initialize supervision URL from the command-line arguments (if provided).
  supervision_url_ = GetAddSupervisionURL();
  if (!allow_non_google_url_for_tests_) {
    CHECK(supervision_url_.DomainIs("google.com"), base::NotFatalUntil::M162);
  }

  source->EnableReplaceI18nInJS();

  // Forward data to the WebUI.
  source->AddResourcePaths(kAddSupervisionResources);
  source->AddResourcePaths(kSupervisionResources);

  static constexpr webui::LocalizedString kLocalizedStrings[] = {
      {"pageTitle", IDS_ADD_SUPERVISION_PAGE_TITLE},
      {"webviewLoadingMessage", IDS_ADD_SUPERVISION_WEBVIEW_LOADING_MESSAGE},
      {"supervisedUserErrorDescription", IDS_SUPERVISED_USER_ERROR_DESCRIPTION},
      {"supervisedUserErrorTitle", IDS_SUPERVISED_USER_ERROR_TITLE},
      {"supervisedUserOfflineDescription",
       IDS_SUPERVISED_USER_OFFLINE_DESCRIPTION},
      {"supervisedUserOfflineTitle", IDS_SUPERVISED_USER_OFFLINE_TITLE},
  };
  source->AddLocalizedStrings(kLocalizedStrings);

  source->UseStringsJs();
  source->SetDefaultResource(IDR_ADD_SUPERVISION_ADD_SUPERVISION_HTML);
  source->AddString("webviewUrl", supervision_url_.spec());
  source->AddString("eventOriginFilter",
                    supervision_url_.DeprecatedGetOriginAsURL().spec());
  source->AddString("platformVersion", base::SysInfo::OperatingSystemVersion());
  source->AddString("flowType", kAddSupervisionFlowType);

  // Forward the browser language code.
  source->AddString("languageCode",
                    google_util::GetGoogleLocale(app_locale).tag_string());
}

// Returns the URL of the Add Supervision flow from the command-line switch,
// or the default value if it's not defined.
GURL AddSupervisionUI::GetAddSupervisionURL() {
  std::string url;
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(kAddSupervisionSwitch)) {
    url = command_line->GetSwitchValueASCII(kAddSupervisionSwitch);
    // The URL should only be set on the command line for testing purposes,
    // which may include pointing to a non-google URL (i.e. http://localhost/).
    // Therefore, we allow non-Google URLs in this instance.
    allow_non_google_url_for_tests_ = true;
  } else {
    url = kAddSupervisionDefaultURL;
  }
  const GURL result(url);
  DCHECK(result.is_valid()) << "Invalid URL \"" << url << "\" for switch \""
                            << kAddSupervisionSwitch << "\"";
  return result;
}

}  // namespace ash
