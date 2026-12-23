// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"

#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/values.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/content_settings/content_setting_image_model.h"
#include "chrome/browser/ui/extensions/extensions_container.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/page_action/page_action_properties_provider.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_widget.h"
#include "chrome/browser/ui/views/permissions/chip/permission_chip_view.h"
#include "chrome/browser/ui/views/toolbar/avatar_toolbar_button_interface.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/browser/ui/webui/favicon_source.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter_service.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager_factory.h"
#include "chrome/browser/ui/webui/theme_source.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/browser_controls_adapter_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/browser_controls_service.h"
#include "chrome/browser/ui/webui/webui_toolbar/toolbar_ui_service.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/split_tabs_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/utils/toolbar_button_utils.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_extensions_container.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_layout_css_helper.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/webui_toolbar_resources.h"
#include "chrome/grit/webui_toolbar_resources_map.h"
#include "chrome/grit/webui_toolbar_shared_resources.h"
#include "chrome/grit/webui_toolbar_shared_resources_map.h"
#include "components/browser_apis/browser_controls/browser_controls_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/favicon_base/favicon_url_parser.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/bindings_policy.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_provider.h"
#include "ui/views/widget/widget.h"
#include "ui/webui/tracked_element/tracked_element_handler_document_singleton.h"
#include "ui/webui/webui_util.h"

WEB_CONTENTS_USER_DATA_KEY_IMPL(WebUIToolbarUIDependencyProviderUserData);

WebUIToolbarUIDependencyProviderUserData::
    WebUIToolbarUIDependencyProviderUserData(
        content::WebContents* contents,
        WebUIToolbarUI::DependencyProvider* provider)
    : content::WebContentsUserData<WebUIToolbarUIDependencyProviderUserData>(
          *contents),
      provider_(provider ? provider->GetWeakPtr() : nullptr) {}

WebUIToolbarUIDependencyProviderUserData::
    ~WebUIToolbarUIDependencyProviderUserData() = default;

WEB_CONTENTS_USER_DATA_KEY_IMPL(WebUIToolbarUnboundSeedUserData);

WebUIToolbarUnboundSeedUserData::WebUIToolbarUnboundSeedUserData(
    content::WebContents* contents,
    Profile& template_profile)
    : content::WebContentsUserData<WebUIToolbarUnboundSeedUserData>(*contents),
      button_eligibility_(
          WebUIToolbarUI::GetProfileButtonEligibility(&template_profile)),
      home_button_should_be_shown_(
          template_profile.GetPrefs()->GetBoolean(prefs::kShowHomeButton)) {}

WebUIToolbarUnboundSeedUserData::~WebUIToolbarUnboundSeedUserData() = default;

namespace {

constexpr char kIsNavigationLoading[] = "isNavigationLoading";
constexpr char kReloadCanShowMenu[] = "reloadCanShowMenu";
constexpr char kBackButtonEnabled[] = "backButtonEnabled";
constexpr char kForwardButtonEnabled[] = "forwardButtonEnabled";
constexpr char kHomeButtonShouldBeShown[] = "homeButtonShouldBeShown";
constexpr char kBatterySaverButtonVisible[] = "batterySaverButtonVisible";
constexpr char kLayoutConstantsVersion[] = "layoutConstantsVersion";
constexpr char kTouchUi[] = "touchUi";
constexpr char kInitialWebUISurfaceSyncEnabled[] =
    "initialWebUISurfaceSyncEnabled";
constexpr char kIsFallbackPrewarming[] = "isFallbackPrewarming";
constexpr char kIsProfileEligibleForGlic[] = "isProfileEligibleForGlic";
constexpr char kCanShowAvatarForProfile[] = "canShowAvatarForProfile";
constexpr char kIsUnbound[] = "isUnbound";
constexpr char kColorsCss[] = "colorsCss";
constexpr char kThemeColorsCssUrl[] =
    "chrome://theme/colors.css?sets=ui,chrome";
// Calls the page's bind hook, or stashes the bound state for the page to apply
// when its script has not installed the hook yet.
constexpr char kApplyBoundProfileFn[] =
    "(window.__webuiToolbarApplyBoundProfile ?? "
    "(state => window.__webuiToolbarBoundProfile = state))";
constexpr char kKeyboardNavigable[] = "keyboardNavigable";

// Retrieves the current toolbar state from the provider's fetcher
// and populates a nested dictionary `initialState`.
//
// This method extracts only the critical subset of `ToolbarState`
// required for the initial paint of the toolbar on startup. This critical
// subset includes reload, back, forward, and home button states, touch UI mode,
// battery saver visibility, and layout constants version. These fields are
// required immediately during TypeScript construction to prevent visual layout
// shifts or delayed rendering. Other non-critical states are omitted here and
// will be updated later asynchronously via Mojo.
//
// The populated nested dictionary is serialized and passed to the frame using
// `SetWebUIProperty("initialState", json_string)`. This allows the frontend to
// access the initial state synchronously via
// `chrome.getVariableValue('initialState')` during load.
//
// If provider is null, such as during background prewarming when the actual
// browser window view is not yet created, it directly populates default
// dictionary values, except that it reads `profile`'s home button pref (or the
// seeded value from `seed_data`) and current touch mode.
// TODO(crbug.com/530370659): Replaced with mojom struct for type safety.
void PopulateInitialState(base::DictValue& dict,
                          WebUIToolbarUI::DependencyProvider* provider,
                          Profile* profile,
                          const WebUIToolbarUnboundSeedUserData* seed_data) {
  dict.Set(
      kInitialWebUISurfaceSyncEnabled,
      base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync));
  toolbar_ui_api::mojom::ToolbarStatePtr state;
  if (provider && provider->GetToolbarStateFetcher()) {
    state = provider->GetToolbarStateFetcher()->GetToolbarState();
  }

