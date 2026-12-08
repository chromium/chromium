// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_ui.h"

#include <atomic>
#include <string_view>

#include "base/strings/strcat.h"
#include "build/branding_buildflags.h"
#include "build/buildflag.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/contextual_search/contextual_search_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/ai_mode_button_service_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_view.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/plural_string_provider.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_utils.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter_service.h"
#include "chrome/browser/ui/webui/omnibox_popup/full_webui_omnibox_layout_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_aim_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_handler.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_web_contents_helper.h"
#include "chrome/browser/ui/webui/omnibox_popup/omnibox_popup_window_context.h"
#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"
#include "chrome/browser/ui/webui/searchbox/omnibox_composebox_handler.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_full_handler.h"
#include "chrome/browser/ui/webui/searchbox/webui_omnibox_handler.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager_factory.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_layout_css_helper.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/omnibox_popup_resources.h"
#include "chrome/grit/omnibox_popup_resources_map.h"
#include "components/contextual_search/contextual_search_metrics_recorder.h"
#include "components/contextual_search/contextual_search_service.h"
#include "components/contextual_search/input_state_model.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/ai_mode_button_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "net/base/url_util.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "ui/webui/tracked_element/tracked_element_handler.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/tracked_element/tracked_element_web_ui.h"
#include "ui/webui/webui_util.h"

namespace {

using AddContextButtonVariant = omnibox::AddContextButtonVariant;

std::string_view AddContextButtonVariantToSearchboxLayoutMode(
    AddContextButtonVariant variant) {
  switch (variant) {
    case AddContextButtonVariant::kBelowResults:
      return "TallBottomContext";
    case AddContextButtonVariant::kInline:
      return "Compact";
  }

  return "";
}

void PopulateAiModeButtonUiConfig(base::DictValue& dict, Profile* profile) {
  // Use AIM button service to dynamically populate the various AIM button
  // properties based on the current config, if present.
  GURL compose_icon(
      features::IsWebUIRoundedIconsEnabled()
          ? "chrome://resources/cr_components/searchbox/icons/search_spark.svg"
          : "chrome://resources/cr_components/searchbox/icons/"
            "search_spark_old.svg");
  if (auto* service = AiModeButtonServiceFactory::GetForProfile(profile)) {
    if (const auto* config = service->GetCurrentConfig()) {
      dict.Set("searchboxComposeButtonText", config->text);
      dict.Set("searchboxComposeButtonTitle", config->tooltip);
      dict.Set("searchboxComposeButtonA11yLabel", config->a11y_label);
      // For third-party DSE, use the favicon for the AIM button icon.
      std::string favicon_url(config->favicon_url);
      if (config->id != SearchEngineType::SEARCH_ENGINE_GOOGLE &&
          !favicon_url.empty()) {
        GURL chrome_favicon_url("chrome://favicon2/");
        chrome_favicon_url = net::AppendQueryParameter(chrome_favicon_url,
                                                       "iconUrl", favicon_url);
        chrome_favicon_url =
            net::AppendQueryParameter(chrome_favicon_url, "size", "32");
        chrome_favicon_url =
            net::AppendQueryParameter(chrome_favicon_url, "scaleFactor", "2x");
        compose_icon = chrome_favicon_url;
      }
    }
  }
  dict.Set("searchboxComposeButtonIcon", compose_icon.spec());
}

// Returns the popup's WebUI controller, or null before the page has committed.
OmniboxPopupUI* GetPopupUI(content::WebContents* web_contents) {
  content::WebUI* web_ui = web_contents->GetWebUI();
  return web_ui && web_ui->GetController()
             ? web_ui->GetController()->GetAs<OmniboxPopupUI>()
             : nullptr;
}

}  // namespace

