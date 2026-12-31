// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar_mojom_traits.h"

#include "base/notreached.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar.mojom-shared.h"

namespace mojo {

// static
side_panel::customize_chrome::mojom::AgentEntryPointPosition
EnumTraits<side_panel::customize_chrome::mojom::AgentEntryPointPosition,
           agents::prefs::EntryPointPosition>::
    ToMojom(agents::prefs::EntryPointPosition input) {
  using MojoPosition =
      side_panel::customize_chrome::mojom::AgentEntryPointPosition;
  switch (input) {
    case agents::prefs::EntryPointPosition::kLeftOfOmnibox:
      return MojoPosition::kLeftOfOmnibox;
    case agents::prefs::EntryPointPosition::kRightOfOmnibox:
      return MojoPosition::kRightOfOmnibox;
    case agents::prefs::EntryPointPosition::kTabStrip:
      return MojoPosition::kTabStrip;
    case agents::prefs::EntryPointPosition::kFollowGlic:
      return MojoPosition::kFollowGlic;
  }
  NOTREACHED();
}

// static
agents::prefs::EntryPointPosition
EnumTraits<side_panel::customize_chrome::mojom::AgentEntryPointPosition,
           agents::prefs::EntryPointPosition>::
    FromMojom(
        side_panel::customize_chrome::mojom::AgentEntryPointPosition input) {
  using MojoPosition =
      side_panel::customize_chrome::mojom::AgentEntryPointPosition;
  switch (input) {
    case MojoPosition::kLeftOfOmnibox:
      return agents::prefs::EntryPointPosition::kLeftOfOmnibox;
    case MojoPosition::kRightOfOmnibox:
      return agents::prefs::EntryPointPosition::kRightOfOmnibox;
    case MojoPosition::kTabStrip:
      return agents::prefs::EntryPointPosition::kTabStrip;
    case MojoPosition::kFollowGlic:
      return agents::prefs::EntryPointPosition::kFollowGlic;
  }
  NOTREACHED();
}

// static
side_panel::customize_chrome::mojom::AgentLeftClickAction EnumTraits<
    side_panel::customize_chrome::mojom::AgentLeftClickAction,
    agents::prefs::LeftClickAction>::ToMojom(agents::prefs::LeftClickAction
                                                 input) {
  using MojoAction = side_panel::customize_chrome::mojom::AgentLeftClickAction;
  switch (input) {
    case agents::prefs::LeftClickAction::kOpenFlyout:
      return MojoAction::kOpenFlyout;
    case agents::prefs::LeftClickAction::kNewFullScreenChat:
      return MojoAction::kNewFullScreenChat;
    case agents::prefs::LeftClickAction::kChatAboutCurrentTab:
      return MojoAction::kChatAboutCurrentTab;
  }
  NOTREACHED();
}

// static
agents::prefs::LeftClickAction
EnumTraits<side_panel::customize_chrome::mojom::AgentLeftClickAction,
           agents::prefs::LeftClickAction>::
    FromMojom(side_panel::customize_chrome::mojom::AgentLeftClickAction input) {
  using MojoAction = side_panel::customize_chrome::mojom::AgentLeftClickAction;
  switch (input) {
    case MojoAction::kOpenFlyout:
      return agents::prefs::LeftClickAction::kOpenFlyout;
    case MojoAction::kNewFullScreenChat:
      return agents::prefs::LeftClickAction::kNewFullScreenChat;
    case MojoAction::kChatAboutCurrentTab:
      return agents::prefs::LeftClickAction::kChatAboutCurrentTab;
  }
  NOTREACHED();
}

// static
side_panel::customize_chrome::mojom::AgentHoverBehavior EnumTraits<
    side_panel::customize_chrome::mojom::AgentHoverBehavior,
    agents::prefs::HoverBehavior>::ToMojom(agents::prefs::HoverBehavior input) {
  using MojoBehavior = side_panel::customize_chrome::mojom::AgentHoverBehavior;
  switch (input) {
    case agents::prefs::HoverBehavior::kOff:
      return MojoBehavior::kOff;
    case agents::prefs::HoverBehavior::kOpenFlyoutNotPersistent:
      return MojoBehavior::kOpenFlyoutNotPersistent;
    case agents::prefs::HoverBehavior::kOpenFlyoutPermanent:
      return MojoBehavior::kOpenFlyoutPermanent;
  }
  NOTREACHED();
}

// static
agents::prefs::HoverBehavior
EnumTraits<side_panel::customize_chrome::mojom::AgentHoverBehavior,
           agents::prefs::HoverBehavior>::
    FromMojom(side_panel::customize_chrome::mojom::AgentHoverBehavior input) {
  using MojoBehavior = side_panel::customize_chrome::mojom::AgentHoverBehavior;
  switch (input) {
    case MojoBehavior::kOff:
      return agents::prefs::HoverBehavior::kOff;
    case MojoBehavior::kOpenFlyoutNotPersistent:
      return agents::prefs::HoverBehavior::kOpenFlyoutNotPersistent;
    case MojoBehavior::kOpenFlyoutPermanent:
      return agents::prefs::HoverBehavior::kOpenFlyoutPermanent;
  }
  NOTREACHED();
}

// static
side_panel::customize_chrome::mojom::AgentTabIndicatorStyle EnumTraits<
    side_panel::customize_chrome::mojom::AgentTabIndicatorStyle,
    agents::prefs::TabIndicatorStyle>::ToMojom(agents::prefs::TabIndicatorStyle
                                                   input) {
  using MojoStyle = side_panel::customize_chrome::mojom::AgentTabIndicatorStyle;
  switch (input) {
    case agents::prefs::TabIndicatorStyle::kRightOfTab:
      return MojoStyle::kRightOfTab;
    case agents::prefs::TabIndicatorStyle::kLeftOfFavicon:
      return MojoStyle::kLeftOfFavicon;
    case agents::prefs::TabIndicatorStyle::kAroundFavicon:
      return MojoStyle::kAroundFavicon;
    case agents::prefs::TabIndicatorStyle::kAroundTab:
      return MojoStyle::kAroundTab;
  }
  NOTREACHED();
}

// static
agents::prefs::TabIndicatorStyle
EnumTraits<side_panel::customize_chrome::mojom::AgentTabIndicatorStyle,
           agents::prefs::TabIndicatorStyle>::
    FromMojom(
        side_panel::customize_chrome::mojom::AgentTabIndicatorStyle input) {
  using MojoStyle = side_panel::customize_chrome::mojom::AgentTabIndicatorStyle;
  switch (input) {
    case MojoStyle::kRightOfTab:
      return agents::prefs::TabIndicatorStyle::kRightOfTab;
    case MojoStyle::kLeftOfFavicon:
      return agents::prefs::TabIndicatorStyle::kLeftOfFavicon;
    case MojoStyle::kAroundFavicon:
      return agents::prefs::TabIndicatorStyle::kAroundFavicon;
    case MojoStyle::kAroundTab:
      return agents::prefs::TabIndicatorStyle::kAroundTab;
  }
  NOTREACHED();
}

// static
side_panel::customize_chrome::mojom::AgentFlyoutContent EnumTraits<
    side_panel::customize_chrome::mojom::AgentFlyoutContent,
    agents::prefs::FlyoutContent>::ToMojom(agents::prefs::FlyoutContent input) {
  using MojoContent = side_panel::customize_chrome::mojom::AgentFlyoutContent;
  switch (input) {
    case agents::prefs::FlyoutContent::kChrome:
      return MojoContent::kChrome;
    case agents::prefs::FlyoutContent::kAgent:
      return MojoContent::kAgent;
  }
  NOTREACHED();
}

// static
agents::prefs::FlyoutContent
EnumTraits<side_panel::customize_chrome::mojom::AgentFlyoutContent,
           agents::prefs::FlyoutContent>::
    FromMojom(side_panel::customize_chrome::mojom::AgentFlyoutContent input) {
  using MojoContent = side_panel::customize_chrome::mojom::AgentFlyoutContent;
  switch (input) {
    case MojoContent::kChrome:
      return agents::prefs::FlyoutContent::kChrome;
    case MojoContent::kAgent:
      return agents::prefs::FlyoutContent::kAgent;
  }
  NOTREACHED();
}

}  // namespace mojo
