// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_INTERNALS_GLIC_INTERNALS_PAGE_HANDLER_H_
#define CHROME_BROWSER_GLIC_INTERNALS_GLIC_INTERNALS_PAGE_HANDLER_H_

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/glic/internals/glic_internals.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"

namespace content {
class WebContents;
class BrowserContext;
}  // namespace content

namespace glic {
class GlicInstance;
class GlicKeyedService;

// Handles the Mojo requests coming from the Glic Internals WebUI.
class GlicInternalsPageHandler : public glic::mojom::InternalsPageHandler {
 public:
  GlicInternalsPageHandler(
      content::WebContents* webui_contents,
      mojo::PendingReceiver<glic::mojom::InternalsPageHandler> receiver);

  GlicInternalsPageHandler(const GlicInternalsPageHandler&) = delete;
  GlicInternalsPageHandler& operator=(const GlicInternalsPageHandler&) = delete;

  ~GlicInternalsPageHandler() override;

  // glic::mojom::InternalsPageHandler implementation.
  void GetInternalsDataPayload(
      GetInternalsDataPayloadCallback callback) override;

  void SetGuestUrlPreset(mojom::GuestUrlPreset preset,
                         SetGuestUrlPresetCallback callback) override;

  void SetGuestUrlPresets(const GURL& autopush_url,
                          const GURL& staging_url,
                          const GURL& preprod_url,
                          const GURL& prod_url,
                          SetGuestUrlPresetsCallback callback) override;

  void TriggerInvokeFromInternalsAction(
      mojom::TriggerInvokeFromInternalsOptionsPtr options,
      TriggerInvokeFromInternalsActionCallback callback) override;

  void GetOpenTabs(GetOpenTabsCallback callback) override;

  void SetWebContinuityOriginatingHostUrlPreset(
      const GURL& web_continuity_originating_host_url) override;

  void SetShowErrorAllowed(bool allowed) override;

  void ShowExperimentalOptIn() override;

  void RevokeExperimentalTriggeringConsent() override;

  void RevokeGlicConsent() override;

  void RevokeActuationConsent() override;
  void SetHotkeyGlobalScopeMigratedV2(bool migrated) override;
  void SetUiLocaleOverride(const std::string& locale,
                           SetUiLocaleOverrideCallback callback) override;
  void SetGuestUrlQueryParams(const std::string& query_params) override;
  void RestartBrowser() override;

 private:
  void OnInvokeSuccess(TriggerInvokeFromInternalsActionCallback callback,
                       bool take_screenshot,
                       mojom::ScreenshotTestKeyConfigurationPtr key_config);
  GlicKeyedService* GetGlicService();

  raw_ptr<content::WebContents> webui_contents_;
  raw_ptr<content::BrowserContext> browser_context_;
  mojo::Receiver<glic::mojom::InternalsPageHandler> receiver_;

  base::WeakPtr<GlicInstance> active_test_instance_;
  // Keeps the page of the latest headless invocation (kTargetSurface with
  // headless_actuation) alive. The next headless invocation, or the
  // destruction of this handler, destroys that page through
  // ActorKeyedService::DestroyHeadlessActorSurface().
  std::optional<actor::ScopedHeadlessActorSurface> headless_surface_;
  base::WeakPtrFactory<GlicInternalsPageHandler> weak_ptr_factory_{this};
};

}  // namespace glic
#endif  // CHROME_BROWSER_GLIC_INTERNALS_GLIC_INTERNALS_PAGE_HANDLER_H_