  dict.Set(kKeyboardNavigable, webui_toolbar::IsKeyboardNavigableByDefault());
  if (!state) {
    dict.Set(kIsNavigationLoading, false);
    dict.Set(kReloadCanShowMenu, false);
    dict.Set(kBackButtonEnabled, false);
    dict.Set(kForwardButtonEnabled, false);
    // A prewarmed toolbar then shows the home button and the touch layout from
    // its first frame, rather than after its window sends the toolbar state.
    const bool show_home_button =
        profile ? profile->GetPrefs()->GetBoolean(prefs::kShowHomeButton)
                : seed_data->home_button_should_be_shown();
    dict.Set(kHomeButtonShouldBeShown, show_home_button);
    dict.Set(kBatterySaverButtonVisible, false);
    dict.Set(kLayoutConstantsVersion, 0);
    dict.Set(kTouchUi, ui::TouchUiController::Get()->touch_ui());
    return;
  }

  if (state->reload_control_state) {
    dict.Set(kIsNavigationLoading,
             state->reload_control_state->is_navigation_loading);
    dict.Set(kReloadCanShowMenu, state->reload_control_state->can_show_menu);
  } else {
    dict.Set(kIsNavigationLoading, false);
    dict.Set(kReloadCanShowMenu, false);
  }
  if (state->back_forward_control_state) {
    dict.Set(kBackButtonEnabled,
             state->back_forward_control_state->back_button_state &&
                 state->back_forward_control_state->back_button_state->enabled);
    dict.Set(
        kForwardButtonEnabled,
        state->back_forward_control_state->forward_button_state &&
            state->back_forward_control_state->forward_button_state->enabled);
  } else {
    dict.Set(kBackButtonEnabled, false);
    dict.Set(kForwardButtonEnabled, false);
  }
  if (state->home_control_state) {
    dict.Set(kHomeButtonShouldBeShown,
             state->home_control_state->should_be_shown);
  } else {
    dict.Set(kHomeButtonShouldBeShown, false);
  }
  if (state->battery_saver_control_state) {
    dict.Set(kBatterySaverButtonVisible,
             state->battery_saver_control_state->should_be_shown);
  } else {
    dict.Set(kBatterySaverButtonVisible, false);
  }
  dict.Set(kLayoutConstantsVersion, state->layout_constants_version);
  dict.Set(kTouchUi, state->touch_ui);
}

// Adds the URL data sources of the toolbar to `profile`, the profile of the
// WebUI. In TopChromeWebUIProfile, it is shared by the windows of all profiles.
void AddURLDataSources(Profile* profile) {
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
  if (features::IsWebUILocationBarEnabled()) {
    content::URLDataSource::Add(
        profile, std::make_unique<FaviconSource>(
                     profile, chrome::FaviconUrlFormat::kFavicon2));
  }
}

}  // namespace

// Sends the bound profile state through the page-lifetime-checked
// `CallJavascriptFunction()`.
class WebUIToolbarUI::BoundProfileStateHandler
    : public content::WebUIMessageHandler {
 public:
  void Send(const base::DictValue& bound_state) {
    AllowJavascript();
    CallJavascriptFunction(kApplyBoundProfileFn, bound_state);
  }

 private:
  // content::WebUIMessageHandler:
  void RegisterMessages() override {}
};

