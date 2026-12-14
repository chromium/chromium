// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TASK_MANAGER_PROVIDERS_CHROME_WORKER_TASK_PROVIDER_H_
#define CHROME_BROWSER_TASK_MANAGER_PROVIDERS_CHROME_WORKER_TASK_PROVIDER_H_

#include "base/scoped_multi_source_observation.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager_observer.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/task_manager/providers/worker_task_provider.h"

class ProfileManager;

namespace task_manager {

// Shows the workers of all loaded profiles, including their off-the-record
// profiles.
class ChromeWorkerTaskProvider : public WorkerTaskProvider,
                                 public ProfileManagerObserver,
                                 public ProfileObserver {
 public:
  ChromeWorkerTaskProvider();
  ~ChromeWorkerTaskProvider() override;

  ChromeWorkerTaskProvider(const ChromeWorkerTaskProvider&) = delete;
  ChromeWorkerTaskProvider& operator=(const ChromeWorkerTaskProvider&) = delete;

  // ProfileManagerObserver:
  void OnProfileAdded(Profile* profile) override;
  void OnProfileManagerDestroying() override;

  // ProfileObserver:
  void OnOffTheRecordProfileCreated(Profile* off_the_record) override;
  void OnProfileWillBeDestroyed(Profile* profile) override;

 private:
  // WorkerTaskProvider:
  void StartObservingBrowserContexts() override;
  void StopObservingBrowserContexts() override;

  base::ScopedMultiSourceObservation<Profile, ProfileObserver>
      observed_profiles_{this};
  base::ScopedObservation<ProfileManager, ProfileManagerObserver>
      profile_manager_observation_{this};
};

}  // namespace task_manager

#endif  // CHROME_BROWSER_TASK_MANAGER_PROVIDERS_CHROME_WORKER_TASK_PROVIDER_H_