bool OmniboxPopupUIConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return omnibox::IsAimPopupFeatureEnabled() ||
         omnibox::internal::IsWebUIOmniboxFullPopupEnabled() ||
         omnibox::IsWebUIOmniboxPopupEnabled() ||
         base::FeatureList::IsEnabled(omnibox::kOmniboxEverywhere) ||
         features::IsWebUILocationBarEnabled();
}

bool OmniboxPopupUIConfig::ShouldCrashOnJavascriptErrorInDevelopmentBuild()
    const {
  return true;
}

OmniboxPopupUI::OmniboxPopupUI(content::WebUI* web_ui)
    : TopChromeWebUIController(web_ui,
                               /*enable_chrome_send=*/true,
                               /*enable_chrome_histograms=*/true),
      content::WebContentsObserver(web_ui->GetWebContents()),
      profile_(webui::GetUserProfile(web_ui->GetWebContents())) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      Profile::FromWebUI(web_ui), chrome::kChromeUIOmniboxPopupHost);

  source->AddLocalizedStrings(
      SearchboxHandler::GetProfileIndependentWebUIDataSourceDict(
          {.enable_voice_search = false, .enable_lens_search = false}));
  AddProfileLoadTimeData(source, GetProfileLoadTimeData(profile_));

  // Default search engine placeholders, see
  // `omnibox_popup::mojom::PlaceholderType`. `$1` is the search engine name.
  source->AddLocalizedString("omniboxSearchOrTypeUrlPlaceholder",
                             IDS_OMNIBOX_PLACEHOLDER_TEXT);
  source->AddLocalizedString("omniboxAskOrTypeUrlPlaceholder",
                             IDS_WEBUI_OMNIBOX_PLACEHOLDER_TEXT);
  // The Views omnibox's accessible name and placeholder.
  source->AddLocalizedString("omniboxAccessibleName", IDS_ACCNAME_LOCATION);
  source->AddLocalizedString("omniboxAccessiblePlaceholder",
                             IDS_ACC_OMNIBOX_AUTOCOMPLETE_PLACEHOLDER);

  source->AddBoolean("isTopChromeSearchbox", true);
  source->AddBoolean("isGoogleChromeBranded",
                     BUILDFLAG(GOOGLE_CHROME_BRANDING));
  FullWebUIOmniboxLayoutHelper::PopulateLoadTimeData(source);
  source->AddBoolean("omniboxAimPopupEnabled",
                     omnibox::IsAimPopupFeatureEnabled());
  source->AddBoolean("webuiOmniboxFullPopupEnabled",
                     omnibox::internal::IsWebUIOmniboxFullPopupEnabled());
  // TODO(b/504670497): Replace this NTP-specific flag with a generic flag.
  // TODO(b/474406096): Replace this NTP-specific flag with a generic flag.
  source->AddBoolean("isFuseboxEnabled", false);
  source->AddBoolean("searchboxDynamicColorScheme",
                     omnibox::IsWebUIOmniboxDynamicColorSchemeEnabled());
  source->AddBoolean("searchboxDynamicAnimation",
                     omnibox::IsWebUIOmniboxDynamicAnimationEnabled());
  source->AddBoolean(
      "omniboxPopupDebugEnabled",
      base::FeatureList::IsEnabled(omnibox::kWebUIOmniboxPopupDebug));
  source->AddBoolean("omniboxDogfoodFeedbackEnabled",
                     omnibox::internal::IsWebUIOmniboxFullPopupEnabled() &&
                         omnibox::kWebUIOmniboxFullPopupDogfoodFeedback.Get());
  source->AddBoolean("webuiOmniboxPopupSelectionControlEnabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kWebUIOmniboxPopupSelectionControl));
  source->AddBoolean("omniboxAimWebUIShadowEnabled",
                     omnibox::ShouldDrawAimShadowInWebUI());
  source->AddBoolean("omniboxFullWebUIShadowEnabled",
                     omnibox::ShouldDrawFullPopupShadowInWebUI());
  source->AddBoolean("useUnbounded",
                     omnibox::ShouldHostUnboundedOmniboxInLocationBar());
  source->AddBoolean("searchboxMultiline",
                     omnibox::internal::IsWebUIOmniboxFullPopupEnabled() &&
                         omnibox::kWebUIOmniboxFullPopupMultiline.Get());

  source->AddBoolean("reportMetrics", true);
  source->AddString("charTypedToPaintMetricName",
                    "Omnibox.WebUI.CharTypedToRepaintLatency.ToPaint");
  source->AddString(
      "resultChangedToPaintMetricName",
      "Omnibox.Popup.WebUI.ResultChangedToRepaintLatency.ToPaint");

  // Add composebox data.
  const auto& composebox_config =
      omnibox::FeatureConfig::Get().config.composebox();
  const std::string attachment_mime_types =
      composebox_config.attachment_upload().mime_types_allowed();
  source->AddString("composeboxAttachmentFileTypes", attachment_mime_types);
  source->AddInteger("composeboxFileMaxSize",
                     composebox_config.attachment_upload().max_size_bytes());
  const std::string image_mime_types =
      composebox_config.image_upload().mime_types_allowed();
  source->AddString("composeboxImageFileTypes", image_mime_types);
  source->AddBoolean("lensSendRawFileMediaTypesEnabled",
                     lens::features::IsLensSendRawFileMediaTypesEnabled());
  source->AddBoolean(
      "caretAnimationEnabled",
      base::FeatureList::IsEnabled(omnibox::kOmniboxAnimatedCaret));
  source->AddBoolean("composeboxShowContextMenu",
                     omnibox::kShowContextMenu.Get());
  // TODO (crbug.com/509939902) - Clean up composeboxShowContextMenuDescription
  // and determine if it should be removed in all instances.
  source->AddBoolean(
      "composeboxShowContextMenuDescription",
      omnibox::kShowContextMenuDescription.Get() &&
          omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.Get() !=
              omnibox::AddContextButtonVariant::kInline);
  source->AddBoolean("composeboxShowContextMenuTabPreviews",
                     omnibox::kShowContextMenuTabPreviews.Get());
  source->AddBoolean("composeboxShowImageSuggest",
                     omnibox::kShowComposeboxImageSuggestions.Get());
  source->AddBoolean("composeboxRichImageSuggestionsEnabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kComposeboxRichImageSuggestionsOmnibox));
  source->AddBoolean("dynamicAimFulfillmentEnabled",
                     omnibox::IsDynamicAimFulfillmentEnabledForOmnibox());
  source->AddBoolean("composeboxShowLensIcon", omnibox::kAskGLensIcon.Get());
  source->AddBoolean("askGLensIconIphEnabled", omnibox::kAskGLensIconIph.Get());
  source->AddBoolean("askGComposeboxLensChipEnabled",
                     omnibox::kAskGComposeboxLensChip.Get());
  source->AddBoolean("askGComposeboxPlaceholderEnabled",
                     omnibox::kAskGComposeboxPlaceholder.Get());
  source->AddBoolean("askGSuggestionSidePanelDescription",
                     omnibox::kAskGSuggestionSidePanelDescription.Get());
  source->AddBoolean("composeboxShowTypedSuggest",
                     omnibox::kShowComposeboxTypedSuggest.Get());
  source->AddBoolean("composeboxShowZps", omnibox::kShowComposeboxZps.Get());
  source->AddBoolean("composeboxSmartComposeEnabled",
                     omnibox::kShowSmartCompose.Get());
  source->AddBoolean("contextButtonHasBackground",
                     omnibox::kContextButtonHasBackground.Get());
  source->AddBoolean("webuiOmniboxSimplificationEnabled",
                     base::FeatureList::IsEnabled(
                         omnibox::internal::kWebUIOmniboxSimplification));
  source->AddBoolean("hideClassicContextButton",
                     omnibox::kHideClassicContextButton.Get());
  source->AddBoolean(
      "contextManagementInComposeboxEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
          base::FeatureList::IsEnabled(omnibox::kContextManagementInOmnibox));
  source->AddBoolean(
      "composeboxSkillsEnabled",
      base::FeatureList::IsEnabled(omnibox::kComposeboxSkillsOmniboxPopup));
  source->AddBoolean(
      "tabFaviconChipsToCoinsEnabled",
      base::FeatureList::IsEnabled(omnibox::kContextManagementInComposebox) &&
          base::FeatureList::IsEnabled(omnibox::kContextManagementInOmnibox) &&
          base::FeatureList::IsEnabled(omnibox::kTabFaviconChipsToCoins));
  source->AddBoolean("composeboxContextMenuTooltipsEnabled",
                     omnibox::IsContextMenuTooltipsInComposeboxEnabled());
  source->AddBoolean("composeboxPersistentAimButton",
                     base::FeatureList::IsEnabled(
                         omnibox::kComposeboxPersistentAimButtonOmnibox));
  source->AddBoolean("composeboxPersistentAimButtonWithX",
                     base::FeatureList::IsEnabled(
                         omnibox::kComposeboxPersistentAimButtonWithX));
  auto searchbox_layout_mode = AddContextButtonVariantToSearchboxLayoutMode(
      omnibox::kWebUIOmniboxAimPopupAddContextButtonVariantParam.Get());
  source->AddString("searchboxLayoutMode", searchbox_layout_mode);
  source->AddString(
      "composeboxSource",
      contextual_search::ContextualSearchMetricsRecorder::
          ContextualSearchSourceToString(
              contextual_search::ContextualSearchSource::kOmnibox));
  source->AddBoolean("caretColorAnimationDisabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kWebUIOmniboxDisableCaretColorAnimation));
  source->AddBoolean("composeboxAnimationDisabled",
                     base::FeatureList::IsEnabled(
                         omnibox::kWebUIOmniboxAimPopupDisableAnimation));
  source->AddBoolean(
      "energyEffectEnabled",
      base::FeatureList::IsEnabled(omnibox::kEnergyEffectInOmnibox));
  source->AddBoolean(
      "energyEffectAnimationEnabled",
      base::FeatureList::IsEnabled(omnibox::kEnergyEffectInOmnibox));
  source->AddBoolean("contextButtonShapeIsOblong",
                     omnibox::kContextButtonShapeIsOblong.Get());

  int default_resource = IDR_OMNIBOX_POPUP_OMNIBOX_POPUP_HTML;
  if (omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
    default_resource = IDR_OMNIBOX_POPUP_FULL_OMNIBOX_POPUP_FULL_HTML;
    // Serves layout_constants_v<N>.css, which the full popup links from its
    // <head>.
    WebUIToolbarLayoutCssHelper::SetAsRequestFilter(source);
  }
  webui::SetupWebUIDataSource(source, kOmniboxPopupResources, default_resource);
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::TrustedTypes,
      base::StrCat(
          {webui::kDefaultTrustedTypesPolicies, " composebox-input;"}));
  source->OverrideContentSecurityPolicy(
      network::mojom::CSPDirectiveName::MediaSrc,
      "media-src blob: data: 'self';");

  {
    // The URL data sources are added to the profile of the WebUI, which is
    // shared by the windows of all profiles in TopChromeWebUIProfile.
    Profile* webui_profile = Profile::FromWebUI(web_ui);
    content::URLDataSource::Add(
        webui_profile, std::make_unique<SanitizedImageSource>(webui_profile));
    content::URLDataSource::Add(
        webui_profile, std::make_unique<FaviconSource>(
                           webui_profile, chrome::FaviconUrlFormat::kFavicon2));
  }

  // Allow the WebUI to report the Lens icon so it can anchor an IPH.
  ui::TrackedElementHandlerDocumentSingleton::Register(
      this, {kOmniboxPopupLensIconElementId});
  if (omnibox::kAskGLensIconIph.Get()) {
    lens_icon_shown_subscription_ =
        ui::ElementTracker::GetElementTracker()
            ->AddElementShownInAnyContextCallback(
                kOmniboxPopupLensIconElementId,
                base::BindRepeating(&OmniboxPopupUI::OnLensIconShown,
                                    base::Unretained(this)));
  }

  // A popup page hosted in a tab follows the tab across windows.
  // `base::Unretained(this)` is safe because `this` owns the subscription.
  tab_window_changed_subscription_ =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
          web_ui->GetWebContents())
          ->RegisterTabWindowChanged(base::BindRepeating(
              &OmniboxPopupUI::OnTabWindowChanged, base::Unretained(this)));
}

