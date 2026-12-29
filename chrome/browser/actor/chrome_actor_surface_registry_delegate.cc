// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/chrome_actor_surface_registry_delegate.h"

#include "base/check.h"
#include "chrome/browser/actor/headless_web_contents_manager.h"
#include "chrome/browser/password_manager/chrome_password_manager_client.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/autofill/autofill_client_provider.h"
#include "chrome/browser/ui/autofill/autofill_client_provider_factory.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace actor {

namespace {

content::BrowserContext* GetBrowserContextForTab(
    const tabs::TabInterface& tab) {
  if (tab.GetProfile()) {
    return tab.GetProfile();
  }
  return tab.GetContents() ? tab.GetContents()->GetBrowserContext() : nullptr;
}

// Attaches to a headless page the WebContents helpers that actor tools depend
// on. A tab gets these from TabFeatures. Must run before the page's first
// navigation, so the helpers see every frame and form. Helpers that already
// exist are kept.
void AttachHelpers(content::WebContents* contents) {
  Profile* profile = Profile::FromBrowserContext(contents->GetBrowserContext());
  CHECK(profile);

  // Same autofill and password manager setup as TabFeatures::Init().
  autofill::AutofillClientProvider& autofill_client_provider =
      autofill::AutofillClientProviderFactory::GetForProfile(profile);
  autofill_client_provider.CreateClientForWebContents(contents);
  if (!autofill_client_provider.uses_platform_autofill()) {
    ChromePasswordManagerClient::CreateForWebContents(contents);
  }
}

}  // namespace

ChromeActorSurfaceRegistryDelegate::ChromeActorSurfaceRegistryDelegate(
    HeadlessWebContentsManager& headless_manager)
    : headless_manager_(headless_manager) {}

ChromeActorSurfaceRegistryDelegate::~ChromeActorSurfaceRegistryDelegate() =
    default;

bool ChromeActorSurfaceRegistryDelegate::IsTabInProfile(
    const tabs::TabInterface& tab) const {
  return GetBrowserContextForTab(tab) == headless_manager_->browser_context();
}

content::WebContents*
ChromeActorSurfaceRegistryDelegate::CreateHeadlessWebContents() {
  content::WebContents* contents = headless_manager_->Create(
      base::PassKey<ChromeActorSurfaceRegistryDelegate>());
  AttachHelpers(contents);
  return contents;
}

void ChromeActorSurfaceRegistryDelegate::DestroyHeadlessWebContents(
    content::WebContents* contents) {
  headless_manager_->Destroy(
      contents, base::PassKey<ChromeActorSurfaceRegistryDelegate>());
}

}  // namespace actor
