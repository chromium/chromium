// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/peripheral_notification/peripheral_data_access_util.h"

#include "base/check_deref.h"
#include "chromeos/ash/components/install_attributes/install_attributes.h"
#include "components/session_manager/core/session.h"
#include "components/session_manager/core/session_manager.h"
#include "components/user_manager/user.h"
#include "components/user_manager/user_type.h"

namespace ash {

bool CanUserWriteDevicePeripheralDataAccessPref(
    const user_manager::User& user) {
  if (!InstallAttributes::Get()->IsEnterpriseManaged()) {
    return false;
  }
  if (user.GetType() != user_manager::UserType::kRegular) {
    return false;
  }
  return CHECK_DEREF(
             session_manager::SessionManager::Get()->GetPrimarySession())
             .account_id() == user.GetAccountId();
}

}  // namespace ash
