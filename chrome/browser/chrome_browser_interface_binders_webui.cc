// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/chrome_browser_interface_binders_webui.h"

#include "base/feature_list.h"
#include "build/android_buildflags.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals.mojom.h"
#include "chrome/browser/browser_actuator/internals/browser_actuator_internals_ui.h"
#include "chrome/browser/chrome_browser_interface_binders.h"
#include "chrome/browser/chrome_browser_interface_binders_webui_parts.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_internals.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_toolbar.mojom.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_post_rearchitecture.h"
#include "chrome/browser/media/media_engagement_score_details.mojom.h"
#include "chrome/browser/optimization_guide/optimization_guide_internals_ui.h"
#include "chrome/browser/ui/webui/actor_internals/actor_internals_ui.h"
#include "chrome/browser/ui/webui/actor_task/shared/actor_task.mojom.h"
#include "chrome/browser/ui/webui/bluetooth_internals/bluetooth_internals.mojom.h"
#include "chrome/browser/ui/webui/bluetooth_internals/bluetooth_internals_ui.h"
#include "chrome/browser/ui/webui/chrome_urls/chrome_urls_ui.h"
#include "chrome/browser/ui/webui/connectors_internals/connectors_internals_ui.h"
#include "chrome/browser/ui/webui/content_settings/content_settings_internals.mojom.h"
#include "chrome/browser/ui/webui/content_settings/content_settings_ui.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom.h"
#include "chrome/browser/ui/webui/context_hub/context_hub_ui.h"
#include "chrome/browser/ui/webui/data_sharing_internals/data_sharing_internals_ui.h"
#include "chrome/browser/ui/webui/engagement/site_engagement_ui.h"
#include "chrome/browser/ui/webui/location_internals/location_internals.mojom.h"
#include "chrome/browser/ui/webui/location_internals/location_internals_ui.h"
#include "chrome/browser/ui/webui/media/media_engagement_ui.h"
#include "chrome/browser/ui/webui/omnibox_internals/aim_eligibility/aim_eligibility.mojom.h"
#include "chrome/browser/ui/webui/omnibox_internals/omnibox_internals.mojom.h"
#include "chrome/browser/ui/webui/omnibox_internals/omnibox_internals_ui.h"
#include "chrome/browser/ui/webui/policy/policy_ui.h"
#include "chrome/browser/ui/webui/segmentation_internals/segmentation_internals_ui.h"
#include "chrome/browser/ui/webui/subresource_filter/subresource_filter_internals_ui.h"
#include "chrome/browser/ui/webui/suggest_internals/suggest_internals.mojom.h"
#include "chrome/browser/ui/webui/suggest_internals/suggest_internals_ui.h"
#include "chrome/browser/ui/webui/usb_internals/usb_internals.mojom.h"
#include "chrome/browser/ui/webui/usb_internals/usb_internals_ui.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/public/mojom/actor_internals.mojom.h"
#include "components/commerce/content/browser/commerce_internals_ui.h"
#include "components/commerce/core/internals/mojom/commerce_internals.mojom.h"
#include "components/contextual_tasks/public/features.h"
#include "components/enterprise/connectors/connectors_internals.mojom.h"
#include "components/policy/core/common/features.h"
#include "components/site_engagement/core/mojom/site_engagement_details.mojom.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_ui_browser_interface_broker_registry.h"
#include "content/public/browser/web_ui_controller_interface_binder.h"
#include "mojo/public/cpp/bindings/binder_map.h"
#include "mojo/public/cpp/bindings/message.h"
#include "ui/webui/buildflags.h"
#include "ui/webui/color_change_listener/color_change_handler.h"
#include "ui/webui/resources/cr_components/color_change_listener/color_change_listener.mojom.h"
#include "ui/webui/resources/js/tracked_element/tracked_element.mojom.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/webui/critical_actions/critical_actions.mojom.h"
#include "chrome/browser/ui/webui/critical_actions/critical_actions_ui.h"
#include "chrome/browser/ui/webui/indigo_internals/indigo_internals.mojom.h"
#include "chrome/browser/ui/webui/indigo_internals/indigo_internals_ui.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/mojom/omnibox_popup_aim.mojom.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"
#include "chrome/browser/ui/webui/password_manager/password_manager_ui.h"
#include "chrome/browser/ui/webui/side_panel/reading_list/reading_list_ui.h"
#include "chrome/browser/ui/webui/user_education_internals/user_education_internals_ui.h"
#include "chrome/browser/ui/webui/webnn_internals/webnn_internals.mojom.h"
#include "chrome/browser/ui/webui/webnn_internals/webnn_internals_ui.h"
#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/signin/profile_picker_ui.h"
#endif
#endif

