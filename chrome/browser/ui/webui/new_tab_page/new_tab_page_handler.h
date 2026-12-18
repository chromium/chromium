// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_NEW_TAB_PAGE_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_NEW_TAB_PAGE_HANDLER_H_

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/new_tab_page/microsoft_auth/microsoft_auth_service.h"
#include "chrome/browser/new_tab_page/microsoft_auth/microsoft_auth_service_observer.h"
#include "chrome/browser/new_tab_page/modules/new_tab_page_modules.h"
#include "chrome/browser/search/background/ntp_custom_background_service.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_observer.h"
#include "chrome/browser/ui/search/ntp_user_data_logger.h"
#include "chrome/browser/ui/views/new_tab_footer/footer_controller_observer.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page.mojom.h"
#include "chrome/common/search/ntp_logging_events.h"
#include "components/ntp_tiles/tile_type.h"
#include "components/optimization_guide/core/model_execution/settings_enabled_observer.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/search_provider_logos/logo_common.h"
#include "components/segmentation_platform/public/result.h"
#include "components/themes/ntp_background_service_observer.h"
#include "components/themes/ntp_custom_background_service_observer.h"
#include "components/user_education/common/feature_promo/feature_promo_controller.h"
#include "components/user_education/common/feature_promo/feature_promo_result.h"
#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/native_theme_observer.h"

class GURL;
class OptimizationGuideKeyedService;
class Profile;
class MicrosoftAuthService;
class NTPUserDataLogger;
class NewTabPageFeaturePromoHelper;

namespace base {
struct Feature;
}  // namespace base

namespace content {
class WebContents;
}  // namespace content

namespace new_tab_footer {
class NewTabFooterController;
}

namespace search_provider_logos {
class LogoService;
}  // namespace search_provider_logos

namespace segmentation_platform {
class SegmentationPlatformService;
}  // namespace segmentation_platform

namespace syncer {
class SyncService;
}  // namespace syncer

namespace ui {
class ThemeProvider;
}  // namespace ui

class NewTabPageHandler : public new_tab_page::mojom::PageHandler,
                          public ui::NativeThemeObserver,
                          public ThemeServiceObserver,
                          public NtpCustomBackgroundServiceObserver,
                          public optimization_guide::SettingsEnabledObserver,
                          public MicrosoftAuthServiceObserver,
                          public new_tab_footer::NewTabFooterControllerObserver
#if BUILDFLAG(IS_ANDROID)
    ,
                          public content::WebContentsObserver