OmniboxPopupUI::~OmniboxPopupUI() = default;

WEB_UI_CONTROLLER_TYPE_IMPL(OmniboxPopupUI)

// static
base::DictValue OmniboxPopupUI::GetProfileLoadTimeData(Profile* profile) {
  // Read the pref directly rather than creating the contextual search session
  // here: every window builds popups, and most never use the session.
  // Handlers create it on first use.
  const bool session_allows_drag_and_drop =
      ContextualSearchServiceFactory::GetForProfile(profile) &&
      contextual_search::ContextualSearchService::IsContextSharingEnabled(
          profile->GetPrefs());

  base::DictValue dict =
      SearchboxHandler::GetProfileDependentWebUIDataSourceDict(
          profile,
          {.session_allows_drag_and_drop = session_allows_drag_and_drop});

  PopulateAiModeButtonUiConfig(dict, profile);

  // We lack `WebContents` `ColorProvider` context to fetch theme from.
  // Default to light mode; `OmniboxPopupHandler` will push the correct themed
  // icon upon connection.
  dict.Set("searchboxDefaultIcon",
           GetDefaultSearchProviderIcon(
               TemplateURLServiceFactory::GetForProfile(profile),
               /*is_dark_mode=*/false));
  // The popup chip UI entrypoint is enabled by the AskG experiment
  // (kAskGShowChip).
  dict.Set("composeboxShowChip",
           omnibox::IsAimPopupEnabled(profile) && omnibox::kAskGShowChip.Get());
  dict.Set("composeboxShowCurrentTabChip",
           omnibox::kAskGCurrentTabChip.Get() &&
               omnibox::AreContextualTasksEligible(profile));
  return dict;
}