#if BUILDFLAG(ENABLE_WEBUI_DOWNLOADS)
#include "chrome/browser/ui/webui/downloads/downloads.mojom.h"
#include "chrome/browser/ui/webui/downloads/downloads_ui.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_DOWNLOADS)

#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
#include "chrome/browser/ui/webui/history/history_ui.h"
#endif

#if BUILDFLAG(ENABLE_WEBUI_NTP)
#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_suggestion.mojom.h"
#include "chrome/browser/new_tab_page/modules/v2/calendar/google_calendar.mojom.h"
#include "chrome/browser/new_tab_page/modules/v2/most_relevant_tab_resumption/most_relevant_tab_resumption.mojom.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widget_platform.mojom.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/open_windows/open_windows.mojom.h"
#include "chrome/browser/new_tab_page/modules/widget_platform/widgets/recently_closed/recently_closed.mojom.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom.h"
#include "chrome/browser/ui/webui/new_tab_page/new_tab_page_ui.h"
#include "chrome/browser/ui/webui/new_tab_page_third_party/new_tab_page_third_party_ui.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome.mojom.h"
#include "chrome/browser/ui/webui/side_panel/customize_chrome/customize_chrome_ui.h"
#include "components/search/ntp_features.h"
#include "ui/webui/resources/cr_components/customize_color_scheme_mode/customize_color_scheme_mode.mojom.h"
#include "ui/webui/resources/cr_components/theme_color_picker/theme_color_picker.mojom.h"
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)

#if BUILDFLAG(ENABLE_WEBUI_NTP) ||                         \
    BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX) || \
    BUILDFLAG(ENABLE_WEBUI_HISTORY)
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"
#endif

#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#endif

#if BUILDFLAG(ENABLE_WEBUI_NTP) || \
    BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
#include "ui/webui/resources/cr_components/search/plural_string_provider.mojom.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_DESKTOP_ANDROID)
#include "chrome/browser/ui/webui/discards/discards.mojom.h"
#include "chrome/browser/ui/webui/discards/discards_ui.h"
#include "chrome/browser/ui/webui/discards/site_data.mojom.h"
#endif
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/skills/skills.mojom.h"
#include "chrome/browser/ui/webui/skills/skills_ui.h"
#endif

