// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_ui.h"

#include <string>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/trace_event/trace_event.h"
#include "base/version_info/version_info.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/glic_net_log.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/auth_controller.h"
#include "chrome/browser/glic/host/glic_internals_page_handler.h"
#include "chrome/browser/glic/host/glic_internals_ui.h"
#include "chrome/browser/glic/host/glic_overlay_ui.h"
#include "chrome/browser/glic/host/glic_page_handler.h"
#include "chrome/browser/glic/host/glic_web_client_manager.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/guest_source.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/resources/glic_resources.h"
#include "chrome/browser/glic/resources/grit/glic_browser_resources.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/grit/glic_resources.h"
#include "chrome/grit/glic_resources_map.h"
#include "components/prefs/pref_service.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/url_data_source.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "extensions/buildflags/buildflags.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/webui/webui_allowlist.h"
#include "ui/webui/webui_util.h"

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/ui/webui/theme_source.h"  // nogncheck
#endif

namespace glic {

class GlicPreloadHandler : public glic::mojom::GlicPreloadHandler,
                           public GlicWebClientManager::Delegate {
 public:
  explicit GlicPreloadHandler(
      content::BrowserContext* browser_context,
      GlicWebClientManager* web_client_manager,
      mojo::PendingReceiver<glic::mojom::GlicPreloadHandler> receiver,
      mojo::PendingRemote<glic::mojom::PreloadPage> page)
      : browser_context_(browser_context),
        web_client_manager_(web_client_manager),
        receiver_(this, std::move(receiver)),
        preload_page_(std::move(page)) {
    CHECK(web_client_manager_);
    web_client_manager_->SetDelegate(this);
    // Immediately send the initial state to unblock the frontend.
    OnProfileReadyStateChanged();

    // Subscribe to subsequent changes.
    subscriptions_.push_back(
        GetGlicService()->enabling().RegisterProfileReadyStateChanged(
            base::BindRepeating(&GlicPreloadHandler::OnProfileReadyStateChanged,
                                base::Unretained(this))));
  }

  ~GlicPreloadHandler() override { web_client_manager_->SetDelegate(nullptr); }

  // GlicWebClientManager::Delegate:
  void OnGuestNavigationStarted() override {
    preload_page_->OnGuestNavigationStarted();
  }
  void OnGuestNavigated(const GURL& url,
                        bool is_api_allowed,
                        mojom::GuestPageType page_type,
                        bool is_initial_commit) override {
    preload_page_->OnGuestNavigated(url, is_api_allowed, page_type,
                                    is_initial_commit);
  }
  void OnGuestMainPageLoaded() override {
    preload_page_->OnGuestMainPageLoaded();
  }
  void OnGuestProcessGone(base::TerminationStatus status) override {
    preload_page_->OnGuestProcessGone(
        GlicWebClientManager::MojoReasonForGuestProcessGone(status));
  }
  void OnWebClientStateChanged(mojom::WebClientState state) override {
    preload_page_->WebClientStateChanged(state);
  }

  void PrepareForClient(
      mojom::GlicPreloadHandler::PrepareForClientCallback callback) override {
    TRACE_EVENT_INSTANT("glic",
                        "GlicPreloadHandler::PrepareForClient - Request",
                        perfetto::Flow::FromPointer(this));

    auto wrapped_callback = base::BindOnce(
        [](base::WeakPtr<GlicPreloadHandler> origin_this,
           mojom::GlicPreloadHandler::PrepareForClientCallback callback,
           mojom::PrepareForClientResult result) {
          if (origin_this) {
            TRACE_EVENT_INSTANT(
                "glic", "GlicPreloadHandler::PrepareForClient - Response",
                perfetto::TerminatingFlow::FromPointer(origin_this.get()));
          }
          std::move(callback).Run(std::move(result));
        },
        this->weak_ptr_factory_.GetWeakPtr(), std::move(callback));

    if (auto* auth_controller = GetGlicService()->GetAuthController()) {
      auth_controller->CheckAuthBeforeLoad(std::move(wrapped_callback));
    } else {
      std::move(wrapped_callback).Run(mojom::PrepareForClientResult::kSuccess);
    }
  }

 private:
  void OnProfileReadyStateChanged() {
    preload_page_->SetProfileReadyState(GlicEnabling::GetProfileReadyState(
        Profile::FromBrowserContext(browser_context_)));
  }

  GlicKeyedService* GetGlicService() {
    return GlicKeyedServiceFactory::GetGlicKeyedService(browser_context_);
  }

  raw_ptr<content::BrowserContext> browser_context_;
  raw_ptr<GlicWebClientManager> web_client_manager_;
  mojo::Receiver<glic::mojom::GlicPreloadHandler> receiver_;
  mojo::Remote<glic::mojom::PreloadPage> preload_page_;
  std::vector<base::CallbackListSubscription> subscriptions_;

  base::WeakPtrFactory<GlicPreloadHandler> weak_ptr_factory_{this};
};

// static
bool GlicUI::simulate_no_connection_ = false;

GlicUIConfig::GlicUIConfig()
    : DefaultWebUIConfig(content::kChromeUIScheme, chrome::kChromeUIGlicHost) {}

bool GlicUIConfig::IsWebUIEnabled(content::BrowserContext* browser_context) {
  Profile* profile = Profile::FromBrowserContext(browser_context);
  return GlicEnabling::IsEnabledForProfile(profile) ||
         GlicEnabling::IsInternalsWebUIEnabled(profile);
}

std::unique_ptr<content::WebUIController> GlicUIConfig::CreateWebUIController(
    content::WebUI* web_ui,
    const GURL& url) {
  std::string_view path = url.path();
  if (path == "/internals" || path.starts_with("/internals/")) {
    return std::make_unique<GlicInternalsUI>(web_ui);
  }
  if (path == "/overlay" || path.starts_with("/overlay/")) {
    return std::make_unique<GlicOverlayUI>(web_ui);
  }
  return std::make_unique<GlicUI>(web_ui);
}

GlicUI::GlicUI(content::WebUI* web_ui)
    : ui::MojoWebUIController(web_ui,
                              /*enable_chrome_send=*/false,
                              /*enable_chrome_histograms=*/true),
      internals_page_factory_receiver_{this},
      preload_factory_receiver_{this} {
  static constexpr webui::LocalizedString kStrings[] = {
      {"closeButtonLabel", IDS_GLIC_NOTICE_CLOSE_BUTTON_LABEL},
      {"errorNotice", IDS_GLIC_ERROR_NOTICE},
      {"errorNoticeActionButton", IDS_GLIC_ERROR_NOTICE_ACTION_BUTTON},
      {"errorNoticeHeader", IDS_GLIC_ERROR_NOTICE_HEADER},
      {"showErrorButton", IDS_GLIC_SHOW_ERROR_BUTTON},
      {"ineligibleProfileNotice", IDS_GLIC_INELIGIBLE_PROFILE_NOTICE},
      {"ineligibleProfileNoticeActionButton",
       IDS_GLIC_INELIGIBLE_PROFILE_NOTICE_ACTION_BUTTON},
      {"ineligibleProfileNoticeHeader",
       IDS_GLIC_INELIGIBLE_PROFILE_NOTICE_HEADER},
      {"ineligibleAccountNotice", IDS_GLIC_INELIGIBLE_ACCOUNT_NOTICE},
      {"ineligibleAccountNoticeHeader",
       IDS_GLIC_INELIGIBLE_ACCOUNT_NOTICE_HEADER},
      {"disabledByAdminNotice", IDS_GLIC_DISABLED_BY_ADMIN_NOTICE},
      {"disabledByAdminNoticeCloseButton",
       IDS_GLIC_DISABLED_BY_ADMIN_NOTICE_CLOSE_BUTTON},
      {"disabledByAdminNoticeHeader", IDS_GLIC_DISABLED_BY_ADMIN_NOTICE_HEADER},
      {"offlineNoticeAction", IDS_GLIC_OFFLINE_NOTICE_ACTION},
      {"offlineNoticeActionButton", IDS_GLIC_OFFLINE_NOTICE_ACTION_BUTTON},
      {"offlineNoticeHeader", IDS_GLIC_OFFLINE_NOTICE_HEADER},
      {"zoomLabel", IDS_TOOLTIP_ZOOM},
      {"signInNotice", IDS_GLIC_SIGN_IN_NOTICE},
      {"signInNoticeActionButton", IDS_GLIC_SIGN_IN_NOTICE_ACTION_BUTTON},
      {"signInNoticeHeader", IDS_GLIC_SIGN_IN_NOTICE_HEADER},
      {"unresponsiveMessage", IDS_GLIC_UNRESPONSIVE_MESSAGE},
      {"locationMismatchNoticeHeader",
       IDS_GLIC_LOCATION_MISMATCH_NOTICE_HEADER},
      {"locationMismatchNotice", IDS_GLIC_LOCATION_MISMATCH_NOTICE},
      {"relaunchRequiredGeminiToGeicNoticeHeader",
       IDS_GLIC_RELAUNCH_REQUIRED_GEMINI_TO_GEIC_HEADER},
      {"relaunchRequiredGeminiToGeicNotice",
       IDS_GLIC_RELAUNCH_REQUIRED_GEMINI_TO_GEIC_BODY},
      {"relaunchRequiredGeminiToGeicPriorUserNotice",
       IDS_GLIC_RELAUNCH_REQUIRED_PROVIDER_SWITCH_GEMINI_TO_GEIC_BODY_3},
      {"relaunchRequiredNoticeActionButton",
       IDS_GLIC_RELAUNCH_REQUIRED_ACTION_BUTTON},
      {"providerSwitchNoticeGeminiToGeicHeader",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEMINI_TO_GEIC_HEADER},
      {"providerSwitchNoticeGeminiToGeic1",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEMINI_TO_GEIC_BODY_1},
      {"providerSwitchNoticeGeminiToGeic2",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEMINI_TO_GEIC_BODY_2},
      {"providerSwitchNoticeGeicToGeminiHeader",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEIC_TO_GEMINI_HEADER},
      {"providerSwitchNoticeGeicToGemini1",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEIC_TO_GEMINI_BODY_1},
      {"providerSwitchNoticeGeicToGemini2",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_GEIC_TO_GEMINI_BODY_2},
      {"providerSwitchNoticeActionButton",
       IDS_GLIC_PROVIDER_SWITCH_NOTICE_ACTION_BUTTON},
      {"getHelp", IDS_GLIC_GET_HELP},
  };

  content::BrowserContext* browser_context =
      web_ui->GetWebContents()->GetBrowserContext();
  Profile* profile = Profile::FromBrowserContext(browser_context);

  // Set up the chrome://glic source.
  content::WebUIDataSource* source = content::WebUIDataSource::CreateAndAdd(
      browser_context, chrome::kChromeUIGlicHost);

#if !BUILDFLAG(IS_ANDROID) || BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  content::URLDataSource::Add(profile, std::make_unique<ThemeSource>(profile));
#endif

  // Add required resources.
  webui::SetupWebUIDataSource(source, kGlicResources, IDR_GLIC_GLIC_HTML);

  source->AddString("chromeVersion", version_info::GetVersionNumber());
  source->AddString("chromeChannel",
                    version_info::GetChannelString(chrome::GetChannel()));
  const bool supports_ssr = GetGlicProviderSpec(profile).SupportsSsr();
  source->AddBoolean("glicSsr", supports_ssr);
  source->AddBoolean("onboardingCompleted",
                     GlicEnabling::HasConsentedForProfile(profile));
  if (std::optional<std::string> onboarding_arm = GetOnboardingArm(profile);
      onboarding_arm.has_value()) {
    source->AddString("onboardingArm", *onboarding_arm);
  } else {
    source->AddString("onboardingArm", "");
  }

  auto* command_line = base::CommandLine::ForCurrentProcess();
  const bool is_glic_dev = command_line->HasSwitch(::switches::kGlicDev);

  source->AddBoolean("devMode", is_glic_dev);

  // Set up loading notice timeout values.
  source->AddInteger("preLoadingTimeMs", features::kGlicPreLoadingTimeMs.Get());
  source->AddInteger("minLoadingTimeMs", features::kGlicMinLoadingTimeMs.Get());
  source->AddInteger(
      "maxLoadingTimeMs",
      base::saturated_cast<int>(GetMaxLoadingTime().InMilliseconds()));

  source->AddString("glicHeaderRequestTypes",
                    base::FeatureList::IsEnabled(features::kGlicHeader)
                        ? features::kGlicHeaderRequestTypes.Get()
                        : "");

  // Setup chrome://glic/internals debug UI.
  source->AddResourcePath("internals/", IDR_GLIC_INTERNALS_GLIC_INTERNALS_HTML);
  source->AddResourcePath("internals", IDR_GLIC_INTERNALS_GLIC_INTERNALS_HTML);
  source->AddResourcePath("overlay/", IDR_GLIC_GLIC_OVERLAY_HTML);
  source->AddResourcePath("overlay", IDR_GLIC_GLIC_OVERLAY_HTML);

  // Add localized strings.
  source->AddLocalizedStrings(kStrings);

  // Add parameterized admin notice string.
  source->AddString("disabledByAdminNoticeWithLink",
                    l10n_util::GetStringFUTF16(
                        IDS_GLIC_DISABLED_BY_ADMIN_NOTICE_WITH_LINK,
                        base::UTF8ToUTF16(features::kGlicCaaLinkUrl.Get()),
                        base::UTF8ToUTF16(features::kGlicCaaLinkText.Get())));

  // Register auto-granted permissions.
  auto* allowlist = WebUIAllowlist::GetOrCreate(browser_context);
  allowlist->RegisterAutoGrantedPermission(source->GetOrigin(),
                                           ContentSettingsType::GEOLOCATION);

  source->AddBoolean("loggingEnabled",
                     command_line->HasSwitch(::switches::kGlicHostLogging));
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  const bool is_internal_google_account =
      identity_manager && IsPrimaryAccountGoogleInternal(*identity_manager);
  source->AddBoolean(
      "showErrorAllowed",
      is_internal_google_account || is_glic_dev ||
          profile->GetPrefs()->GetBoolean(prefs::kGlicShowErrorAllowed));
  const bool completed_fre = GlicEnabling::HasConsentedForProfile(profile);
  source->AddBoolean("completedFre", completed_fre);
#if BUILDFLAG(IS_ANDROID)
  const bool is_android_mobile =
      GetGlicFormFactor(ui::GetDeviceFormFactor()) == mojom::FormFactor::kPhone;
  source->AddBoolean("isAndroidMobile", is_android_mobile);
#else
  source->AddBoolean("isAndroidMobile", false);
#endif

  // Set up guest URL via cli flag or default to finch param value.
  const GURL guest_url = GetGuestURL(Profile::FromWebUI(web_ui));
  source->AddString("glicGuestURL", guest_url.spec());
  net_log::LogDummyNetworkRequestForTrafficAnnotation(guest_url);
  source->AddBoolean("simulateNoConnection", simulate_no_connection_);

  source->AddResourcePath("glic_logo.svg", GetResourceID(IDR_GLIC_LOGO));
  source->AddResourcePath("geic_spark.png",
                          GetResourceID(IDR_GEIC_BUTTON_ICON));

  // Set up guest api source.
  // This comes from 'glic_api_injection' in
  // chrome/browser/resources/glic/BUILD.gn.
  source->AddString("glicGuestAPISource", GetGuestAPISource());

  bool reload_after_navigation =
      !command_line->HasSwitch(::switches::kGlicSkipReloadAfterNavigation);
  source->AddBoolean("reloadAfterNavigation", reload_after_navigation);

  source->AddBoolean(
      "ignoreOfflineState",
      base::FeatureList::IsEnabled(features::kGlicIgnoreOfflineState));

  source->AddBoolean("enableDebug",
                     base::FeatureList::IsEnabled(features::kGlicDebugWebview));

  source->AddBoolean(
      "noLoader", base::FeatureList::IsEnabled(features::kGlicNoWebUiLoader) ||
                      features::IsGlicNativeLoadingPlaceholderEnabled() ||
                      (supports_ssr &&
                       !features::kGlicShowLoaderUntilMainPageOnload.Get()));

  source->AddBoolean("enableWebClientUnresponsiveMetrics",
                     base::FeatureList::IsEnabled(
                         features::kGlicWebClientUnresponsiveMetrics));
  std::string admin_blocked_redirect_patterns;
  if (base::FeatureList::IsEnabled(features::kGlicCaaGuestError)) {
    admin_blocked_redirect_patterns = command_line->GetSwitchValueASCII(
        ::switches::kGlicAdminRedirectPatterns);
    if (admin_blocked_redirect_patterns.empty()) {
      admin_blocked_redirect_patterns =
          features::kGlicCaaGuestRedirectPatterns.Get();
    }
  }
  source->AddString("adminBlockedRedirectPatterns",
                    admin_blocked_redirect_patterns);

  source->AddBoolean("caaGuestError", base::FeatureList::IsEnabled(
                                          features::kGlicCaaGuestError));
  source->AddBoolean(
      "glicPopupWindowsEnabled",
      base::FeatureList::IsEnabled(features::kGlicPopupWindowsEnabled));
  source->AddBoolean(
      "enableStructuredYieldMetadata",
      base::FeatureList::IsEnabled(features::kGlicStructuredYieldMetadata));
}

WEB_UI_CONTROLLER_TYPE_IMPL(GlicUI)

GlicUI::~GlicUI() = default;

// static
GlicUI* GlicUI::From(content::WebContents* web_contents) {
  if (!web_contents) {
    return nullptr;
  }
  content::WebUI* web_ui = web_contents->GetWebUI();
  if (!web_ui) {
    return nullptr;
  }
  content::WebUIController* controller = web_ui->GetController();
  if (!controller || !controller->GetType()) {
    return nullptr;
  }
  return controller->GetAs<GlicUI>();
}

void GlicUI::BindInterface(
    mojo::PendingReceiver<glic::mojom::PageHandlerFactory> receiver) {
  page_factory_receiver_.reset();
  page_factory_receiver_.Bind(std::move(receiver));
}

void GlicUI::BindInterface(
    mojo::PendingReceiver<glic::mojom::InternalsPageHandlerFactory> receiver) {
  std::string_view path = web_ui()->GetWebContents()->GetVisibleURL().path();
  if (path == "/internals" || path.starts_with("/internals/")) {
    internals_page_factory_receiver_.reset();
    internals_page_factory_receiver_.Bind(std::move(receiver));
  }
}

void GlicUI::BindInterface(
    mojo::PendingReceiver<glic::mojom::GlicPreloadHandlerFactory> receiver) {
  preload_factory_receiver_.reset();
  preload_factory_receiver_.Bind(std::move(receiver));
}

void GlicUI::AttachToHost(Host* host) {
  // GlicUI should not be attached to Host in NoWebview mode, where
  // GlicNoWebviewContentsManager owns and manages the web client.
  CHECK(!GlicKeyedService::Get(Profile::FromWebUI(web_ui()))
             ->IsNoWebviewEnabled());
  if (host_) {
    // This might be called multiple times, but it's not allowed to change the
    // attached host.
    CHECK_EQ(host_, host);
    return;
  }
  CHECK(host);
  host_ = host;

  if (pending_receiver_.is_valid()) {
    page_handler_ = std::make_unique<GlicPageHandler>(
        web_ui()->GetWebContents(), host, std::move(pending_receiver_),
        std::move(pending_page_));
    std::move(pending_callback_).Run(host->GetInstanceId().value());
  }
}

void GlicUI::CreatePageHandler(
    mojo::PendingReceiver<glic::mojom::PageHandler> receiver,
    mojo::PendingRemote<glic::mojom::Page> page,
    CreatePageHandlerCallback callback) {
  if (!IsProfileEligible()) {
    return;
  }

  if (!host_) {
    // If there is no host yet, wait for a glic host to be associated with this
    // WebUI.
    pending_receiver_ = std::move(receiver);
    pending_page_ = std::move(page);
    pending_callback_ = mojo::WrapCallbackWithDefaultInvokeIfNotRun(
        std::move(callback), std::string());
    return;
  }
  page_handler_ = std::make_unique<GlicPageHandler>(
      web_ui()->GetWebContents(), host_, std::move(receiver), std::move(page));
  std::move(callback).Run(host_->GetInstanceId().value());
}

void GlicUI::CreateInternalsPageHandler(
    mojo::PendingReceiver<glic::mojom::InternalsPageHandler> receiver) {
  internals_page_handler_ = std::make_unique<GlicInternalsPageHandler>(
      web_ui()->GetWebContents(), std::move(receiver));
}

void GlicUI::CreatePreloadHandler(
    mojo::PendingReceiver<glic::mojom::GlicPreloadHandler> receiver,
    mojo::PendingRemote<glic::mojom::PreloadPage> page) {
  if (!IsProfileEligible()) {
    return;
  }
  content::BrowserContext* browser_context =
      web_ui()->GetWebContents()->GetBrowserContext();
  GlicKeyedService* service =
      GlicKeyedServiceFactory::GetGlicKeyedService(browser_context);
  GlicWebClientManager* manager =
      GetWebClientManagerForWebContents(web_ui()->GetWebContents());
  if (!service || !manager) {
    return;
  }
  preload_handler_ = std::make_unique<GlicPreloadHandler>(
      browser_context, manager, std::move(receiver), std::move(page));
}

bool GlicUI::IsProfileEligible() {
  return GlicEnabling::IsProfileEligible(Profile::FromBrowserContext(
      web_ui()->GetWebContents()->GetBrowserContext()));
}

}  // namespace glic
