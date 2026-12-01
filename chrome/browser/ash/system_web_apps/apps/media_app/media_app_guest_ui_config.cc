// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ash/system_web_apps/apps/media_app/media_app_guest_ui_config.h"

#include <memory>

#include "ash/constants/ash_features.h"
#include "ash/constants/ash_pref_names.h"
#include "ash/constants/chrome_pref_names.h"
#include "ash/webui/media_app_ui/url_constants.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/i18n/language_tag.h"
#include "base/memory/raw_ref.h"
#include "base/version.h"
#include "chrome/browser/accessibility/media_app/ax_media_app_service_factory.h"
#include "chrome/browser/ash/app_list/arc/arc_app_utils.h"
#include "chrome/browser/ash/mahi/media_app/mahi_media_app_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/components/channel/channel_info.h"
#include "chromeos/ash/components/search_engines/template_url_service_provider.h"
#include "chromeos/ash/components/signin/identity_manager_provider.h"
#include "chromeos/ash/components/specialized_features/feature_access_checker.h"
#include "chromeos/ash/experiences/arc/app/arc_app_constants.h"
#include "chromeos/components/mahi/public/cpp/mahi_manager.h"
#include "components/account_id/account_id.h"
#include "components/application_locale_storage/application_locale_storage.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/search_engines/template_url_service.h"
#include "components/services/app_service/public/cpp/app_registry_cache.h"
#include "components/services/app_service/public/cpp/app_service.h"
#include "components/services/app_service/public/cpp/app_service_registry.h"
#include "components/services/app_service/public/cpp/app_update.h"
#include "components/services/app_service/public/cpp/types_util.h"
#include "components/variations/service/variations_service.h"
#include "components/version_info/channel.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/common/url_constants.h"

namespace {

bool PhotosIntegrationSupported(const apps::AppUpdate& update) {
  constexpr char kMinPhotosVersion[] = "6.12";
  if (!apps_util::IsInstalled(update.Readiness())) {
    return false;
  }

  auto photos_version = base::Version(update.Version());
  if (!photos_version.IsValid()) {
    // There are two reasons why a version string from Photos will be "invalid",
    // i.e. cannot be parsed into a concatenation of numbers and dots:
    // 1. The version string is "DEVELOPMENT", which is used by Photos engineers
    // for unreleased builds, or
    // 2. The version is suffixed with e.g. "-dogfood" or "-release", which is
    // the new standard for Photos version strings.
    // Version suffixes (2) were introduced a few months after version 6.12 was
    // released, so we can conclude "invalid" strings are post-6.12 and
    // therefore are supported for the Media App <-> Photos integration. It is
    // safer to assume "invalid" versions are supported rather than implementing
    // special handling of them to e.g. strip suffixes since there are no
    // guarantees the version strings won't change again in the future.
    return true;
  }

  return photos_version >= base::Version(kMinPhotosVersion);
}

bool IsLensInGalleryEnabled(const AccountId& account_id,
                            PrefService* pref_service) {
  if (!pref_service->GetBoolean(ash::prefs::kMediaAppLensEnabled)) {
    return false;
  }

  const TemplateURLService* service =
      ash::TemplateURLServiceProvider::Get().Find(account_id);
  if (!service) {
    return false;
  }
  const TemplateURL* default_url = service->GetDefaultSearchProvider();
  return default_url &&
         default_url->url_ref().HasGoogleBaseURLs(service->search_terms_data());
}

}  // namespace

ChromeMediaAppGuestUIDelegate::ChromeMediaAppGuestUIDelegate(
    const ApplicationLocaleStorage* application_locale_storage)
    : application_locale_storage_(CHECK_DEREF(application_locale_storage)) {}

ChromeMediaAppGuestUIDelegate::~ChromeMediaAppGuestUIDelegate() = default;

void ChromeMediaAppGuestUIDelegate::RegisterProfilePrefs(
    PrefRegistrySimple* registry) {
  registry->RegisterBooleanPref(ash::prefs::kMediaAppLensEnabled, true);
}

