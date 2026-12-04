// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/tab_picker/glic_tab_picker_ui.h"

#include <utility>

#include "base/feature_list.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/tab_picker/glic_tab_picker_page_handler.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/glic_tab_picker_resources.h"
#include "chrome/grit/glic_tab_picker_resources_map.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"
#include "extensions/common/extension_features.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "ui/webui/webui_util.h"

namespace glic {
namespace {

class GlicTabPickerDelegateHolder
    : public content::WebContentsUserData<GlicTabPickerDelegateHolder> {
 public:
  ~GlicTabPickerDelegateHolder() override = default;

  void set_delegate(base::WeakPtr<GlicTabPickerDelegate> delegate) {
    delegate_ = std::move(delegate);
  }

  base::WeakPtr<GlicTabPickerDelegate> delegate() const { return delegate_; }

 private:
  explicit GlicTabPickerDelegateHolder(content::WebContents* contents)
      : content::WebContentsUserData<GlicTabPickerDelegateHolder>(*contents) {}

  friend class content::WebContentsUserData<GlicTabPickerDelegateHolder>;
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  base::WeakPtr<GlicTabPickerDelegate> delegate_;
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(GlicTabPickerDelegateHolder);

}  // namespace

GlicTabPickerUIConfig::GlicTabPickerUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme,
                         chrome::kChromeUIGlicTabPickerHost) {}

GlicTabPickerUIConfig::~GlicTabPickerUIConfig() = default;

bool GlicTabPickerUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return profile && profile->IsRegularProfile() &&
         GlicEnabling::IsEnabledForProfile(profile) &&
         base::FeatureList::IsEnabled(
             extensions_features::kApiGlicPrivateTabSharing);
}

// static
void GlicTabPickerUI::SetDelegateForWebContents(
    content::WebContents* contents,
    base::WeakPtr<GlicTabPickerDelegate> delegate) {
  if (!contents) {
    return;
  }
  GlicTabPickerDelegateHolder::CreateForWebContents(contents);
  GlicTabPickerDelegateHolder::FromWebContents(contents)->set_delegate(
      std::move(delegate));
}

GlicTabPickerUI::GlicTabPickerUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui,
                              /*enable_chrome_send=*/false,
                              /*enable_chrome_histograms=*/true) {
  if (content::WebContents* contents = web_ui->GetWebContents()) {
    if (auto* holder = GlicTabPickerDelegateHolder::FromWebContents(contents)) {
      delegate_ = holder->delegate();
    }
  }

  Profile* profile = Profile::FromWebUI(web_ui);
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      profile, chrome::kChromeUIGlicTabPickerHost);

  webui::SetupWebUIDataSource(source, kGlicTabPickerResources,
                              IDR_GLIC_TAB_PICKER_GLIC_TAB_PICKER_HTML);

  content::URLDataSource::Add(
      profile, std::make_unique<FaviconSource>(
                   profile, chrome::FaviconUrlFormat::kFavicon2));
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));

  static constexpr webui::LocalizedString kStrings[] = {
      {"pageTitle", IDS_GLIC_TAB_PICKER_TITLE_DEFAULT},
      {"defaultHeading", IDS_GLIC_TAB_PICKER_TITLE_DEFAULT},
      {"openTabsAriaLabel", IDS_GLIC_TAB_PICKER_OPEN_TABS_ARIA_LABEL},
      {"searchPlaceholder", IDS_GLIC_TAB_PICKER_SEARCH_PLACEHOLDER},
      {"clearSearchLabel", IDS_GLIC_TAB_PICKER_CLEAR_SEARCH_ARIA_LABEL},
      {"currentWindowLabel", IDS_GLIC_TAB_PICKER_CURRENT_WINDOW_HEADING},
      {"otherWindowsLabel", IDS_GLIC_TAB_PICKER_OTHER_WINDOWS_HEADING},
      {"previewLabel", IDS_GLIC_TAB_PICKER_PREVIEW_HEADING},
      {"emptySearchTitle", IDS_GLIC_TAB_PICKER_EMPTY_SEARCH_TITLE},
      {"emptyTabsTitle", IDS_GLIC_TAB_PICKER_EMPTY_TABS_TITLE},
      {"previewEmptyHint", IDS_GLIC_TAB_PICKER_PREVIEW_EMPTY_HINT},
      {"defaultPrivacyNote", IDS_GLIC_TAB_PICKER_PRIVACY_NOTE_DEFAULT},
      {"cancelLabel", IDS_GLIC_TAB_PICKER_CANCEL_BUTTON},
  };
  source->AddLocalizedStrings(kStrings);
  source->AddString("shareLabel",
                    l10n_util::GetPluralStringFUTF16(
                        IDS_GLIC_TAB_PICKER_SHARE_WITH_COUNT_BUTTON, 0));
}

GlicTabPickerUI::~GlicTabPickerUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(GlicTabPickerUI)

void GlicTabPickerUI::Initialize(
    base::WeakPtr<GlicTabPickerDelegate> delegate) {
  delegate_ = std::move(delegate);
  SetDelegateForWebContents(web_ui()->GetWebContents(), delegate_);
  if (page_handler_) {
    page_handler_->SetDelegate(delegate_);
  }
}

void GlicTabPickerUI::BindInterface(
    mojo::PendingReceiver<tab_picker::mojom::PageHandlerFactory> receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void GlicTabPickerUI::CreatePageHandler(
    mojo::PendingRemote<tab_picker::mojom::Page> page,
    mojo::PendingReceiver<tab_picker::mojom::PageHandler> handler) {
  // Prevent repeated CreatePageHandler calls on the same factory pipe.
  page_factory_receiver_.reset();
  page_handler_ = std::make_unique<GlicTabPickerPageHandler>(
      Profile::FromWebUI(web_ui()), delegate_, std::move(page),
      std::move(handler));
}

}  // namespace glic
