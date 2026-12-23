// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIGNIN_INTERNALS_UI_H_
#define CHROME_BROWSER_UI_WEBUI_SIGNIN_INTERNALS_UI_H_

#include "base/values.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "components/signin/public/base/signin_buildflags.h"
#include "components/signin/public/browser/about_signin_internals.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/browser/webui_config.h"

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
#include <map>
#include <vector>

#include "mojo/public/cpp/bindings/receiver.h"
#include "net/device_bound_sessions/session_display.h"
#include "net/device_bound_sessions/session_key.h"
#include "services/network/public/mojom/device_bound_sessions.mojom.h"

namespace net::device_bound_sessions {
struct SessionEvent;
}  // namespace net::device_bound_sessions
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

class SignInInternalsUI;

class SignInInternalsUIConfig
    : public content::DefaultWebUIConfig<SignInInternalsUI> {
 public:
  SignInInternalsUIConfig()
      : DefaultWebUIConfig(content::kChromeUIScheme,
                           chrome::kChromeUISignInInternalsHost) {}
};

// The implementation for the chrome://signin-internals page.
class SignInInternalsUI : public content::WebUIController {
 public:
  explicit SignInInternalsUI(content::WebUI* web_ui);
  ~SignInInternalsUI() override;

  SignInInternalsUI(const SignInInternalsUI&) = delete;
  SignInInternalsUI& operator=(const SignInInternalsUI&) = delete;
};

class SignInInternalsHandler
    : public content::WebUIMessageHandler,
#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
      public network::mojom::DeviceBoundSessionEventObserver,
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
      public AboutSigninInternals::Observer {
 public:
  SignInInternalsHandler();
  ~SignInInternalsHandler() override;

  SignInInternalsHandler(const SignInInternalsHandler&) = delete;
  SignInInternalsHandler& operator=(const SignInInternalsHandler&) = delete;

  // content::WebUIMessageHandler:
  void RegisterMessages() override;
  void OnJavascriptAllowed() override;
  void OnJavascriptDisallowed() override;

  void HandleGetSignInInfo(const base::ListValue& args);

  // Handles requests to override the value of an account capability.
  //
  // Expects a list with three elements:
  // 1. The account ID string.
  // 2. The capability name string.
  // 3. The override value string ("True", "False", "Unknown", or "").
  void HandleOverrideCapability(const base::ListValue& args);

  // AboutSigninInternals::Observer::OnSigninStateChanged implementation.
  void OnSigninStateChanged(const base::DictValue& info) override;

  // Notification that the cookie accounts are ready to be displayed.
  void OnCookieAccountsFetched(const base::DictValue& info) override;

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
  // network::mojom::DeviceBoundSessionEventObserver:
  void AddDeviceBoundSessionDisplays(
      const std::vector<net::device_bound_sessions::SessionDisplay>&
          session_displays) override;
  void OnDeviceBoundSessionEventReceived(
      const net::device_bound_sessions::SessionEvent& event) override;
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

 private:
  void AddAccountCapabilitiesOverridesInfo(base::DictValue& signin_status);
  void NotifySigninStateChanged(base::DictValue signin_status);

#if BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)
  void NotifySigninStateChanged();
  void OnDeviceBoundSessionObserverDisconnected();

  std::map<net::device_bound_sessions::SessionKey::Id,
           net::device_bound_sessions::SessionDisplay>
      standard_bound_sessions_;
  mojo::Receiver<network::mojom::DeviceBoundSessionEventObserver>
      device_bound_session_observer_receiver_{this};
#endif  // BUILDFLAG(ENABLE_BOUND_SESSION_CREDENTIALS)

  base::ScopedObservation<AboutSigninInternals, AboutSigninInternals::Observer>
      about_signin_internals_observeration_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIGNIN_INTERNALS_UI_H_