namespace chrome::internal {

using content::RegisterWebUIControllerInterfaceBinder;

namespace {
void BindColorChangeListener(
    content::RenderFrameHost* frame_host,
    mojo::PendingReceiver<color_change_listener::mojom::PageHandler>
        pending_receiver) {
  auto* color_change_handler =
      ui::ColorChangeHandler::GetOrCreateForCurrentDocument(frame_host);
  color_change_handler->Bind(std::move(pending_receiver));
}

void FinishBindTrackedElementHandler(
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        pending_receiver,
    base::WeakPtr<ui::TrackedElementHandler> handler) {
  if (handler) {
    handler->BindInterface(std::move(pending_receiver));
  }
}

void BindTrackedElementHandler(
    content::RenderFrameHost* frame_host,
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        pending_receiver) {
  ui::TrackedElementHandlerDocumentSingleton::GetOrCreateAsync(
      frame_host, base::BindOnce(&FinishBindTrackedElementHandler,
                                 std::move(pending_receiver)));
}

void BindTrackedElementHandlerRestricted(
    content::RenderFrameHost* frame_host,
    mojo::PendingReceiver<tracked_element::mojom::TrackedElementHandler>
        pending_receiver) {
  auto* web_ui = frame_host->GetWebUI();
  if (!web_ui) {
    mojo::ReportBadMessage(
        "TrackedElementHandler requested by non-WebUI frame.");
    return;
  }
  auto* controller = web_ui->GetController();
  CHECK(controller, base::NotFatalUntil::M163);

  const bool is_allowed =
#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
      controller->GetAs<HistoryUI>() ||
#endif
#if BUILDFLAG(ENABLE_WEBUI_NTP)
      controller->GetAs<NewTabPageUI>() ||
      controller->GetAs<CustomizeChromeUI>() ||
#endif
#if !BUILDFLAG(IS_ANDROID)
      controller->GetAs<UserEducationInternalsUI>() ||
      controller->GetAs<ReadingListUI>() ||
      controller->GetAs<PasswordManagerUI>() ||
      controller->GetAs<OmniboxEverywhereUI>() ||
      controller->GetAs<OmniboxPopupUI>() ||
#if !BUILDFLAG(IS_CHROMEOS)
      controller->GetAs<ProfilePickerUI>() ||
#endif  // !BUILDFLAG(IS_CHROMEOS)
#endif  // !BUILDFLAG(IS_ANDROID)
      controller->GetAs<ContextualTasksUI>() ||
      controller
          ->GetAs<contextual_tasks::ContextualTasksUIPostRearchitecture>();

  if (!is_allowed) {
    mojo::ReportBadMessage(
        "TrackedElementHandler requested by unauthorized WebUI.");
    return;
  }

  BindTrackedElementHandler(frame_host, std::move(pending_receiver));
}

void PopulateChromeWebUIFrameBindersPartsAllPlatforms(
    mojo::BinderMapWithContext<content::RenderFrameHost*>* map,
    content::RenderFrameHost* render_frame_host) {
  RegisterWebUIControllerInterfaceBinder<
      browser_actuator_internals::mojom::BrowserActuatorInternalsUIFactory,
      browser_actuator::BrowserActuatorInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<::mojom::BluetoothInternalsHandler,
                                         BluetoothInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      media::mojom::MediaEngagementScoreDetailsProvider, MediaEngagementUI>(
      map);

#if !BUILDFLAG(IS_ANDROID)
  RegisterWebUIControllerInterfaceBinder<
      critical_actions::mojom::PageHandlerFactory,
      critical_actions::CriticalActionsUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      omnibox_popup_aim::mojom::PageHandlerFactory, OmniboxPopupUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      omnibox_popup::mojom::PageHandlerFactory, OmniboxPopupUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      indigo_internals::mojom::PageHandlerFactory, IndigoInternalsUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      webnn_internals::mojom::PageHandlerFactory, WebNNInternalsUI>(map);
#endif
  RegisterWebUIControllerInterfaceBinder<::mojom::OmniboxInternalsPageHandler,
                                         OmniboxInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      aim_eligibility::mojom::PageHandlerFactory, OmniboxInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      site_engagement::mojom::SiteEngagementDetailsProvider, SiteEngagementUI>(
      map);

  RegisterWebUIControllerInterfaceBinder<::mojom::UsbInternalsPageHandler,
                                         UsbInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      optimization_guide_internals::mojom::PageHandlerFactory,
      OptimizationGuideInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      segmentation_internals::mojom::PageHandlerFactory,
      SegmentationInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      commerce::mojom::CommerceInternalsHandlerFactory,
      commerce::CommerceInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<chrome_urls::mojom::PageHandlerFactory,
                                         chrome_urls::ChromeUrlsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      data_sharing_internals::mojom::PageHandlerFactory,
      DataSharingInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      connectors_internals::mojom::PageHandler,
      enterprise_connectors::ConnectorsInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<::mojom::LocationInternalsHandler,
                                         LocationInternalsUI>(map);

  if (base::FeatureList::IsEnabled(
          policy::features::kPolicyPageMojoMigration)) {
    RegisterWebUIControllerInterfaceBinder<
        policy::mojom::PolicyPageHandlerFactory, PolicyUI>(map);
  }

  if (contextual_tasks::IsContextualTasksUIEnabled()) {
    RegisterWebUIControllerInterfaceBinder<
        contextual_tasks::mojom::PageHandlerFactory, ContextualTasksUI>(map);
    RegisterWebUIControllerInterfaceBinder<
        contextual_tasks_toolbar::mojom::PageHandlerFactory,
        ::ContextualTasksUI,
        contextual_tasks::ContextualTasksUIPostRearchitecture>(map);
    // TODO(crbug.com/564686493): Remove ContextualTasksUI once the
    // post-rearchitecture migration is complete and CreateWebUIController
    // instantiates ContextualTasksUIPostRearchitecture.
    RegisterWebUIControllerInterfaceBinder<
        contextual_tasks_toolbar::mojom::ContextualTasksToolbarUIService,
        ::ContextualTasksUI,
        contextual_tasks::ContextualTasksUIPostRearchitecture>(map);
    RegisterWebUIControllerInterfaceBinder<
        contextual_tasks_internals::mojom::
            ContextualTasksInternalsPageHandlerFactory,
        ::ContextualTasksUI,
        contextual_tasks::ContextualTasksUIPostRearchitecture>(map);
  }

  RegisterWebUIControllerInterfaceBinder<
      subresource_filter::mojom::SubresourceFilterInternalsHandler,
      subresource_filter::SubresourceFilterInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<suggest_internals::mojom::PageHandler,
                                         SuggestInternalsUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      browser::context_hub::mojom::PageHandlerFactory, ContextHubUI>(map);

  RegisterWebUIControllerInterfaceBinder<
      content_settings_internals::mojom::PageHandlerFactory,
      content_settings_internals::ContentSettingsUI>(map);

#if BUILDFLAG(ENABLE_WEBUI_DOWNLOADS)
  RegisterWebUIControllerInterfaceBinder<downloads::mojom::PageHandlerFactory,
                                         DownloadsUI>(map);
#endif  // BUILDFLAG(ENABLE_WEBUI_DOWNLOADS)

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  content::RegisterWebUIControllerInterfaceBinder<
      new_tab_page::mojom::PageHandlerFactory, NewTabPageUI>(map);
#if BUILDFLAG(IS_ANDROID)
  content::RegisterWebUIControllerInterfaceBinder<
      most_visited::mojom::MostVisitedPageHandlerFactory, NewTabPageUI>(map);
#else
  content::RegisterWebUIControllerInterfaceBinder<
      most_visited::mojom::MostVisitedPageHandlerFactory, NewTabPageUI,
      OmniboxEverywhereUI>(map);
#endif  // BUILDFLAG(IS_ANDROID)
  content::RegisterWebUIControllerInterfaceBinder<
      customize_buttons::mojom::CustomizeButtonsHandlerFactory, NewTabPageUI>(
      map);
  content::RegisterWebUIControllerInterfaceBinder<
      side_panel::mojom::CustomizeChromePageHandlerFactory, CustomizeChromeUI>(
      map);
  if (base::FeatureList::IsEnabled(ntp_features::kNtpNextFeatures)) {
    content::RegisterWebUIControllerInterfaceBinder<
        action_chips::mojom::ActionChipsHandlerFactory, NewTabPageUI>(map);
  }
  if (base::FeatureList::IsEnabled(
          ntp_features::kNtpMostRelevantTabResumptionModule) ||
      (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
       ntp_features::kNtpWidgetPlatformTabResumptionParam.Get())) {
    content::RegisterWebUIControllerInterfaceBinder<
        ntp::most_relevant_tab_resumption::mojom::PageHandler, NewTabPageUI>(
        map);
  }
  if (IsDriveModuleEnabled() || IsDriveWidgetEnabled()) {
    content::RegisterWebUIControllerInterfaceBinder<
        file_suggestion::mojom::DriveSuggestionHandler, NewTabPageUI>(map);
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpCalendarModule) ||
      (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
       ntp_features::kNtpWidgetPlatformCalendarParam.Get())) {
    content::RegisterWebUIControllerInterfaceBinder<
        ntp::calendar::mojom::GoogleCalendarPageHandler, NewTabPageUI>(map);
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform)) {
    content::RegisterWebUIControllerInterfaceBinder<
        ntp::widget_platform::mojom::PageHandlerFactory, NewTabPageUI,
        CustomizeChromeUI>(map);
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
      ntp_features::kNtpWidgetPlatformOpenWindowsParam.Get()) {
    content::RegisterWebUIControllerInterfaceBinder<
        ntp::open_windows::mojom::PageHandlerFactory, NewTabPageUI>(map);
  }
  if (base::FeatureList::IsEnabled(ntp_features::kNtpWidgetPlatform) &&
      ntp_features::kNtpRecentlyClosedWidgetParam.Get()) {
    content::RegisterWebUIControllerInterfaceBinder<
        ntp::recently_closed::mojom::PageHandlerFactory, NewTabPageUI>(map);
  }
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)

  map->Add<color_change_listener::mojom::PageHandler>(
      base::BindRepeating(&BindColorChangeListener));

