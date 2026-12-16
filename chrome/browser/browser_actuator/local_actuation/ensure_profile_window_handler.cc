// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/local_actuation/ensure_profile_window_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "chrome/browser/browser_actuator/local_actuation/profile_dir_validation.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/lifetime/browser_shutdown.h"
#include "chrome/browser/profiles/nuke_profile_directory_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_attributes_entry.h"
#include "chrome/browser/profiles/profile_attributes_storage.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profiles_state.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/desktop_browser_window_capabilities.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/pref_names.h"
#include "components/browser_actuator/local_actuation/proto/local_actuation_ipc.pb.h"
#include "components/prefs/pref_service.h"
#include "ui/base/base_window.h"

namespace browser_actuator {

namespace {

bool IsBrowserShuttingDown() {
  return !g_browser_process || g_browser_process->IsShuttingDown() ||
         browser_shutdown::HasShutdownStarted() ||
         browser_shutdown::IsTryingToQuit();
}

bool IsGuestModeEnforced() {
  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  return local_state &&
         profiles::IsGuestModeRequested(*base::CommandLine::ForCurrentProcess(),
                                        local_state,
                                        /*show_warning=*/false);
}

ProfileManager* GetProfileManager() {
  return g_browser_process ? g_browser_process->profile_manager() : nullptr;
}

bool OpenEmptyWindow(Profile* profile) {
  return chrome::OpenEmptyWindow(profile) != nullptr;
}

void SendError(EnsureProfileWindowHandler::ReplyCallback reply,
               LocalActuationResponse::Error error) {
  LocalActuationResponse response;
  response.set_error(error);
  std::move(reply).Run(std::move(response));
}

void SendOutcome(EnsureProfileWindowHandler::ReplyCallback reply,
                 EnsureProfileWindowResponse::Outcome outcome) {
  LocalActuationResponse response;
  response.mutable_ensure_profile_window()->set_outcome(outcome);
  std::move(reply).Run(std::move(response));
}

bool IsProfilePathEligible(ProfileManager& profile_manager,
                           const base::FilePath& profile_path) {
  if (IsProfileDirectoryMarkedForDeletion(profile_path)) {
    return false;
  }

  const ProfileAttributesEntry* entry =
      profile_manager.GetProfileAttributesStorage()
          .GetProfileAttributesWithPath(profile_path);
  if (!entry || entry->IsOmitted() || entry->IsEphemeral() ||
      entry->IsSigninRequired()) {
    return false;
  }

  return true;
}

// Returns the most recently activated normal, non-closing browser window for
// `profile` across all Spaces.
BrowserWindowInterface* FindNormalWindowForProfile(Profile* profile) {
  ProfileBrowserCollection* browsers =
      ProfileBrowserCollection::GetForProfile(profile);
  if (!browsers) {
    return nullptr;
  }

  BrowserWindowInterface* match = nullptr;
  browsers->ForEach(
      [&](BrowserWindowInterface* browser) {
        DesktopBrowserWindowCapabilities* capabilities =
            browser->capabilities();
        if (browser->GetType() == BrowserWindowInterface::TYPE_NORMAL &&
            !browser->IsDeleteScheduled() &&
            (!capabilities || !capabilities->IsAttemptingToCloseBrowser()) &&
            browser->GetWindow()) {
          match = browser;
          return false;
        }
        return true;
      },
      BrowserCollection::Order::kActivation);
  return match;
}

}  // namespace

EnsureProfileWindowHandler::EnsureProfileWindowHandler()
    : EnsureProfileWindowHandler(base::BindRepeating(&OpenEmptyWindow)) {}

// static
std::unique_ptr<EnsureProfileWindowHandler>
EnsureProfileWindowHandler::CreateForTesting(
    NewWindowCallback new_window_callback) {
  CHECK_IS_TEST();
  return base::WrapUnique(
      new EnsureProfileWindowHandler(std::move(new_window_callback)));
}

EnsureProfileWindowHandler::EnsureProfileWindowHandler(
    NewWindowCallback new_window_callback)
    : new_window_callback_(std::move(new_window_callback)) {}

EnsureProfileWindowHandler::~EnsureProfileWindowHandler() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void EnsureProfileWindowHandler::Handle(
    const EnsureProfileWindowRequest& request,
    ReplyCallback reply) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  const std::optional<base::FilePath> validated_dir =
      ValidateProfileDirectoryName(request.profile_dir());
  if (!validated_dir) {
    SendError(std::move(reply), LocalActuationResponse::INVALID_REQUEST);
    return;
  }

  if (IsBrowserShuttingDown() || IsGuestModeEnforced()) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  ProfileManager* profile_manager = GetProfileManager();
  if (!profile_manager) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  const base::FilePath profile_path =
      profile_manager->user_data_dir().Append(*validated_dir);
  if (!IsProfilePathEligible(*profile_manager, profile_path)) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  profile_manager->LoadProfileByPath(
      profile_path, /*incognito=*/false,
      base::BindOnce(&EnsureProfileWindowHandler::OnProfileLoaded,
                     weak_ptr_factory_.GetWeakPtr(), profile_path,
                     std::move(reply)));
}

void EnsureProfileWindowHandler::OnProfileLoaded(base::FilePath profile_path,
                                                 ReplyCallback reply,
                                                 Profile* profile) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (IsBrowserShuttingDown() || IsGuestModeEnforced()) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  ProfileManager* profile_manager = GetProfileManager();
  if (!profile || !profile_manager ||
      !IsProfilePathEligible(*profile_manager, profile_path) ||
      !profile->IsRegularProfile() || profile->ShutdownStarted() ||
      (profile->GetPrefs() &&
       profile->GetPrefs()->GetBoolean(prefs::kForceEphemeralProfiles))) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  if (GetBrowserWindowCreationStatusForProfile(*profile) !=
      BrowserWindowInterface::CreationStatus::kOk) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }

  if (BrowserWindowInterface* browser = FindNormalWindowForProfile(profile)) {
    browser->GetWindow()->Activate();
    SendOutcome(std::move(reply), EnsureProfileWindowResponse::WINDOW_READY);
    return;
  }

  if (!new_window_callback_.Run(profile)) {
    SendOutcome(std::move(reply),
                EnsureProfileWindowResponse::PROFILE_UNAVAILABLE);
    return;
  }
  SendOutcome(std::move(reply), EnsureProfileWindowResponse::WINDOW_READY);
}

}  // namespace browser_actuator