WebUIToolbarUI::WebUIToolbarUI(content::WebUI* web_ui)
    // Sets `enable_chrome_send` to true to enable
    // `BindingsPolicyValue::kWebUi`, which is required for `SetWebUIProperty` /
    // `chrome.getVariableValue('initialState')`.
    : TopChromeWebUIController(web_ui,
                               /*enable_chrome_send=*/true,
                               /*enable_chrome_histograms=*/true),
      content::WebContentsObserver(web_ui->GetWebContents()),
      toolbar_channel_service_end_(
          toolbar_channel_client_end_.InitWithNewPipeAndPassReceiver()),
      browser_controls_channel_service_end_(
          browser_controls_channel_client_end_
              .InitWithNewPipeAndPassReceiver()) {
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      web_ui->GetWebContents()->GetBrowserContext(),
      chrome::kChromeUIWebUIToolbarHost);

  AddURLDataSources(Profile::FromWebUI(web_ui));

  static constexpr webui::LocalizedString kStrings[] = {
      // go/keep-sorted start
      {"backButtonAccDescription", IDS_ACCDESCRIPTION_BACK},
      {"backButtonAccName", IDS_ACCNAME_BACK},
      {"backButtonTooltip", IDS_TOOLTIP_BACK},
      {"batterySaverButtonAccName", IDS_BATTERY_SAVER_BUTTON_ACCNAME},
      {"batterySaverButtonTooltip", IDS_BATTERY_SAVER_BUTTON_TOOLTIP},
      {"clearButtonTooltip", IDS_OMNIBOX_CLEAR_ALL},
      {"forwardButtonAccDescription", IDS_ACCDESCRIPTION_FORWARD},
      {"forwardButtonAccName", IDS_ACCNAME_FORWARD},
      {"forwardButtonTooltip", IDS_TOOLTIP_FORWARD},
      {"glicButtonAccName", IDS_GLIC_BUTTON_ENTRYPOINT_LABEL},
      {"glicButtonLabel", IDS_GLIC_BUTTON_ENTRYPOINT_ASK_GEMINI_LABEL},
      {"glicButtonTooltip", IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP},
      {"glicButtonTooltipClose", IDS_GLIC_TAB_STRIP_BUTTON_TOOLTIP_CLOSE},
      {"homeButtonAccName", IDS_ACCNAME_HOME},
      {"homeButtonTooltip", IDS_TOOLTIP_HOME},
      {"locationAccName", IDS_ACCNAME_LOCATION},
      {"mediaButtonTooltip", IDS_GLOBAL_MEDIA_CONTROLS_ICON_TOOLTIP_TEXT},
      {"overflowButtonTooltip", IDS_TOOLTIP_OVERFLOW_BUTTON},
      {"performanceInterventionButtonAccName",
       IDS_PERFORMANCE_INTERVENTION_BUTTON_ACCNAME},
      {"performanceInterventionButtonTooltip",
       IDS_PERFORMANCE_INTERVENTION_BUTTON_TOOLTIP},
      {"reloadButtonAccNameReload", IDS_ACCNAME_RELOAD},
      {"reloadButtonTooltipReload", IDS_TOOLTIP_RELOAD},
      {"reloadButtonTooltipReloadWithMenu", IDS_TOOLTIP_RELOAD_WITH_MENU},
      {"reloadButtonTooltipStop", IDS_TOOLTIP_STOP},
      // go/keep-sorted end
  };
  source->AddLocalizedStrings(kStrings);

  webui::SetupWebUIDataSource(source, kWebuiToolbarResources,
                              IDR_WEBUI_TOOLBAR_WEBUI_TOOLBAR_HTML);

  WebUIToolbarLayoutCssHelper::SetAsRequestFilter(source);

  source->AddBoolean("roundedIconsEnabled", features::IsRoundedIconsEnabled());
  source->AddBoolean("enableBookmarkGlowUp",
                     features::IsToolbarGlowUpBookmarkEnabled());
  source->AddBoolean("enableReloadButton",
                     features::IsWebUIReloadButtonEnabled());
  source->AddBoolean("enableHomeButton", features::IsWebUIHomeButtonEnabled());
  source->AddBoolean(
      "enableBatterySaverButton",
      features::IsWebUIBatterySaverButtonEnabled() &&
          !performance_manager::user_tuning::IsBatterySaverModeManagedByOS());
  source->AddBoolean("enableLocationBar",
                     features::IsWebUILocationBarEnabled());
  source->AddBoolean("enableBackForwardButtons",
                     features::IsWebUIBackForwardButtonEnabled());
  source->AddBoolean("enableReloadGlowUp",
                     features::IsToolbarGlowUpReloadEnabled());
  source->AddBoolean("enableGlowUp", features::IsToolbarGlowUpEnabled());
  source->AddBoolean("enableBackForwardGlowUp",
                     features::IsToolbarGlowUpBackForwardEnabled());
  source->AddBoolean("enablePinnedToolbarActions",
                     features::IsWebUIPinnedToolbarActionsEnabled());
  source->AddBoolean("enableAppMenuButton",
                     features::IsWebUIAppMenuButtonEnabled());

  // Whether the Glic and avatar buttons are shown also depends on the profile
  // of the window, which is set in the initial state of each frame in
  // WebUIRenderFrameCreated().
  source->AddBoolean("enableGlicButton", features::IsWebUIGlicButtonEnabled());
  source->AddBoolean("enableAvatarButton",
                     features::IsWebUIAvatarButtonEnabled());
  source->AddBoolean("enableMediaButton",
                     features::IsWebUIMediaButtonEnabled());
  source->AddBoolean("enableExtensionsContainer",
                     features::IsWebUIExtensionsContainerEnabled());
  source->AddBoolean("enablePerformanceInterventionButton",
                     features::IsWebUIPerformanceInterventionButtonEnabled());
  source->AddBoolean("enablePageActionsElevatedToolbar",
                     features::IsPageActionsElevatedToolbarEnabled());

  if (features::IsWebUILocationBarEnabled()) {
    // Omnibox config:
    // Don't add the values that depend on the profile: the toolbar doesn't read
    // them, and in TopChromeWebUIProfile, this data source is shared by the
    // windows of all profiles.
    source->AddLocalizedStrings(
        SearchboxHandler::GetProfileIndependentWebUIDataSourceDict({}));
    // Set after the searchbox values above, which have the defaults for other
    // searchboxes.
    source->AddBoolean("isTopChromeSearchbox", true);
    // Don't report the searchbox paint metrics: the toolbar doesn't set their
    // names, e.g. charTypedToPaintMetricName, and has no dropdown, which
    // reports them.
    source->AddBoolean("reportMetrics", false);
  }

  source->AddBoolean(
      "initialWebUISurfaceSyncEnabled",
      base::FeatureList::IsEnabled(blink::features::kInitialWebUISurfaceSync));
  source->AddBoolean("webUIToolbarFullyEnabled",
                     features::IsWebUIToolbarFullyEnabled());

  webui_toolbar::PopulateSplitTabsDataSource(source);

  source->AddResourcePaths(kWebuiToolbarSharedResources);
  // Referenced by `chrome/browser/resources/webui_toolbar/glic_button.html.ts`.
  source->AddResourcePath("images/glic_button_alt_icon.png",
                          IDR_GLIC_BUTTON_ALT_ICON);
}