// TODO(b/502297163): Implement for Android.
#if BUILDFLAG(ENABLE_WEBUI_NTP) && BUILDFLAG(IS_ANDROID)
  // A variant of these exist in
  // chrome_browser_interface_binders_webui_parts_desktop.cc:
  // that enables them for more pages.
  content::RegisterWebUIControllerInterfaceBinder<
      searchbox::mojom::PageHandlerFactory, NewTabPageUI>(map);
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP) && BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID) &&                                \
    (BUILDFLAG(ENABLE_WEBUI_NTP) ||                         \
     BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX) || \
     BUILDFLAG(ENABLE_WEBUI_HISTORY))
#if BUILDFLAG(ENABLE_WEBUI_NTP) || \
    BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
  RegisterWebUIControllerInterfaceBinder<composebox::mojom::PageHandlerFactory
#if BUILDFLAG(ENABLE_WEBUI_NTP)
                                         ,
                                         NewTabPageUI
#endif
#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
                                         ,
                                         ContextualTasksUI
#endif
                                         >(map);
  RegisterWebUIControllerInterfaceBinder<
      plural_string::mojom::PluralStringProvider
#if BUILDFLAG(ENABLE_WEBUI_NTP)
      ,
      NewTabPageUI
#endif
#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
      ,
      ContextualTasksUI
