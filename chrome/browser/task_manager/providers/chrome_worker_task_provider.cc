// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/task_manager/providers/chrome_worker_task_provider.h"

#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "content/public/browser/browser_thread.h"

namespace task_manager {

ChromeWorkerTaskProvider::ChromeWorkerTaskProvider() = default;

ChromeWorkerTaskProvider::~ChromeWorkerTaskProvider() = default;

void ChromeWorkerTaskProvider::OnProfileAdded(Profile* profile) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  // It is possible for this method to be called multiple times for the same
  // profile, if the profile loads an extension during initialization which also
  // triggers this logic path. https://crbug.com/40682007.
  if (observed_profiles_.IsObservingSource(profile)) {
    return;
  }

  observed_profiles_.AddObservation(profile);
  AddBrowserContext(profile);
}

void ChromeWorkerTaskProvider::OnProfileManagerDestroying() {
  profile_manager_observation_.Reset();
}

void ChromeWorkerTaskProvider::OnOffTheRecordProfileCreated(
    Profile* off_the_record) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  OnProfileAdded(off_the_record);
}

void ChromeWorkerTaskProvider::OnProfileWillBeDestroyed(Profile* profile) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  observed_profiles_.RemoveObservation(profile);
  RemoveBrowserContext(profile);
}

void ChromeWorkerTaskProvider::StartObservingBrowserContexts() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  if (ProfileManager* profile_manager = g_browser_process->profile_manager()) {
    profile_manager_observation_.Observe(profile_manager);

    auto loaded_profiles = profile_manager->GetLoadedProfiles();
    for (auto* profile : loaded_profiles) {
      OnProfileAdded(profile);

      // If any off-the-record profile exists, we have to check them and create
      // the tasks if there are any.
      for (Profile* otr : profile->GetAllOffTheRecordProfiles()) {
        OnProfileAdded(otr);
      }
    }
  }
}

void ChromeWorkerTaskProvider::StopObservingBrowserContexts() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M162);

  // Stop observing profile creation and destruction.
  profile_manager_observation_.Reset();
  observed_profiles_.RemoveAllObservations();
}

}  // namespace task_manager