// The popup's chrome://theme/colors.css and layout_constants_v0.css are
// render-blocking stylesheets in <head>. Serve them from the renderer without
// a browser round-trip, like the WebUI toolbar's.
void OmniboxPopupUI::PopulateLocalResourceLoaderConfig(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& requesting_origin) {
  // Only the full popup links the layout CSS.
  if (omnibox::internal::IsWebUIOmniboxFullPopupEnabled()) {
    WebUIToolbarLayoutCssHelper::PopulateLocalResourceLoaderConfig(
        config, requesting_origin);
  }
  auto* theme_colors_manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile_);
  // Without a manager the stylesheet is still fetched over the network.
  if (!theme_colors_manager) {
    return;
  }
  theme_colors_manager->PopulateLocalResourceLoaderConfig(
      config, requesting_origin, web_ui()->GetWebContents());
}

void OmniboxPopupUI::OnColorProviderChanged() {
  if (popup_handler_) {
    popup_handler_->NotifyDefaultSearchProviderChanged();
  }
}

void OmniboxPopupUI::BindInterface(
    content::RenderFrameHost* host,
    mojo::PendingReceiver<searchbox::mojom::PageHandlerFactory>
        pending_page_handler) {
  if (searchbox_page_factory_receiver_.is_bound()) {
    searchbox_page_factory_receiver_.reset();
  }
  searchbox_page_factory_receiver_.Bind(std::move(pending_page_handler));
}

