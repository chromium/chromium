// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UI_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UI_H_

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/settings/agents/mojom/agents.mojom.h"
#include "chrome/browser/ui/webui/settings/search/mojom/settings_search.mojom.h"
#include "chrome/common/buildflags.h"
#include "chrome/common/webui_url_constants.h"
#include "components/user_education/webui/help_bubble_handler.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#include "content/public/common/url_constants.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "ui/webui/mojo_web_ui_controller.h"
#include "ui/webui/resources/cr_components/customize_color_scheme_mode/customize_color_scheme_mode.mojom.h"
#include "ui/webui/resources/cr_components/help_bubble/help_bubble.mojom.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "ui/webui/resources/cr_components/signin/signin.mojom.h"
#include "ui/webui/resources/cr_components/theme_color_picker/theme_color_picker.mojom.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)
#include "ui/webui/resources/js/batch_upload_promo/batch_upload_promo.mojom.h"

namespace content {
class WebUIMessageHandler;
}  // namespace content

namespace user_prefs {
class PrefRegistrySyncable;
}

#if !BUILDFLAG(IS_CHROMEOS)
class ThemeColorPickerHandler;
class SigninUtilsHandler;
#endif  // !BUILDFLAG(IS_CHROMEOS)
class BatchUploadPromoHandler;

class CustomizeColorSchemeModeHandler;

namespace settings_search {
class SettingsSearchHandler;
class SettingsSearchRegistry;
class SettingsSection;
}  // namespace settings_search

namespace settings {

class AgentsHandler;
class SettingsUI;

class SettingsUIConfig : public content::DefaultWebUIConfig<SettingsUI> {
 public:
  SettingsUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme,
                           chrome::kChromeUISettingsHost) {}
};

// The WebUI handler for chrome://settings.
class SettingsUI
    : public ui::MojoWebUIController,
      public help_bubble::mojom::HelpBubbleHandlerFactory,
      public customize_color_scheme_mode::mojom::
          CustomizeColorSchemeModeHandlerFactory,
      public settings_agents::mojom::AgentsHandlerFactory,
      public settings_search::mojom::SettingsSearchHandlerFactory
#if !BUILDFLAG(IS_CHROMEOS)
    ,
      // chrome://settings/manageProfile which only exists on !IS_CHROMEOS
      // requires mojo bindings.
      public theme_color_picker::mojom::ThemeColorPickerHandlerFactory,
      public signin::mojom::SigninPageHandlerFactory