WEB_UI_CONTROLLER_TYPE_IMPL(WebUIToolbarUI)

WebUIToolbarUI::~WebUIToolbarUI() = default;

// static
WebUIToolbarUI::ProfileButtonEligibility
WebUIToolbarUI::GetProfileButtonEligibility(Profile* profile) {
  CHECK(profile);
  return {
      .is_profile_eligible_for_glic =
          glic::GlicEnabling::IsProfileEligible(profile),
      .can_show_avatar_for_profile =
          AvatarToolbarButtonInterface::CanShowForProfile(profile),
  };
}

// static
void WebUIToolbarUI::OnUserProfileBound(content::WebContents& web_contents,
                                        Profile& profile,
                                        bool colors_changed) {
  if (content::WebUI* web_ui = web_contents.GetWebUI()) {
    if (content::WebUIController* controller = web_ui->GetController()) {
      if (auto* toolbar_ui = controller->GetAs<WebUIToolbarUI>()) {
        toolbar_ui->ApplyBoundUserProfile(profile, colors_changed);
      }
    }
  }
  web_contents.RemoveUserData(WebUIToolbarUnboundSeedUserData::UserDataKey());
}

void WebUIToolbarUI::OnUserProfileBoundForTesting(Profile& profile,
                                                  bool colors_changed) {
  ApplyBoundUserProfile(profile, colors_changed);
  web_ui()->GetWebContents()->RemoveUserData(
      WebUIToolbarUnboundSeedUserData::UserDataKey());
}

WebUIToolbarConfig::WebUIToolbarConfig()
    : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                  chrome::kChromeUIWebUIToolbarHost) {}

bool WebUIToolbarConfig::IsWebUIEnabled(
    content::BrowserContext* browser_context) {
  return features::IsWebUIToolbarEnabled();
}

bool WebUIToolbarConfig::ShouldCrashOnJavascriptErrorInDevelopmentBuild()
    const {
  return true;
}

bool WebUIToolbarConfig::IsInitialWebUI() const {
  return true;
}

void WebUIToolbarUI::BindInterface(
    mojo::PendingReceiver<browser_controls_api::mojom::BrowserControlsService>
        receiver) {
  if (services_detached_) {
    return;
  }
  CHECK(browser_controls_channel_client_end_.is_valid())
      << "browser client end already bound";
  CHECK(FusePipes(std::move(receiver),
                  std::move(browser_controls_channel_client_end_)));
}

void WebUIToolbarUI::BindInterface(
    mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService> receiver) {
  if (services_detached_) {
    return;
  }
  CHECK(toolbar_channel_client_end_.is_valid())
      << "toolbar client end already bound";
  CHECK(FusePipes(std::move(receiver), std::move(toolbar_channel_client_end_)));
}

void WebUIToolbarUI::BindInterface(
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
        receiver) {
  help_bubble_service_.reset();
  help_bubble_service_.Bind(std::move(receiver));
}

void WebUIToolbarUI::OnToolbarStateChanged(
    const toolbar_ui_api::mojom::ToolbarState& state) {
  if (toolbar_ui_service_) {
    toolbar_ui_service_->OnToolbarStateChanged(state);
  }
}