void OmniboxPopupUI::CreatePageHandler(
    mojo::PendingRemote<searchbox::mojom::Page> page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler) {
  auto* omnibox_controller =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
          web_ui()->GetWebContents())
          ->get_omnibox_controller();
  CHECK(omnibox_controller);

  MetricsReporterService* metrics_reporter_service =
      MetricsReporterService::GetFromWebContents(web_ui()->GetWebContents());
  if (omnibox::ShouldUseWebUIOmniboxFullHandler()) {
    ChromeOmniboxClient* client =
        static_cast<ChromeOmniboxClient*>(omnibox_controller->client());
    CHECK(client);
    omnibox_handler_ = std::make_unique<WebuiOmniboxFullHandler>(
        std::move(pending_page_handler), std::move(page), profile_,
        web_ui()->GetWebContents(),
        std::make_unique<ChromeOmniboxClient>(
            client->GetLocationBar(), client->browser(), client->profile()),
        base::BindRepeating(&OmniboxPopupUI::GetOrCreateContextualSessionHandle,
                            base::Unretained(this)));
  } else {
    omnibox_handler_ = std::make_unique<WebuiOmniboxHandler>(
        std::move(pending_page_handler), std::move(page),
        metrics_reporter_service->metrics_reporter(), omnibox_controller,
        profile_, web_ui()->GetWebContents(),
        base::BindRepeating(&OmniboxPopupUI::GetOrCreateContextualSessionHandle,
                            base::Unretained(this)));
  }
}

