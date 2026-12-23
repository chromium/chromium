// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_APIS_TAB_STRIP_TYPES_TAB_STATES_H_
#define COMPONENTS_BROWSER_APIS_TAB_STRIP_TYPES_TAB_STATES_H_

#include "components/browser_apis/tab_strip/types/tab.h"

namespace tabs_api::types {

struct TabStates {
  bool is_active = false;
  bool is_selected = false;
  bool is_detachable = true;
  bool can_close = true;
  TabUnderlineState glic_underline;
};

}  // namespace tabs_api::types

#endif  // COMPONENTS_BROWSER_APIS_TAB_STRIP_TYPES_TAB_STATES_H_