void WebUIToolbarUI::OnFocusRequested(
    toolbar_ui_api::mojom::FocusRequestTarget target) {
  if (toolbar_ui_service_) {
    toolbar_ui_service_->OnFocusRequested(target);
  }
}

void WebUIToolbarUI::ShowSplitTabsActionMenu() {
  if (toolbar_ui_service_) {
    toolbar_ui_service_->ShowSplitTabsActionMenu();
  }
}

void WebUIToolbarUI::FlushToolbarUIObserversForTesting() {
  if (toolbar_ui_service_) {
    toolbar_ui_service_->FlushObserversForTesting();  // IN-TEST
  }
}

void WebUIToolbarUI::Init(DependencyProvider* dependency_provider) {
  CHECK(dependency_provider);

  if (services_detached_) {
    return;
  }

  if (!dependency_provider->GetCommandUpdater()) {
    // If the command updater is null, the browser is likely shutting down,
    // or tearing down this specific browser window.
    // We cannot properly initialize the WebUI Toolbar without it.
    return;
  }

  is_initialized_ = true;

  BrowserWindowInterface* browser =
      webui::GetBrowserWindowInterface(web_ui()->GetWebContents());
  CHECK(browser);
  // `base::Unretained(browser)` is safe because by the time this is called
  // `browser` owns the WebContents hosting this WebUI and is guaranteed to
  // outlive the `WebContentsUserData` holding this callback.
  ui::TrackedElementHandlerDocumentSingleton::Register(
      this, GetKnownElementIdentifiers(),
      base::BindRepeating(
          [](BrowserWindowInterface* bwi) {
            return BrowserElements::From(bwi)->GetContext();
          },
          base::Unretained(browser)));

  InitBrowserControlsService(*dependency_provider);
  InitToolbarUIService(*dependency_provider);

  omnibox_controller_ = dependency_provider->GetOmniboxController();
}

void WebUIToolbarUI::DetachServices() {
  services_detached_ = true;
  toolbar_ui_service_.reset();
  browser_controls_service_.reset();
  toolbar_channel_client_end_.reset();
  toolbar_channel_service_end_.reset();
  browser_controls_channel_client_end_.reset();
  browser_controls_channel_service_end_.reset();
}

void WebUIToolbarUI::DependenciesDestroying() {
  omnibox_controller_ = nullptr;
  DetachServices();
}

void WebUIToolbarUI::InitBrowserControlsService(
    DependencyProvider& dependency_provider) {
  CHECK(!browser_controls_service_)
      << "Out of order initialization, the browser control service has already "
         "been instantiated.";

  auto* web_contents = web_ui()->GetWebContents();

  browser_controls_service_ =
      std::make_unique<browser_controls_api::BrowserControlsService>(
          std::move(browser_controls_channel_service_end_),
          std::make_unique<browser_controls_api::BrowserControlsAdapterImpl>(
              webui::GetBrowserWindowInterface(web_contents),
              dependency_provider.GetCommandUpdater()),
          dependency_provider.GetBrowserControlsDelegate(),
          web_ui()->GetRenderFrameHost());
}

void WebUIToolbarUI::InitToolbarUIService(
    DependencyProvider& dependency_provider) {
  CHECK(!toolbar_ui_service_)
      << "Out of order initialization, the toolbar UI service has already "
         "been instantiated.";

  auto* web_contents = web_ui()->GetWebContents();
  MetricsReporterService* metrics_service =
      MetricsReporterService::GetFromWebContents(web_contents);

  // If this CHECK() starts hitting, it could be due to races with browser
  // shutdown, similar to issues seen in the past (e.g., b/478033216#comment4).
  CHECK(metrics_service) << "Metrics service missing from web contents";

  toolbar_ui_service_ = std::make_unique<toolbar_ui_api::ToolbarUIService>(
      std::move(toolbar_channel_service_end_),
      dependency_provider.GetToolbarStateFetcher(),
      dependency_provider.GetIconTableFetcher(),
      metrics_service->metrics_reporter(),
      dependency_provider.GetToolbarUIServiceDelegate());
}