void OmniboxPopupUI::BindInterface(
    mojo::PendingReceiver<omnibox_popup::mojom::PageHandlerFactory> receiver) {
  popup_page_factory_receiver_.reset();
  popup_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxPopupUI::CreatePageHandler(
    mojo::PendingRemote<omnibox_popup::mojom::Page> page,
    mojo::PendingReceiver<omnibox_popup::mojom::PageHandler> receiver) {
  auto* omnibox_controller =
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
          web_ui()->GetWebContents())
          ->get_omnibox_controller();
  CHECK(omnibox_controller);

  popup_handler_ = std::make_unique<OmniboxPopupHandler>(
      std::move(receiver), std::move(page), web_ui()->GetWebContents(),
      omnibox_controller);
  popup_handler_->set_embedder(embedder());
  if (omnibox_controller->edit_model()) {
    if (auto* popup_view = omnibox_controller->edit_model()->popup_view()) {
      // Notify the popup view after `popup_handler_` is assigned so
      // `GetPopupHandler()` is valid during synchronous `OnPopupHandlerReady()`
      // callbacks.
      popup_view->OnPopupHandlerReady();
    }
  }
}

void OmniboxPopupUI::BindInterface(
    mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandlerFactory>
        receiver) {
  aim_page_factory_receiver_.reset();
  aim_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxPopupUI::CreatePageHandler(
    mojo::PendingRemote<omnibox_popup_aim::mojom::Page> page,
    mojo::PendingReceiver<omnibox_popup_aim::mojom::PageHandler> receiver) {
  popup_aim_handler_ = std::make_unique<OmniboxPopupAimHandler>(
      std::move(receiver), std::move(page));
  popup_aim_handler_->set_embedder(embedder());
}

void OmniboxPopupUI::BindInterface(
    mojo::PendingReceiver<plural_string::mojom::PluralStringProvider>
        receiver) {
  PluralStringProvider::Create(std::move(receiver),
                               GetSearchboxPluralStringIds());
}

void OmniboxPopupUI::BindInterface(
    mojo::PendingReceiver<composebox::mojom::PageHandlerFactory> receiver) {
  if (!omnibox::IsAimPopupFeatureEnabled()) {
    return;
  }
  if (composebox_page_factory_receiver_.is_bound()) {
    composebox_page_factory_receiver_.reset();
  }
  composebox_page_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxPopupUI::CreatePageHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler) {
  composebox_handler_ = std::make_unique<OmniboxComposeboxHandler>(
      std::move(pending_page_handler), std::move(pending_searchbox_handler),
      std::move(pending_searchbox_page), profile_, web_ui()->GetWebContents(),
      base::BindRepeating(&OmniboxPopupUI::GetOrCreateContextualSessionHandle,
                          base::Unretained(this)),
      base::BindRepeating(&OmniboxPopupUI::ClearContextualSessionHandle,
                          base::Unretained(this)));
  if (omnibox::IsDynamicAimFulfillmentEnabledForOmnibox()) {
    composebox_handler_->EnableDynamicAimFulfillment();
  }

  // The composebox page handler receives the embedded permission prompt
  // calls, so it is the one that tells the window's delegate about them.
  composebox_handler_->set_delegate(
      OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
          web_ui()->GetWebContents())
          ->searchbox_delegate());
}

