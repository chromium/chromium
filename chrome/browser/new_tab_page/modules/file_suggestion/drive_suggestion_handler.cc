// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_suggestion_handler.h"

#include <utility>

#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service.h"
#include "chrome/browser/new_tab_page/modules/file_suggestion/drive_service_factory.h"
#include "chrome/browser/new_tab_page/new_tab_page_util.h"
#include "chrome/browser/profiles/profile.h"

DriveSuggestionHandler::DriveSuggestionHandler(
    mojo::PendingReceiver<file_suggestion::mojom::DriveSuggestionHandler>
        handler,
    Profile* profile)
    : handler_(this, std::move(handler)), profile_(profile) {}

DriveSuggestionHandler::~DriveSuggestionHandler() = default;

void DriveSuggestionHandler::GetFiles(GetFilesCallback callback) {
  const DriveService::Backend backend =
      (ntp::IsWidgetPlatformEnabled(profile_->GetPrefs()) &&
       !ntp::IsManagedProfile(profile_))
          ? DriveService::Backend::kConsumerDriveApi
          : DriveService::Backend::kItemSuggest;
  DriveServiceFactory::GetForProfile(profile_)->GetDriveFiles(
      std::move(callback), backend);
}