base::DictValue WebUIToolbarUI::BuildInitialState() {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  auto* user_data =
      WebUIToolbarUIDependencyProviderUserData::FromWebContents(web_contents);
  base::DictValue values;
  Profile* user_profile = webui::GetUserProfile(web_contents);
  const bool is_deferred = !user_profile;
  const WebUIToolbarUnboundSeedUserData* seed_data = nullptr;
  if (is_deferred) {
    seed_data = WebUIToolbarUnboundSeedUserData::FromWebContents(web_contents);
    CHECK(seed_data);
  }
  if (user_data) {
    auto* provider_user_data = user_data->provider();
    PopulateInitialState(values, provider_user_data, user_profile, seed_data);
    values.Set(kIsFallbackPrewarming, false);
  } else {
    PopulateInitialState(values, nullptr, user_profile, seed_data);
    values.Set(kIsFallbackPrewarming, true);
  }
  // These depend on the profile of the window, so they are set for each frame
  // instead of in the WebUIDataSource, which is shared by the toolbars in the
  // same BrowserContext. With features::kTopChromeWebUISharedRenderer, those
  // toolbars can be for windows of different profiles. An unbound spare starts
  // with the template profile's seeded values and receives any fields that
  // differ for the bound profile in ApplyBoundUserProfile().
  const ProfileButtonEligibility eligibility =
      user_profile ? GetProfileButtonEligibility(user_profile)
                   : seed_data->button_eligibility();
  values.Set(kIsProfileEligibleForGlic,
             eligibility.is_profile_eligible_for_glic);
  values.Set(kCanShowAvatarForProfile, eligibility.can_show_avatar_for_profile);
  if (is_deferred) {
    values.Set(kIsUnbound, true);
  } else if (pending_bound_profile_state_) {
    // Bound before commit: the page is not unbound, so it shows its content
    // from the first frame, and it applies the bound colors itself.
    if (const std::string* colors_css =
            pending_bound_profile_state_->FindString(kColorsCss)) {
      values.Set(kColorsCss, *colors_css);
    }
  }
  return values;
}

base::DictValue WebUIToolbarUI::BuildInitialStateForTesting() {
  return BuildInitialState();
}

void WebUIToolbarUI::ApplyBoundUserProfile(Profile& profile,
                                           bool colors_changed) {
  // Bound-state delivery covers three cases depending on how far the spare's
  // navigation has progressed when a window takes and binds it. A page that
  // read the unbound `initialState` keeps its content unpainted until it
  // applies a bind message, so cases 1 and 2 send one even when no field
  // differs.
  // 1. Take after commit: send the diff on the frame channel right away. The
  //    page applies it, or stashes it if its script has not run yet.
  // 2. Take after the frame got the unbound `initialState` and before commit:
  //    overwrite `initialState` with the bound values (dropping `isUnbound`
  //    and adding `colorsCss` when colors changed), and also send the diff at
  //    commit in case the page reads the unbound `initialState` before the
  //    overwrite lands (a page that read the overwritten state ignores it).
  //    If `NavigationClient::CommitNavigation` is already in flight on
  //    `IPC::Channel` while `has_committed_navigation_` is still false on the
  //    UI thread, `WasShown` can precede `DidFinishNavigation()`'s
  //    `SendBoundProfileState()`; the page stays unpainted until it applies
  //    it.
  // 3. Take before the frame got the unbound `initialState` (or with no WebUI
  //    yet): send nothing; frame creation reads the bound profile directly.
  CHECK_EQ(&profile, GetUserProfile());
  if (!sent_unbound_initial_state_) {
    return;
  }
  const auto* seed_data = WebUIToolbarUnboundSeedUserData::FromWebContents(
      web_ui()->GetWebContents());
  CHECK(seed_data);
  base::DictValue bound_state =
      BuildBoundProfileState(profile, *seed_data, colors_changed);
  if (has_committed_navigation_) {
    SendBoundProfileState(bound_state);
    return;
  }
  pending_bound_profile_state_ = std::move(bound_state);
  OverwriteInitialStateWebUIProperty();
}

base::DictValue WebUIToolbarUI::BuildBoundProfileState(
    Profile& profile,
    const WebUIToolbarUnboundSeedUserData& seed_data,
    bool colors_changed) {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  base::DictValue bound_state;
  const ProfileButtonEligibility eligibility =
      GetProfileButtonEligibility(&profile);
  if (eligibility.is_profile_eligible_for_glic !=
      seed_data.button_eligibility().is_profile_eligible_for_glic) {
    bound_state.Set(kIsProfileEligibleForGlic,
                    eligibility.is_profile_eligible_for_glic);
  }
  if (eligibility.can_show_avatar_for_profile !=
      seed_data.button_eligibility().can_show_avatar_for_profile) {
    bound_state.Set(kCanShowAvatarForProfile,
                    eligibility.can_show_avatar_for_profile);
  }
  const bool show_home_button =
      profile.GetPrefs()->GetBoolean(prefs::kShowHomeButton);
  if (show_home_button != seed_data.home_button_should_be_shown()) {
    bound_state.Set(kHomeButtonShouldBeShown, show_home_button);
  }

  if (colors_changed) {
    std::optional<std::string> css = ThemeSource::GenerateColorsCss(
        web_contents->GetColorProvider(), GURL(kThemeColorsCssUrl));
    if (css) {
      bound_state.Set(kColorsCss, std::move(*css));
    }
  }
  return bound_state;
}

void WebUIToolbarUI::OverwriteInitialStateWebUIProperty() {
  content::RenderFrameHost* rfh = web_ui()->GetRenderFrameHost();
  if (!rfh || !rfh->IsActive() ||
      !rfh->GetEnabledBindings().Has(content::BindingsPolicyValue::kWebUi)) {
    return;
  }
  std::string initial_json;
  base::JSONWriter::Write(BuildInitialState(), &initial_json);
  rfh->SetWebUIProperty("initialState", initial_json);
}