void OmniboxPopupUI::BindInterface(
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
        receiver) {
  help_bubble_handler_factory_receiver_.reset();
  help_bubble_handler_factory_receiver_.Bind(std::move(receiver));
}

void OmniboxPopupUI::CreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler) {
  help_bubble_handler_ = std::make_unique<user_education::HelpBubbleHandler>(
      std::move(handler), std::move(client),
      ui::TrackedElementHandlerDocumentSingleton::GetOrCreate(
          web_ui()->GetRenderFrameHost()));
}

void OmniboxPopupUI::OnLensIconShown(ui::TrackedElement* element) {
  // Every omnibox popup (one per window) reports this identifier, so ignore
  // other popups' icons.
  auto* const webui_element = element->AsA<ui::TrackedElementWebUI>();
  if (!webui_element ||
      webui_element->handler()->web_contents() != web_ui()->GetWebContents()) {
    return;
  }
  if (auto* const user_education =
          BrowserUserEducationInterface::MaybeGetForWebUiContents(
              web_ui()->GetWebContents())) {
    user_education->MaybeShowFeaturePromo(
        feature_engagement::kIPHOmniboxAskGLensIconFeature);
  }
}

void OmniboxPopupUI::EnterAimMode() {
  if (auto* input_state_model = GetComposeboxInputStateModel()) {
    input_state_model->EnterAimMode();
  }
}

contextual_search::InputStateModel*
OmniboxPopupUI::GetComposeboxInputStateModel() {
  if (composebox_handler_) {
    return composebox_handler_->input_state_model();
  }
  auto* session_handle = GetOrCreateContextualSessionHandle();
  if (!session_handle) {
    return nullptr;
  }
  auto* input_state_model =
      ContextualSearchboxHandler::GetOrCreateInputStateModelForSession(
          web_ui()->GetWebContents(), *session_handle)
          .get();
  if (input_state_model &&
      omnibox::IsDynamicAimFulfillmentEnabledForOmnibox()) {
    input_state_model->EnableDynamicAimFulfillment();
  }
  return input_state_model;
}

ContextualSearchboxHandler* OmniboxPopupUI::GetContextualSearchboxHandler() {
  if (composebox_handler_) {
    return composebox_handler_.get();
  }
  return omnibox_handler_.get();
}

contextual_search::ContextualSearchSessionHandle*
OmniboxPopupUI::GetOrCreateContextualSessionHandle() {
  if (!shared_session_handle_) {
    auto* contextual_search_service =
        ContextualSearchServiceFactory::GetForProfile(profile_);
    if (contextual_search_service) {
      shared_session_handle_ = contextual_search_service->CreateSession(
          omnibox::CreateQueryControllerConfigParams(),
          contextual_search::ContextualSearchSource::kOmnibox,
          lens::LensOverlayInvocationSource::kOmniboxContextualQuery);
      shared_session_handle_->CheckSearchContentSharingSettings(
          profile_->GetPrefs());
    }
  }
  return shared_session_handle_.get();
}

