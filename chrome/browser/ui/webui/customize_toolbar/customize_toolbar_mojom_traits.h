// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_MOJOM_TRAITS_H_
#define CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_MOJOM_TRAITS_H_

#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar.mojom-shared.h"
#include "mojo/public/cpp/bindings/enum_traits.h"

namespace mojo {

template <>
struct EnumTraits<side_panel::customize_chrome::mojom::AgentEntryPointPosition,
                  agents::prefs::EntryPointPosition> {
  static side_panel::customize_chrome::mojom::AgentEntryPointPosition ToMojom(
      agents::prefs::EntryPointPosition input);
  static agents::prefs::EntryPointPosition FromMojom(
      side_panel::customize_chrome::mojom::AgentEntryPointPosition input);
};

template <>
struct EnumTraits<side_panel::customize_chrome::mojom::AgentLeftClickAction,
                  agents::prefs::LeftClickAction> {
  static side_panel::customize_chrome::mojom::AgentLeftClickAction ToMojom(
      agents::prefs::LeftClickAction input);
  static agents::prefs::LeftClickAction FromMojom(
      side_panel::customize_chrome::mojom::AgentLeftClickAction input);
};

template <>
struct EnumTraits<side_panel::customize_chrome::mojom::AgentHoverBehavior,
                  agents::prefs::HoverBehavior> {
  static side_panel::customize_chrome::mojom::AgentHoverBehavior ToMojom(
      agents::prefs::HoverBehavior input);
  static agents::prefs::HoverBehavior FromMojom(
      side_panel::customize_chrome::mojom::AgentHoverBehavior input);
};

template <>
struct EnumTraits<side_panel::customize_chrome::mojom::AgentTabIndicatorStyle,
                  agents::prefs::TabIndicatorStyle> {
  static side_panel::customize_chrome::mojom::AgentTabIndicatorStyle ToMojom(
      agents::prefs::TabIndicatorStyle input);
  static agents::prefs::TabIndicatorStyle FromMojom(
      side_panel::customize_chrome::mojom::AgentTabIndicatorStyle input);
};

template <>
struct EnumTraits<side_panel::customize_chrome::mojom::AgentFlyoutContent,
                  agents::prefs::FlyoutContent> {
  static side_panel::customize_chrome::mojom::AgentFlyoutContent ToMojom(
      agents::prefs::FlyoutContent input);
  static agents::prefs::FlyoutContent FromMojom(
      side_panel::customize_chrome::mojom::AgentFlyoutContent input);
};

}  // namespace mojo

#endif  // CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_MOJOM_TRAITS_H_