#endif
      >(map);
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP) ||
        // BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)

  RegisterWebUIControllerInterfaceBinder<
      help_bubble::mojom::HelpBubbleHandlerFactory
#if BUILDFLAG(ENABLE_WEBUI_NTP)
      ,
      NewTabPageUI, CustomizeChromeUI
#endif
#if BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX)
      ,
      ContextualTasksUI, contextual_tasks::ContextualTasksUIPostRearchitecture
#endif
#if BUILDFLAG(ENABLE_WEBUI_HISTORY)
      ,
      HistoryUI
#endif
      >(map);
#if BUILDFLAG(ENABLE_WEBUI_NTP)
  // Variants of these exist in
  // chrome_browser_interface_binders_webui_parts_desktop.cc that also register
  // desktop-specific controllers (e.g. ProfileCustomizationUI,
  // FeatureShowcaseUI).
  RegisterWebUIControllerInterfaceBinder<
      customize_color_scheme_mode::mojom::
          CustomizeColorSchemeModeHandlerFactory,
      CustomizeChromeUI>(map);
  RegisterWebUIControllerInterfaceBinder<
      theme_color_picker::mojom::ThemeColorPickerHandlerFactory,
      CustomizeChromeUI>(map);
#endif
#endif  // BUILDFLAG(IS_ANDROID) && (BUILDFLAG(ENABLE_WEBUI_NTP) ||
        // BUILDFLAG(ENABLE_WEBUI_CONTEXTUAL_TASKS_COMPOSEBOX) ||
        // BUILDFLAG(ENABLE_WEBUI_HISTORY))

  map->Add<tracked_element::mojom::TrackedElementHandler>(
      base::BindRepeating(&BindTrackedElementHandlerRestricted));

  // End of PopulateChromeWebUIFrameBindersPartsAllPlatforms().
  // Please do not add platform-specific logic to this function.
}

}  // namespace

