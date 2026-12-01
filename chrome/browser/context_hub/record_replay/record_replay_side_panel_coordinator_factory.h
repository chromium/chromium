// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_FACTORY_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_FACTORY_H_

#include <memory>

#include "base/no_destructor.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"

class Profile;

namespace content {
class BrowserContext;
}  // namespace content

namespace context_hub {

class RecordReplaySidePanelCoordinator;

// Factory for creating and retrieving per-profile
// `RecordReplaySidePanelCoordinator` instances when `kRecordReplay` is enabled.
class RecordReplaySidePanelCoordinatorFactory
    : public ProfileKeyedServiceFactory {
 public:
  // Returns the coordinator for `profile`, creating it if `kRecordReplay` is
  // enabled and `profile` is eligible, or `nullptr` otherwise. `profile` may
  // be null.
  static RecordReplaySidePanelCoordinator* GetForProfile(Profile* profile);

  // Returns the existing coordinator for `profile` without creating one, or
  // `nullptr` if none exists. `profile` may be null.
  static RecordReplaySidePanelCoordinator* GetForProfileIfExists(
      Profile* profile);

  static RecordReplaySidePanelCoordinatorFactory* GetInstance();

  RecordReplaySidePanelCoordinatorFactory(
      const RecordReplaySidePanelCoordinatorFactory&) = delete;
  RecordReplaySidePanelCoordinatorFactory& operator=(
      const RecordReplaySidePanelCoordinatorFactory&) = delete;

 private:
  friend base::NoDestructor<RecordReplaySidePanelCoordinatorFactory>;

  RecordReplaySidePanelCoordinatorFactory();
  ~RecordReplaySidePanelCoordinatorFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
  bool ServiceIsCreatedWithBrowserContext() const override;
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_RECORD_REPLAY_SIDE_PANEL_COORDINATOR_FACTORY_H_
