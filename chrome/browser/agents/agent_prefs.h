// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
#define CHROME_BROWSER_AGENTS_AGENT_PREFS_H_

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace agents::prefs {

// Boolean preference controlling whether agent permission requests are
// auto-approved without prompting the user.
inline constexpr char kAgentsAutoApprovePermissions[] =
    "agents.auto_approve_permissions";

// Registers profile preferences for agents.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

}  // namespace agents::prefs

#endif  // CHROME_BROWSER_AGENTS_AGENT_PREFS_H_
