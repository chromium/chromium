// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/test/data/webui/cr_components/composebox_test_webui_config.h"

#include <memory>

#include "base/strings/strcat.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/searchbox_handler.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/web_ui_test_data_source.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "services/network/public/mojom/content_security_policy.mojom.h"
#include "ui/webui/mojo_web_ui_controller.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/webui/common/trusted_types_util.h"
#else
#include "ui/webui/webui_util.h"
#endif

namespace {

class TestComposeboxWebUIController : public ui::MojoWebUIController {
 public:
  explicit TestComposeboxWebUIController(content::WebUI* web_ui)
      : ui::MojoWebUIController(web_ui,
                                /*enable_chrome_send=*/false,
                                /*enable_chrome_histograms=*/true) {
    content::WebUIDataSource* source =
        webui::CreateAndAddWebUITestDataSource(Profile::FromWebUI(web_ui));
    source->UseStringsJs();
#if BUILDFLAG(IS_CHROMEOS)
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::TrustedTypes,
        base::StrCat({ash::kDefaultTrustedTypesPolicies,
                      " lit-html-desktop composebox-input;"}));
#else
    source->OverrideContentSecurityPolicy(
        network::mojom::CSPDirectiveName::TrustedTypes,
        base::StrCat(
            {webui::kDefaultTrustedTypesPolicies, " composebox-input;"}));
#endif
    source->AddLocalizedStrings(SearchboxHandler::GetWebUIDataSourceDict(
        Profile::FromWebUI(web_ui), {.enable_voice_search = true}));

    // Composebox embedder-configured flags and params not set in
    // `SearchboxHandler::GetWebUIDataSourceDict()`.
    source->AddString("composeboxImageFileTypes",
                      "image/jpeg,image/png,image/heic,image/heif,.heic,.heif");
    source->AddString("composeboxAttachmentFileTypes",
                      "text/plain,application/pdf");
    source->AddInteger("composeboxFileMaxSize", 100 * 1024 * 1024);
    source->AddBoolean("composeboxShowTypedSuggest", false);
    source->AddBoolean("composeboxShowZps", true);
    source->AddBoolean("composeboxShowImageSuggest", true);
    source->AddBoolean("composeboxShowContextMenu", true);
    source->AddBoolean("composeboxShowContextMenuDescription", false);
    source->AddBoolean("composeboxShowContextMenuTabPreviews", false);
    source->AddBoolean("composeboxContextMenuEnableTabDeselection", false);
    source->AddBoolean("composeboxContextMenuTooltipsEnabled", false);
    source->AddBoolean("contextMenuAnimationLimitingEnabled", true);
    source->AddBoolean("composeboxSkillsEnabled", false);
    source->AddBoolean("composeboxSmartComposeEnabled", true);
    source->AddBoolean("composeboxSmartTabSharingSupported",
                       !BUILDFLAG(IS_ANDROID));
    source->AddBoolean("supportsLensButtonInComposebox",
                       !BUILDFLAG(IS_ANDROID));
    source->AddBoolean("androidSpeechRecognition", false);
    source->AddBoolean("clearAllInputsWhenSubmittingQuery", false);
    source->AddBoolean("lensSendRawFileMediaTypesEnabled", false);
    source->AddBoolean("isLensSearchbox", true);
    source->AddBoolean("contextManagementInComposeboxEnabled", false);
    source->AddBoolean("tabFaviconChipsToCoinsEnabled", true);
    source->AddBoolean("webUIOmniboxAskGAboutThisPageEnabled", false);
    source->AddBoolean("contextualTasksUpdatedEntryPointsEnabled", false);
    source->AddString("composeboxSource", "ContextualTasks");
    source->AddString("aimThreadsGoogleSearchLabel", "Google Search");
    source->AddString("composeboxHintTextLensOverlay",
                      "Select anything on the page");
  }

  WEB_UI_CONTROLLER_TYPE_DECL();
};

WEB_UI_CONTROLLER_TYPE_IMPL(TestComposeboxWebUIController)

}  // namespace

content::ScopedWebUIConfigRegistration RegisterComposeboxTestConfig() {
  return content::ScopedWebUIConfigRegistration(
      std::make_unique<
          content::DefaultWebUIConfig<TestComposeboxWebUIController>>(
          content::kChromeUIScheme, chrome::kChromeUIWebUITestHost));
}
