// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/public/cpp/test/test_coral_delegate.h"

#include <cstddef>
#include <string>
#include <vector>

#include "ash/public/cpp/scanner/scanner_delegate.h"
#include "base/functional/callback.h"
#include "base/i18n/language_tag.h"
#include "chromeos/ash/services/coral/public/mojom/coral_service.mojom.h"

namespace ash {

TestCoralDelegate::TestCoralDelegate() = default;

TestCoralDelegate::~TestCoralDelegate() = default;

void TestCoralDelegate::LaunchPostLoginGroup(coral::mojom::GroupPtr group) {}

void TestCoralDelegate::MoveTabsInGroupToNewDesk(
    const std::vector<coral::mojom::Tab>& tabs,
    size_t src_desk_index) {}

int TestCoralDelegate::GetChromeDefaultRestoreId() {
  return 0;
}

void TestCoralDelegate::OpenFeedbackDialog(
    const std::string& group_description,
    ScannerDelegate::SendFeedbackCallback send_feedback_callback) {}

bool TestCoralDelegate::GetGenAILocationAvailability() {
  return true;
}

base::i18n::LanguageTag TestCoralDelegate::GetSystemLanguage() {
  return base::i18n::GetKnownLanguageTag("en");
}

}  // namespace ash