#endif  // BUILDFLAG(IS_ANDROID)
{
 public:
  NewTabPageHandler(mojo::PendingReceiver<new_tab_page::mojom::PageHandler>
                        pending_page_handler,
                    mojo::PendingRemote<new_tab_page::mojom::Page> pending_page,
                    Profile* profile,
                    NtpCustomBackgroundService* ntp_custom_background_service,
                    ThemeService* theme_service,
                    search_provider_logos::LogoService* logo_service,
                    syncer::SyncService* sync_service,
                    segmentation_platform::SegmentationPlatformService*
                        segmentation_platform_service,
                    content::WebContents* web_contents,
                    const std::vector<ntp::ModuleIdDetail>* module_id_details);

  NewTabPageHandler(const NewTabPageHandler&) = delete;
  NewTabPageHandler& operator=(const NewTabPageHandler&) = delete;

  ~NewTabPageHandler() override;

  // Returns the element identifiers that New Tab Page help bubbles can anchor
  // to. Hosts register these with the page's TrackedElementHandler.
  static std::vector<ui::ElementIdentifier> GetTrackedElementIds();

  // Histograms being recorded when a module is dismissed.
  static const char kModuleDismissedHistogram[];
  // Histograms being recorded when auto removal/undo event is triggered.
  static const char kModuleAutoRemovalHistogram[];
  static const char kModuleAutoRemovalUndoneHistogram[];
  // Histograms being recorded when a module is automatically removed or undone.
  static const char kModuleAutoRemovalModuleIdHistogram[];
  static const char kModuleAutoRemovalUndoneModuleIdHistogram[];

  static void RegisterProfilePrefs(PrefRegistrySimple* registry);

  // This method should be called before the tab is deleted.
  void TabWillDelete();

  // Called when a child page wants to bind its interface in `page_`, so they
  // can communicate via Mojo.
  void ConnectToParentDocument(
      mojo::PendingRemote<new_tab_page::mojom::MicrosoftAuthUntrustedDocument>
          child_untrusted_document_remote);

  // new_tab_page::mojom::PageHandler:
  void SetMostVisitedSettings(ntp_tiles::TileType type, bool visible) override;
  void GetMostVisitedSettings(GetMostVisitedSettingsCallback callback) override;
  void GetDoodle(GetDoodleCallback callback) override;
  void OnDismissModule(const std::string& module_id) override;
  void SetModulesVisible(bool visible) override;
  void SetModulesDisabled(const std::vector<std::string>& module_ids,
                          bool disabled,
                          bool is_user_action) override;
  void UpdateDisabledModules() override;
  void UpdateFooterVisibility() override;
  void OnModulesLoadedWithData(
      const std::vector<std::string>& module_ids) override;
  void OnModuleUsed(const std::string& module_id) override;
  void GetModulesIdNames(GetModulesIdNamesCallback callback) override;
  void GetModulesEligibleForRemoval(
      GetModulesEligibleForRemovalCallback callback) override;
  void SetModulesOrder(const std::vector<std::string>& module_ids) override;
  void GetModulesOrder(GetModulesOrderCallback callback) override;
  void UpdateModulesLoadable() override;
  void OnAppRendered(double time) override;
  void OnOneGoogleBarRendered(double time) override;
  void OnCustomizeDialogAction(
      new_tab_page::mojom::CustomizeDialogAction action) override;
  void OnDoodleImageClicked(new_tab_page::mojom::DoodleImageType type,
                            const std::optional<GURL>& log_url) override;
  void OnDoodleImageRendered(new_tab_page::mojom::DoodleImageType type,
                             double time,
                             const GURL& log_url,
                             OnDoodleImageRenderedCallback callback) override;
  void OnDoodleShared(new_tab_page::mojom::DoodleShareChannel channel,
                      const std::string& doodle_id,
                      const std::optional<std::string>& share_id) override;
  void IncrementComposeButtonShownCount() override;
  void MaybeTriggerAutomaticCustomizeChromePromo() override;
  void CanShowRealboxContextMenuAnimation(
      CanShowRealboxContextMenuAnimationCallback callback) override;
  void RecordRealboxContextMenuAnimationImpression(bool shown) override;
  void OnContextualSearchIPHEngaged() override;

 private:
#if BUILDFLAG(IS_ANDROID)
  // content::WebContentsObserver:
  void OnColorProviderChanged() override;
#endif  // BUILDFLAG(IS_ANDROID)

  // ui::NativeThemeObserver:
  void OnNativeThemeUpdated(ui::NativeTheme* observed_theme) override;

  // ThemeServiceObserver:
  void OnThemeChanged() override;

  // NtpCustomBackgroundServiceObserver:
  void OnCustomBackgroundImageUpdated() override;

  // SettingsEnabledObserver:
  void OnChangeInFeatureCurrentlyEnabledState(bool is_now_enabled) override;

  // MicrosoftAuthServiceObserver:
  void OnAuthStateUpdated() override;

  // new_tab_footer::NewTabFooterControllerObserver:
  void OnFooterVisibilityUpdated(bool visible) override;

  void OnLogoAvailable(
      GetDoodleCallback callback,
      search_provider_logos::LogoCallbackReason type,
      const std::optional<search_provider_logos::EncodedLogo>& logo);

  // Called when the embedding BrowserWindowInterface has changed.
  void OnBrowserWindowInterfaceChanged();

  void LogEvent(NTPLoggingEventType event);
  void LogEvent(NTPLoggingEventType event, base::TimeDelta delta);

  using OnFetchResultCallback =
      base::OnceCallback<void(bool success, std::optional<std::string> body)>;
  void Fetch(const GURL& url, OnFetchResultCallback on_result);
  void OnFetchResult(const network::SimpleURLLoader* loader,
                     OnFetchResultCallback on_result,
                     std::optional<std::string> body);
  void OnLogFetchResult(OnDoodleImageRenderedCallback callback,
                        bool success,
                        std::optional<std::string> body);

  ntp_tiles::TileType GetTileType() const;
  bool IsShortcutsVisible() const;
  void MaybeLaunchInteractionSurvey(std::string_view interaction,
                                    const std::string& module_id,
                                    int delay_time_ms = 0);
#if !BUILDFLAG(IS_ANDROID)
  void MaybeShowWebstoreToast();
#endif  // !BUILDFLAG(IS_ANDROID)

  void RecordModuleInteraction(const std::string& module_id);

  void IncrementDictPrefKeyCount(const std::string& pref_name,
                                 const std::string& key);

// TODO(b/502297163): Implement for Android.
#if !BUILDFLAG(IS_ANDROID)
  // Returns a HaTS trigger id associated with the given combination of user
  // interaction and module id if one exists, or nullptr otherwise to indicate
  // that there is no configured survey trigger id for such combination. The
  // valid interaction names are defined in `kModuleInteractionNames`. The valid
  // module id strings are listed in `ntp::MakeModuleIdNames`.
  const std::string& GetSurveyTriggerIdForModuleAndInteraction(
      std::string_view interaction,
      const std::string& module_id);
#endif

  void SetModuleHidden(const std::string& module_id, bool hidden);

  // Returns a list of module ids that are eligible for removal, which is
  // determined the module staleness and the staleness threshold.
  std::vector<std::string> GetModulesEligibleForRemoval() const;
  void SetStaleModulesDisabled(const std::vector<std::string>& module_ids,
                               bool disabled);

// TODO(b/502297163): Implement for Android.
#if !BUILDFLAG(IS_ANDROID)
  // Returns whether `element` is a WebUI tracked element owned by
  // `web_contents_`. Returns false when `element` is null.
  bool IsElementInWebContents(const ui::TrackedElement* element) const;
  // Attempts to show `iph_feature` when `element` belongs to `web_contents_`.
  // No-op when `element` is null.
  void TryShowTrackedElementIPH(const base::Feature& iph_feature,
                                ui::TrackedElement* element);
  // Attempts to show the widget presets IPH for `element` when eligible. No-op
  // when `element` is null.
  void TryShowWidgetPresetsIPH(ui::TrackedElement* element);
  // Records feature usage and closes the widget presets IPH when `element` is
  // activated in `web_contents_`. No-op when `element` is null.
  void OnWidgetPresetsChipActivated(ui::TrackedElement* element);
#endif

  // Synchronizes Microsoft module enablement with their current authentication
  // state. The return value indicates whether the modules should be considered
  // loadable.
  bool SyncMicrosoftModulesWithAuth();

  NTPUserDataLogger logger_;
  base::ScopedObservation<ThemeService, ThemeServiceObserver>
      theme_service_observation_{this};
  base::ScopedObservation<MicrosoftAuthService, MicrosoftAuthServiceObserver>
      microsoft_auth_service_observation_{this};
#if !BUILDFLAG(IS_ANDROID)
  base::ScopedObservation<new_tab_footer::NewTabFooterController,
                          new_tab_footer::NewTabFooterControllerObserver>
      footer_controller_observation_{this};
#endif

  raw_ptr<NtpCustomBackgroundService> const ntp_custom_background_service_;
  raw_ptr<search_provider_logos::LogoService> const logo_service_;
  raw_ptr<const ui::ThemeProvider> const theme_provider_;
  raw_ptr<ThemeService> const theme_service_;
  raw_ptr<syncer::SyncService> const sync_service_;
  raw_ptr<segmentation_platform::SegmentationPlatformService> const
      segmentation_platform_service_;
  GURL last_blocklisted_;
  std::optional<base::TimeTicks> one_google_bar_load_start_time_;
  raw_ptr<Profile> const profile_;
  raw_ptr<content::WebContents> const web_contents_;
  std::unique_ptr<NewTabPageFeaturePromoHelper> feature_promo_helper_;
  raw_ptr<const std::vector<ntp::ModuleIdDetail>> const module_id_details_;
  std::unordered_map<const network::SimpleURLLoader*,
                     std::unique_ptr<network::SimpleURLLoader>>
      loader_map_;
  PrefChangeRegistrar pref_change_registrar_;
  PrefChangeRegistrar local_state_pref_change_registrar_;
  raw_ptr<MicrosoftAuthService> const microsoft_auth_service_;
  raw_ptr<OptimizationGuideKeyedService> optimization_guide_keyed_service_ =
      nullptr;
  base::ScopedObservation<ui::NativeTheme, ui::NativeThemeObserver>
      native_theme_observation_{this};
  base::ScopedObservation<NtpCustomBackgroundService,
                          NtpCustomBackgroundServiceObserver>
      ntp_custom_background_service_observation_{this};
// TODO(b/502297163): Implement for Android.
#if !BUILDFLAG(IS_ANDROID)
  base::DictValue interaction_module_id_trigger_dict_;
#endif
  // Notifies this when the browser window context changes.
  base::CallbackListSubscription browser_window_changed_subscription_;
  // Triggered when the searchbox's contextual menu entrypoint is displayed.
  base::CallbackListSubscription searchbox_shown_subscription_;
#if !BUILDFLAG(IS_ANDROID)
  // Triggered when the widget presets chip is displayed or activated.
  base::CallbackListSubscription widget_presets_chip_shown_subscription_;
  base::CallbackListSubscription widget_presets_chip_activated_subscription_;
#endif
#if BUILDFLAG(IS_ANDROID)
  // Caches the last Theme sent to `page_` to suppress duplicate `SetTheme()`
  // IPCs when a theme or OS change triggers both `OnColorProviderChanged()` and
  // `OnThemeChanged()` / `OnNativeThemeUpdated()`.
  new_tab_page::mojom::ThemePtr last_theme_;
#endif  // BUILDFLAG(IS_ANDROID)

  // These are located at the end of the list of member variables to ensure the
  // WebUI page is disconnected before other members are destroyed.
  mojo::Remote<new_tab_page::mojom::Page> page_;
  mojo::Receiver<new_tab_page::mojom::PageHandler> receiver_;

  base::WeakPtrFactory<NewTabPageHandler> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_NEW_TAB_PAGE_HANDLER_H_
