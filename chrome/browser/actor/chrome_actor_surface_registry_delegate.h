// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ACTOR_CHROME_ACTOR_SURFACE_REGISTRY_DELEGATE_H_
#define CHROME_BROWSER_ACTOR_CHROME_ACTOR_SURFACE_REGISTRY_DELEGATE_H_

#include "base/memory/raw_ref.h"
#include "base/types/pass_key.h"
#include "chrome/browser/actor/actor_surface_registry.h"

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace actor {

class HeadlessWebContentsManager;

// Chrome's ActorSurfaceRegistry::Delegate. Checks that tabs belong to the
// profile, and creates and destroys the pages behind headless surfaces through
// HeadlessWebContentsManager. Headless pages get the WebContents helpers that a
// tab gets from TabFeatures.
class ChromeActorSurfaceRegistryDelegate
    : public ActorSurfaceRegistry::Delegate {
 public:
  // `headless_manager` must outlive this delegate.
  explicit ChromeActorSurfaceRegistryDelegate(
      HeadlessWebContentsManager& headless_manager);
  ChromeActorSurfaceRegistryDelegate(
      const ChromeActorSurfaceRegistryDelegate&) = delete;
  ChromeActorSurfaceRegistryDelegate& operator=(
      const ChromeActorSurfaceRegistryDelegate&) = delete;
  ~ChromeActorSurfaceRegistryDelegate() override;

  // Lets tests call the HeadlessWebContentsManager methods reserved for this
  // class.
  static base::PassKey<ChromeActorSurfaceRegistryDelegate>
  GetPassKeyForTesting() {
    return base::PassKey<ChromeActorSurfaceRegistryDelegate>();
  }

  // ActorSurfaceRegistry::Delegate:
  bool IsTabInProfile(const tabs::TabInterface& tab) const override;
  content::WebContents* CreateHeadlessWebContents() override;
  void DestroyHeadlessWebContents(content::WebContents* contents) override;

 private:
  const raw_ref<HeadlessWebContentsManager> headless_manager_;
};

}  // namespace actor

#endif  // CHROME_BROWSER_ACTOR_CHROME_ACTOR_SURFACE_REGISTRY_DELEGATE_H_
