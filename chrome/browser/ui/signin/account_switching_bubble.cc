// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/signin/account_switching_bubble.h"

AccountSwitchingBubbleData::AccountData::AccountData() = default;
AccountSwitchingBubbleData::AccountData::AccountData(const AccountData&) =
    default;
AccountSwitchingBubbleData::AccountData&
AccountSwitchingBubbleData::AccountData::operator=(const AccountData&) =
    default;
AccountSwitchingBubbleData::AccountData::AccountData(AccountData&&) noexcept =
    default;
AccountSwitchingBubbleData::AccountData&
AccountSwitchingBubbleData::AccountData::operator=(AccountData&&) noexcept =
    default;
AccountSwitchingBubbleData::AccountData::~AccountData() = default;

AccountSwitchingBubbleData::AccountSwitchingBubbleData() = default;
AccountSwitchingBubbleData::AccountSwitchingBubbleData(
    const AccountSwitchingBubbleData&) = default;
AccountSwitchingBubbleData& AccountSwitchingBubbleData::operator=(
    const AccountSwitchingBubbleData&) = default;
AccountSwitchingBubbleData::AccountSwitchingBubbleData(
    AccountSwitchingBubbleData&&) noexcept = default;
AccountSwitchingBubbleData& AccountSwitchingBubbleData::operator=(
    AccountSwitchingBubbleData&&) noexcept = default;
AccountSwitchingBubbleData::~AccountSwitchingBubbleData() = default;
