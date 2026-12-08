// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_PEDAL_IMPLEMENTATIONS_H_
#define CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_PEDAL_IMPLEMENTATIONS_H_

#include <unordered_map>

#include "base/memory/scoped_refptr.h"
#include "components/omnibox/browser/actions/omnibox_pedal.h"
#include "components/omnibox/browser/actions/omnibox_pedal_concepts.h"

// Profile type for configuring Omnibox pedal implementations.
enum class OmniboxPedalProfileType {
  kRegular,
  kOtrWithRegularParent,
  kGuest,
};

// Off-the-record profile type (Incognito vs Enterprise Isolated Mode).
enum class OmniboxPedalOtrType {
  kIncognito,
  kIsolated,
};

// Returns the full set of encapsulated OmniboxPedal implementations.
std::unordered_map<OmniboxPedalId, scoped_refptr<OmniboxPedal>>
GetPedalImplementations(
    OmniboxPedalProfileType profile_type = OmniboxPedalProfileType::kRegular,
    OmniboxPedalOtrType otr_type = OmniboxPedalOtrType::kIncognito,
    bool testing = false);

#endif  // CHROME_BROWSER_UI_OMNIBOX_OMNIBOX_PEDAL_IMPLEMENTATIONS_H_