#endif  // !BUILDFLAG(IS_CHROMEOS)
    ,
      public batch_upload_promo::mojom::PageHandlerFactory {
 public:
  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  explicit SettingsUI(content::WebUI* web_ui);

  SettingsUI(const SettingsUI&) = delete;
  SettingsUI& operator=(const SettingsUI&) = delete;

  ~SettingsUI() override;

#if BUILDFLAG(IS_CHROMEOS)
  // Initializes the WebUI message handlers for CrOS-specific settings that are
  // still shown in the browser settings UI.
  void InitBrowserSettingsWebUIHandlers();
#endif  // BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_CHROMEOS)
  // Instantiates the implementor of the
  // theme_color_picker::mojom::ThemeColorPickerHandlerFactory mojo interface
  // passing the pending receiver that will be internally bound.
  void BindInterface(mojo::PendingReceiver<
                     theme_color_picker::mojom::ThemeColorPickerHandlerFactory>
                         pending_receiver);

  void BindInterface(
      mojo::PendingReceiver<signin::mojom::SigninPageHandlerFactory>
          pending_receiver);
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // Instantiates the implementor of the
  // batch_upload_promo::mojom::PageHandlerFactory mojo interface
  // passing the pending receiver that will be internally bound.
  void BindInterface(
      mojo::PendingReceiver<batch_upload_promo::mojom::PageHandlerFactory>
          pending_receiver);

  // Implements support for help bubbles (IPH, tutorials, etc.) in settings
  // pages.
  void BindInterface(
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandlerFactory>
          pending_receiver);

  void BindInterface(
      mojo::PendingReceiver<customize_color_scheme_mode::mojom::
                                CustomizeColorSchemeModeHandlerFactory>
          pending_receiver);

  // Binds the agents handler factory when agents settings are enabled.
  void BindInterface(
      mojo::PendingReceiver<settings_agents::mojom::AgentsHandlerFactory>
          pending_receiver);

  // Binds the native settings search handler factory when the feature is
  // enabled.
  void BindInterface(mojo::PendingReceiver<
                     settings_search::mojom::SettingsSearchHandlerFactory>
                         pending_receiver);

 private:
  void AddSettingsPageUIHandler(
      std::unique_ptr<content::WebUIMessageHandler> handler);

  // Makes a request to show a HaTS survey.
  void TryShowHatsSurveyWithTimeout();

  // Updates, based on account and profile state, the loadTimeData values that
  // control whichever AI settings section applies.
  void UpdateAiSettingsSection();

#if !BUILDFLAG(IS_CHROMEOS)
  // theme_color_picker::mojom::ThemeColorPickerHandlerFactory:
  void CreateThemeColorPickerHandler(
      mojo::PendingRemote<theme_color_picker::mojom::ThemeColorPickerClient>
          client,
      mojo::PendingReceiver<theme_color_picker::mojom::ThemeColorPickerHandler>
          handler) override;

  std::unique_ptr<ThemeColorPickerHandler> theme_color_picker_handler_;
  mojo::Receiver<theme_color_picker::mojom::ThemeColorPickerHandlerFactory>
      theme_color_picker_handler_factory_receiver_{this};

  // signin::mojom::SigninPageHandlerFactory:
  void CreateSigninPageHandler(
      mojo::PendingReceiver<signin::mojom::SigninPageHandler> handler) override;

  std::unique_ptr<SigninUtilsHandler> signin_handler_;
  mojo::Receiver<signin::mojom::SigninPageHandlerFactory>
      signin_handler_factory_receiver_{this};
#endif  // !BUILDFLAG(IS_CHROMEOS)

  // batch_upload_promo::mojom::PageHandlerFactory:
  void CreateBatchUploadPromoHandler(
      mojo::PendingRemote<batch_upload_promo::mojom::Page> pending_page,
      mojo::PendingReceiver<batch_upload_promo::mojom::PageHandler>
          pending_page_handler) override;

  std::unique_ptr<BatchUploadPromoHandler> batch_upload_promo_handler_;
  mojo::Receiver<batch_upload_promo::mojom::PageHandlerFactory>
      batch_upload_promo_factory_receiver_{this};

  // help_bubble::mojom::HelpBubbleHandlerFactory:
  void CreateHelpBubbleHandler(
      mojo::PendingRemote<help_bubble::mojom::HelpBubbleClient> client,
      mojo::PendingReceiver<help_bubble::mojom::HelpBubbleHandler> handler)
      override;

  std::unique_ptr<user_education::HelpBubbleHandler> help_bubble_handler_;
  mojo::Receiver<help_bubble::mojom::HelpBubbleHandlerFactory>
      help_bubble_handler_factory_receiver_{this};

  void CreateCustomizeColorSchemeModeHandler(
      mojo::PendingRemote<
          customize_color_scheme_mode::mojom::CustomizeColorSchemeModeClient>
          client,
      mojo::PendingReceiver<
          customize_color_scheme_mode::mojom::CustomizeColorSchemeModeHandler>
          handler) override;

  std::unique_ptr<CustomizeColorSchemeModeHandler>
      customize_color_scheme_mode_handler_;
  mojo::Receiver<customize_color_scheme_mode::mojom::
                     CustomizeColorSchemeModeHandlerFactory>
      customize_color_scheme_mode_handler_factory_receiver_{this};

  // settings_agents::mojom::AgentsHandlerFactory:
  void CreateAgentsHandler(
      mojo::PendingRemote<settings_agents::mojom::AgentsPage> page,
      mojo::PendingReceiver<settings_agents::mojom::AgentsHandler> handler)
      override;
  void OnAgentsHandlerDisconnected();

  std::unique_ptr<AgentsHandler> agents_handler_;
  mojo::Receiver<settings_agents::mojom::AgentsHandlerFactory>
      agents_handler_factory_receiver_{this};

  // settings_search::mojom::SettingsSearchHandlerFactory:
  void CreateSettingsSearchHandler(
      mojo::PendingReceiver<settings_search::mojom::SettingsSearchHandler>
          handler) override;

  // Declared in this order so that the handler and sections are destroyed
  // before the registry they use.
  std::unique_ptr<settings_search::SettingsSearchRegistry>
      settings_search_registry_;
  std::vector<std::unique_ptr<settings_search::SettingsSection>>
      settings_sections_;
  std::unique_ptr<settings_search::SettingsSearchHandler>
      settings_search_handler_;
  mojo::Receiver<settings_search::mojom::SettingsSearchHandlerFactory>
      settings_search_handler_factory_receiver_{this};

  base::CallbackListSubscription glic_settings_state_subscription_;

  WEB_UI_CONTROLLER_TYPE_DECL();
};

}  // namespace settings

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SETTINGS_UI_H_