void PopulateChromeWebUIFrameBinders(
    mojo::BinderMapWithContext<content::RenderFrameHost*>* map,
    content::RenderFrameHost* render_frame_host) {
  PopulateChromeWebUIFrameBindersPartsAllPlatforms(map, render_frame_host);
  PopulateChromeWebUIFrameBindersPartsFeatures(map, render_frame_host);

#if BUILDFLAG(IS_ANDROID)
  PopulateChromeWebUIFrameBindersPartsAndroid(map, render_frame_host);
#else
  PopulateChromeWebUIFrameBindersPartsDesktop(map, render_frame_host);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
  PopulateChromeWebUIFrameBindersPartsCros(map, render_frame_host);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_DESKTOP_ANDROID)
  RegisterWebUIControllerInterfaceBinder<discards::mojom::DetailsProvider,
                                         DiscardsUI>(map);

  RegisterWebUIControllerInterfaceBinder<discards::mojom::GraphDump,
                                         DiscardsUI>(map);

  RegisterWebUIControllerInterfaceBinder<discards::mojom::SiteDataProvider,
                                         DiscardsUI>(map);
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
  RegisterWebUIControllerInterfaceBinder<skills::mojom::PageHandlerFactory,
                                         skills::SkillsUI>(map);
  RegisterWebUIControllerInterfaceBinder<skills::mojom::SkillsPageHandler,
                                         skills::SkillsUI>(map);
#endif

  // When possible, please one one of the Parts functions above and avoid making
  // this function longer.
}

void PopulateTrustedChromeWebUIFrameInterfaceBrokers(
    content::WebUIBrowserInterfaceBrokerRegistry& registry) {
  // This function is broken up into sections based on WebUI types.

#if BUILDFLAG(IS_CHROMEOS)
  PopulateChromeWebUIFrameInterfaceBrokersTrustedPartsCros(registry);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
  PopulateChromeWebUIFrameInterfaceBrokersTrustedPartsDesktop(registry);
#else
  PopulateChromeWebUIFrameInterfaceBrokersTrustedPartsAndroid(registry);
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_WEBUI_NTP)
  registry.ForWebUI<NewTabPageThirdPartyUI>()
      .Add<most_visited::mojom::MostVisitedPageHandlerFactory>()
      .Add<new_tab_page_third_party::mojom::PageHandlerFactory>();
#endif  // BUILDFLAG(ENABLE_WEBUI_NTP)

  auto actor_internals = registry.ForWebUI<ActorInternalsUI>();
  actor_internals.Add<actor_internals::mojom::PageHandlerFactory>();
  if (base::FeatureList::IsEnabled(actor::kActorTaskViewerDebugUI)) {
    actor_internals.Add<actor_task::mojom::TaskListHandlerFactory>();
  }

  registry.AddGlobal<color_change_listener::mojom::PageHandler>(
      base::BindRepeating(&BindColorChangeListener));

  registry.AddGlobal<tracked_element::mojom::TrackedElementHandler>(
      base::BindRepeating(&BindTrackedElementHandler));

  // When possible, please use one of the Parts functions above and avoid making
  // this function longer.
}

void PopulateUntrustedChromeWebUIFrameInterfaceBrokers(
    content::WebUIBrowserInterfaceBrokerRegistry& registry) {
  PopulateChromeWebUIFrameInterfaceBrokersUntrustedPartsFeatures(registry);

#if BUILDFLAG(IS_CHROMEOS)
  PopulateChromeWebUIFrameInterfaceBrokersUntrustedPartsCros(registry);
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID)
  PopulateChromeWebUIFrameInterfaceBrokersUntrustedPartsDesktop(registry);
#endif  // !BUILDFLAG(IS_ANDROID)

  registry.AddGlobal<color_change_listener::mojom::PageHandler>(
      base::BindRepeating(&BindColorChangeListener));

  registry.AddGlobal<tracked_element::mojom::TrackedElementHandler>(
      base::BindRepeating(&BindTrackedElementHandler));

  // When possible, please use one of the Parts functions above and avoid making
  // this function longer.
}

}  // namespace chrome::internal