void WebUIToolbarUI::SendBoundProfileState(const base::DictValue& bound_state) {
  // Sends `JavaScriptExecuteRequest` on `blink.mojom.LocalFrame` (an associated
  // remote), which shares `IPC::Channel` with `blink.mojom.Widget`'s
  // `UpdateVisualProperties` and `WasShown` messages. In the post-commit case
  // (case 1), this runs before `WasShown` and the first frame; see case 2 in
  // `ApplyBoundUserProfile()` for the in-flight commit caveat.
  if (web_ui()->CanCallJavascript()) {
    if (!bound_profile_state_handler_) {
      auto handler = std::make_unique<BoundProfileStateHandler>();
      bound_profile_state_handler_ = handler.get();
      web_ui()->AddMessageHandler(std::move(handler));
    }
    bound_profile_state_handler_->Send(bound_state);
  }
}

void WebUIToolbarUI::WebUIRenderFrameCreated(content::RenderFrameHost* rfh) {
  TopChromeWebUIController::WebUIRenderFrameCreated(rfh);

  // Set the custom timeout for WebUI toolbar renderer to restart on
  // unresponsiveness. Sanitizer builds keep the default delay: they are slow
  // enough that a shorter one kills a toolbar renderer that is still busy
  // handling input (e.g. key events sent to the WebUI omnibox).
#if defined(ADDRESS_SANITIZER) || defined(MEMORY_SANITIZER) || \
    defined(THREAD_SANITIZER)
  constexpr bool kUseCustomHangDelay = false;
#else
  constexpr bool kUseCustomHangDelay = true;
#endif
  if (kUseCustomHangDelay &&
      features::kWebUIReloadButtonRestartUnresponsive.Get()) {
    rfh->GetRenderWidgetHost()->SetHungRendererDelay(
        features::kWebUIReloadButtonRestartUnresponsiveRenderersTimeout.Get());
  }

  has_committed_navigation_ = false;
  if (webui::GetUserProfile(web_ui()->GetWebContents())) {
    sent_unbound_initial_state_ = false;
    pending_bound_profile_state_.reset();
  }

  // Inject the initial toolbar state synchronously into the frame to allow
  // the JS frontend to initialize synchronously during load.
  base::DictValue values = BuildInitialState();
  if (values.FindBool(kIsUnbound).value_or(false)) {
    sent_unbound_initial_state_ = true;
  }

  std::string json_string;
  base::JSONWriter::Write(values, &json_string);
  rfh->SetWebUIProperty("initialState", json_string);
}

content::WebUIController::DisplayDisposition
WebUIToolbarUI::GetDisplayDisposition() const {
  return content::WebUIController::DisplayDisposition::kUIElement;
}

void WebUIToolbarUI::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  if (render_frame_host &&
      render_frame_host == web_ui()->GetRenderFrameHost()) {
    // `RenderFrameHostImpl::RenderProcessGone()` keeps `WebUI` alive until the
    // next commit, so detach here to prevent queued IPCs (or a later `Init()`
    // binding unbound channel ends) from firing after renderer exit; see
    // crbug.com/599073043#comment5.
    DetachServices();
  }
}

void WebUIToolbarUI::RenderFrameHostStateChanged(
    content::RenderFrameHost* render_frame_host,
    content::RenderFrameHost::LifecycleState old_state,
    content::RenderFrameHost::LifecycleState new_state) {
  if (render_frame_host &&
      render_frame_host == web_ui()->GetRenderFrameHost() &&
      new_state == content::RenderFrameHost::LifecycleState::kPendingDeletion) {
    // Drop `ToolbarUIService` and `BrowserControlsService` once the frame is
    // superseded or unloading so buffered IPCs from the outgoing document
    // cannot reach `WebUIToolbarWebView`.
    DetachServices();
  }
}

void WebUIToolbarUI::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->HasCommitted() &&
      navigation_handle->IsInPrimaryMainFrame() &&
      !navigation_handle->IsSameDocument()) {
    // Cache the navigation start time. This is the single source of truth
    // for the active document's time origin.
    navigation_start_ticks_ = navigation_handle->NavigationStart();
    // Only a commit of this WebUI's own page can receive the bound state.
    if (navigation_handle->GetRenderFrameHost() ==
            web_ui()->GetRenderFrameHost() &&
        !navigation_handle->IsErrorPage()) {
      has_committed_navigation_ = true;
      if (pending_bound_profile_state_) {
        SendBoundProfileState(*pending_bound_profile_state_);
        pending_bound_profile_state_.reset();
      }
    }
  }
}