void OmniboxPopupUI::ClearContextualSessionHandle() {
  shared_session_handle_.reset();
}

// static
void OmniboxPopupUI::AttachToWindow(content::WebContents* web_contents,
                                    const OmniboxPopupWindowContext& context) {
  // The composebox handler and client read the controller from the helper.
  OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(web_contents)
      ->AttachToWindow(context);
  if (OmniboxPopupUI* popup_ui = GetPopupUI(web_contents)) {
    popup_ui->OnAttachedToWindow(context);
  }
}

// static
void OmniboxPopupUI::DetachFromWindow(content::WebContents* web_contents) {
  if (OmniboxPopupUI* popup_ui = GetPopupUI(web_contents)) {
    popup_ui->OnDetachedFromWindow();
  }
  // Leaves no pointer into the old window, which may close before the popup
  // is attached to another one.
  OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(web_contents)
      ->DetachFromWindow();
}

void OmniboxPopupUI::OnAttachedToWindow(
    const OmniboxPopupWindowContext& context) {
  OmniboxController* omnibox_controller = context.omnibox_controller;
  if (omnibox_handler_) {
    // The full WebUI popup's handler is bound to one window.
    CHECK(!omnibox::ShouldUseWebUIOmniboxFullHandler());
    static_cast<WebuiOmniboxHandler*>(omnibox_handler_.get())
        ->AttachToOmniboxController(omnibox_controller);
  }
  if (popup_handler_) {
    popup_handler_->AttachToOmniboxController(omnibox_controller);
  }
  if (composebox_handler_) {
    static_cast<OmniboxComposeboxHandler*>(composebox_handler_.get())
        ->AttachToOmniboxController(omnibox_controller);
    composebox_handler_->set_delegate(context.searchbox_delegate);
  }
}

void OmniboxPopupUI::OnDetachedFromWindow() {
  if (omnibox_handler_) {
    // The full WebUI popup's handler is bound to one window.
    CHECK(!omnibox::ShouldUseWebUIOmniboxFullHandler());
    static_cast<WebuiOmniboxHandler*>(omnibox_handler_.get())
        ->DetachFromOmniboxController();
  }
  if (popup_handler_) {
    popup_handler_->DetachFromOmniboxController();
  }
  if (composebox_handler_) {
    static_cast<OmniboxComposeboxHandler*>(composebox_handler_.get())
        ->DetachFromOmniboxController();
    composebox_handler_->set_delegate(nullptr);
  }
  if (popup_aim_handler_) {
    popup_aim_handler_->clear_cached_draft_text();
  }
  // Attachments and tab context in the session come from the old window.
  ClearContextualSessionHandle();
}

void OmniboxPopupUI::OnTabWindowChanged(OmniboxController* omnibox_controller) {
  if (omnibox::ShouldUseWebUIOmniboxFullHandler()) {
    // The full WebUI popup's handler is bound to one window and can't be
    // rebound, so drop it rather than leave it pointing into the old window.
    omnibox_handler_.reset();
  }
  if (!omnibox_controller) {
    OnDetachedFromWindow();
    return;
  }
  OnAttachedToWindow(
      {.omnibox_controller = omnibox_controller,
       .searchbox_delegate =
           OmniboxPopupWebContentsHelper::GetOrCreateForWebContents(
               web_ui()->GetWebContents())
               ->searchbox_delegate()});
}

bool OmniboxPopupUI::CanMoveToAnotherWindow() const {
  if (popup_aim_handler_ && popup_aim_handler_->preserve_context_on_close()) {
    return false;
  }
  if (omnibox_handler_ && omnibox_handler_->IsDriveUploadPending()) {
    return false;
  }
  return !composebox_handler_ || !composebox_handler_->IsDriveUploadPending();
}