void ChromeMediaAppGuestUIDelegate::PopulateLoadTimeData(
    content::WebUI* web_ui,
    content::WebUIDataSource* source) {
  Profile* profile = Profile::FromWebUI(web_ui);
  PrefService* pref_service = profile->GetPrefs();
  // Guest sessions substitute their off-the-record profile for the original
  // everywhere, including here, but the AccountId is only ever annotated on
  // the original profile (per crbug.com/546860700 review) -- unwrap to it
  // before looking up the annotation.
  const AccountId& account_id =
      CHECK_DEREF(ash::AnnotatedAccountId::Get(profile->GetOriginalProfile()));
  apps::AppRegistryCache& app_registry_cache =
      CHECK_DEREF(apps::AppServiceRegistry::Get()->Find(account_id))
          .AppRegistryCache();

  bool photos_integration_supported = false;
  app_registry_cache.ForOneApp(
      arc::kGooglePhotosAppId,
      [&photos_integration_supported](const apps::AppUpdate& update) {
        photos_integration_supported = PhotosIntegrationSupported(update);
      });

  source->AddString("appLocale",
                    application_locale_storage_->GetTag().tag_string());

  source->AddBoolean("mantisExpandBackground",
                     base::FeatureList::IsEnabled(
                         ash::features::kMediaAppImageMantisExpandBackground));
  source->AddBoolean("mantisRemoveBackground",
                     base::FeatureList::IsEnabled(
                         ash::features::kMediaAppImageMantisRemoveBackground));
  source->AddBoolean("mantisReimagine",
                     base::FeatureList::IsEnabled(
                         ash::features::kMediaAppImageMantisReimagine));
  source->AddBoolean(
      "mantisErase",
      base::FeatureList::IsEnabled(ash::features::kMediaAppImageMantisErase));
  source->AddBoolean("mantisMakeASticker",
                     base::FeatureList::IsEnabled(
                         ash::features::kMediaAppImageMantisMakeASticker));

  source->AddBoolean("lensInGallery",
                     IsLensInGalleryEnabled(account_id, pref_service));
  source->AddBoolean(
      "pdfReadonly",
      !pref_service->GetBoolean(ash::chrome_prefs::kPdfAnnotationsEnabled));
  version_info::Channel channel = ash::GetChannel();
  source->AddBoolean("colorThemes", true);
  source->AddBoolean("photosAvailableForImage", photos_integration_supported);
  source->AddBoolean("photosAvailableForVideo", photos_integration_supported);

  // If true and the Mahi message pipe is connected (see
  // `CreateAndBindMahiUntrustedService` below), shows the entry point for Mahi
  // when the user triggers the right click context menu.
  source->AddBoolean("pdfMahi", true);

  source->AddBoolean(
      "mantisInGallery",
      base::FeatureList::IsEnabled(ash::features::kMediaAppImageMantis));

  source->AddBoolean("flagsMenu", channel != version_info::Channel::BETA &&
                                      channel != version_info::Channel::STABLE);
  source->AddBoolean("isDevChannel", channel == version_info::Channel::DEV);
  source->AddString("mantisModel",
                    ash::features::kMediaAppImageMantisModelParams.GetName(
                        ash::features::kMediaAppImageMantisModelParams.Get()));
}

std::unique_ptr<specialized_features::FeatureAccessChecker>
ChromeMediaAppGuestUIDelegate::GetFeatureAccessChecker(
    variations::VariationsService* variations_service,
    specialized_features::FeatureAccessConfig config,
    content::WebUI* web_ui) const {
  Profile* profile = Profile::FromWebUI(web_ui);
  // See the comment on the account_id lookup in PopulateLoadTimeData() above:
  // guest sessions substitute their off-the-record profile here too, but the
  // AccountId is only annotated on the original profile.
  return std::make_unique<specialized_features::FeatureAccessChecker>(
      variations_service, profile->GetPrefs(),
      ash::IdentityManagerProvider::Get().Find(CHECK_DEREF(
          ash::AnnotatedAccountId::Get(profile->GetOriginalProfile()))),
      std::move(config));
}

PrefService* ChromeMediaAppGuestUIDelegate::GetPrefService(
    content::WebUI* web_ui) {
  return Profile::FromWebUI(web_ui)->GetPrefs();
}

void ChromeMediaAppGuestUIDelegate::CreateAndBindOcrUntrustedService(
    content::BrowserContext& context,
    gfx::NativeWindow native_window,
    mojo::PendingReceiver<ash::media_app_ui::mojom::OcrUntrustedService>
        receiver,
    mojo::PendingRemote<ash::media_app_ui::mojom::OcrUntrustedPage> page) {
  ash::AXMediaAppServiceFactory::GetInstance()
      ->CreateAXMediaAppUntrustedService(context, native_window,
                                         std::move(receiver), std::move(page));
}

void ChromeMediaAppGuestUIDelegate::CreateAndBindMahiUntrustedService(
    mojo::PendingReceiver<ash::media_app_ui::mojom::MahiUntrustedService>
        receiver,
    mojo::PendingRemote<ash::media_app_ui::mojom::MahiUntrustedPage> page,
    const std::string& file_name,
    aura::Window* window) {
  if (chromeos::MahiManager::Get() &&
      chromeos::MahiManager::Get()->IsEnabled()) {
    ash::MahiMediaAppServiceFactory::GetInstance()
        ->CreateMahiMediaAppUntrustedService(
            std::move(receiver), std::move(page), file_name, window);
  }
}

MediaAppGuestUIConfig::MediaAppGuestUIConfig(
    const ApplicationLocaleStorage* application_locale_storage,
    variations::VariationsService* variations_service)
    : WebUIConfig(content::kChromeUIUntrustedScheme,
                  ash::kChromeUIMediaAppHost),
      application_locale_storage_(CHECK_DEREF(application_locale_storage)) {
  CHECK(variations_service);
  variations_service_observation_.Observe(variations_service);
}

MediaAppGuestUIConfig::~MediaAppGuestUIConfig() = default;

std::unique_ptr<content::WebUIController>
MediaAppGuestUIConfig::CreateWebUIController(content::WebUI* web_ui,
                                             const GURL& url) {
  variations::VariationsService* variations_service =
      variations_service_observation_.GetSource();
  CHECK(variations_service);
  auto delegate = std::make_unique<ChromeMediaAppGuestUIDelegate>(
      &application_locale_storage_.get());
  return std::make_unique<ash::MediaAppGuestUI>(variations_service, web_ui,
                                                std::move(delegate));
}

void MediaAppGuestUIConfig::OnVariationsServiceDestroyed() {
  // `VariationsService` is destroyed in `BrowserProcessImpl::StartTearDown()`,
  // before `AshWebUIConfigManager` unregisters this config in
  // `ChromeBrowserMainPartsAsh::PostMainMessageLoopRun()`.
  variations_service_observation_.Reset();
}