void WebUIToolbarUI::PopulateLocalResourceLoaderConfig(
    blink::mojom::LocalResourceLoaderConfig* config,
    const url::Origin& requesting_origin) {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  // This serves only the initial `colors.css` load. Later reloads add a
  // `version` parameter and go through `ThemeSource` for every toolbar.
  if (Profile* user_profile = webui::GetUserProfile(web_contents)) {
    auto* theme_colors_manager =
        ThemeColorsSourceManagerFactory::GetForProfile(user_profile);
    CHECK(theme_colors_manager);
    theme_colors_manager->PopulateLocalResourceLoaderConfig(
        config, requesting_origin, web_contents);
  } else {
    // An unbound spare has no user profile to get a `ThemeColorsSourceManager`
    // from, so generate `colors.css` from its color provider, which is seeded
    // from the template profile.
    ThemeColorsSourceManager::PopulateLocalResourceLoaderConfig(
        config, requesting_origin, web_contents->GetColorProvider());
  }

  WebUIToolbarLayoutCssHelper::PopulateLocalResourceLoaderConfig(
      config, requesting_origin);
}

void WebUIToolbarUI::CreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler) {
  ui::TrackedElementHandlerDocumentSingleton::GetOrCreateAsync(
      web_ui()->GetRenderFrameHost(),
      base::BindOnce(&WebUIToolbarUI::FinishCreateHelpBubbleHandler,
                     weak_ptr_factory_.GetWeakPtr(), std::move(client),
                     std::move(handler)));
}

void WebUIToolbarUI::FinishCreateHelpBubbleHandler(
    mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
    mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler,
    base::WeakPtr<ui::TrackedElementHandler> tracked_element_handler) {
  help_bubble_handler_ = std::make_unique<user_education::HelpBubbleHandler>(
      std::move(handler), std::move(client),
      std::move(tracked_element_handler));
}

Profile* WebUIToolbarUI::GetUserProfile() const {
  Profile* user_profile = webui::GetUserProfile(web_ui()->GetWebContents());
  CHECK(user_profile);
  return user_profile;
}

// static
base::span<const ui::ElementIdentifier>
WebUIToolbarUI::GetKnownElementIdentifiers() {
  static const base::NoDestructor<std::vector<ui::ElementIdentifier>>
      kKnownElementIdentifiers([] {
        constexpr auto kIds = std::to_array<ui::ElementIdentifier>({
            kLocationBarElementId,
            kLocationIconElementId,
            kOmniboxElementId,
            kReloadButtonElementId,
            kToolbarSplitTabsToolbarButtonElementId,
            kToolbarHomeButtonElementId,
            kToolbarBackButtonElementId,
            kToolbarForwardButtonElementId,
            kToolbarOverflowButtonElementId,
            kSharedTabGroupFeedbackElementId,
            kToolbarAppMenuButtonElementId,
            kSharedTabGroupCommentsActionElementId,
            kPinnedToolbarActionShowSidePanelLensOverlayResultsElementId,
            kPinnedToolbarActionShowSidePanelBookmarksElementId,
            kPinnedToolbarActionShowSidePanelContextualTasksElementId,
            kPinnedToolbarActionSendTabToSelfElementId,
            kPinnedToolbarActionTtcElementId,
            kPinnedToolbarActionGlicSmartSelectionElementId,
            kToolbarAvatarButtonElementId,
            kGlicButtonElementId,
            kGlicActorTaskIconElementId,
            kToolbarPerformanceInterventionButtonElementId,
            PermissionChipView::kPermissionRequestChipElementId,
            PermissionChipView::kIndicatorChipElementId,
            kToolbarBatterySaverButtonElementId,
            kExtensionsMenuButtonElementId,
            kToolbarActionViewElementId,
            kExtensionsPinnedByDefaultElementId,
            kExtensionsRequestAccessButtonElementId,
            kToolbarMediaButtonElementId,
        });
        base::span<const ui::ElementIdentifier>
            pinned_toolbar_action_identifiers =
                webui_toolbar::GetPinnedToolbarActionElementIds();
        base::span<const ui::ElementIdentifier> content_setting_identifiers =
            ContentSettingImageModel::GetAllElementIdentifiers();
        base::span<const ui::ElementIdentifier> page_action_identifiers =
            page_actions::PageActionPropertiesProvider::
                GetAllElementIdentifiers();

        std::vector<ui::ElementIdentifier> result;
        result.reserve(pinned_toolbar_action_identifiers.size() + kIds.size() +
                       content_setting_identifiers.size() +
                       page_action_identifiers.size());
        result.insert(result.end(), pinned_toolbar_action_identifiers.begin(),
                      pinned_toolbar_action_identifiers.end());
        result.insert(result.end(), kIds.begin(), kIds.end());
        result.insert(result.end(), content_setting_identifiers.begin(),
                      content_setting_identifiers.end());
        result.insert(result.end(), page_action_identifiers.begin(),
                      page_action_identifiers.end());
        return result;
      }());
  return *kKnownElementIdentifiers;
}
