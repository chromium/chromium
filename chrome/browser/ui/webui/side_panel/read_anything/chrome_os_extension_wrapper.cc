// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/chrome_os_extension_wrapper.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_extension_constants.h"
#include "ash/public/cpp/session/session_controller.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/service_worker_external_request_timeout_type.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/process_manager.h"

ChromeOsExtensionWrapper::ChromeOsExtensionWrapper() = default;
ChromeOsExtensionWrapper::~ChromeOsExtensionWrapper() = default;

void ChromeOsExtensionWrapper::ActivateSpeechEngine(Profile* profile) {
  UpdateSpeechEngineKeepaliveCount(profile, /*increment=*/true);
}

void ChromeOsExtensionWrapper::ReleaseSpeechEngine(Profile* profile) {
  UpdateSpeechEngineKeepaliveCount(profile, /*increment=*/false);
}

void ChromeOsExtensionWrapper::UpdateSpeechEngineKeepaliveCount(
    Profile* profile,
    bool increment) {
  if (!extensions::ExtensionRegistry::Get(profile)
           ->enabled_extensions()
           .Contains(extension_misc::kGoogleSpeechSynthesisExtensionId)) {
    return;
  }

  extensions::ProcessManager* process_manager =
      extensions::ProcessManager::Get(profile);
  if (increment) {
    std::vector<extensions::WorkerId> all_worker_ids =
        process_manager->GetServiceWorkersForExtension(
            extension_misc::kGoogleSpeechSynthesisExtensionId);
    for (const extensions::WorkerId& worker_id : all_worker_ids) {
      base::Uuid uuid = process_manager->IncrementServiceWorkerKeepaliveCount(
          worker_id,
          content::ServiceWorkerExternalRequestTimeoutType::kDoesNotTimeout,
          extensions::Activity::Type::ACCESSIBILITY, std::string());
      keepalive_uuids_[worker_id] = uuid;
    }
  } else {
    for (const auto& [worker_id, uuid] : keepalive_uuids_) {
      process_manager->DecrementServiceWorkerKeepaliveCount(
          worker_id, uuid, extensions::Activity::Type::ACCESSIBILITY,
          std::string());
    }
  }
}

void ChromeOsExtensionWrapper::RequestLanguageInfo(
    const std::string& language,
    GetPackStateCallback callback) {
  LanguagePackManager::GetPackState(ash::language_packs::kTtsFeatureId,
                                    language, std::move(callback));
}

void ChromeOsExtensionWrapper::RequestLanguageInstall(
    const std::string& language,
    OnInstallCompleteCallback callback) {
  LanguagePackManager::InstallPack(ash::language_packs::kTtsFeatureId, language,
                                   std::move(callback));
}
#endif
