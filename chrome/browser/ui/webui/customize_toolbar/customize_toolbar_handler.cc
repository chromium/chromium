// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar_handler.h"

#include <algorithm>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/strings/strcat.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "chrome/browser/ui/actions/chrome_action_properties.h"
#include "chrome/browser/ui/browser_actions.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/features.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/side_panel/customize_chrome/customize_chrome_utils.h"
#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar.mojom.h"
#include "chrome/browser/ui/webui/util/image_util.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/branded_strings.h"
#include "chrome/grit/generated_resources.h"
#include "components/contextual_tasks/public/features.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/prefs/pref_service.h"
#include "components/strings/grit/components_strings.h"
#include "components/vector_icons/vector_icons.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "skia/ext/image_operations.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/display/screen.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/vector_icon_types.h"

namespace {

constexpr int kToolbarIconSize = 20;

// Draws `icon` at `kToolbarIconSize + icon_size_delta` centered on a
// transparent canvas of `kToolbarIconSize`. The WebUI scales every icon image
// to fit the same box, so the padding keeps icons with a size delta at the
// same relative size as in the toolbar (see
// PinnedActionToolbarButton::GetIconSize()). `icon_size_delta` must be
// negative; a larger icon cannot be represented since it would be scaled back
// down to the same box.
ui::ImageModel CreatePaddedIcon(const ui::ImageModel& icon,
                                int icon_size_delta,
                                ui::ColorId color_id,
                                const ui::ColorProvider& provider) {
  CHECK_LT(icon_size_delta, 0);
  const int icon_size = std::max(1, kToolbarIconSize + icon_size_delta);
  const gfx::ImageSkia resized_image =
      icon.IsVectorIcon()
          ? ui::ImageModel::FromVectorIcon(*icon.GetVectorIcon().vector_icon(),
                                           color_id, icon_size)
                .Rasterize(&provider)
          : gfx::ImageSkiaOperations::CreateResizedImage(
                icon.GetImage().AsImageSkia(),
                skia::ImageOperations::RESIZE_BEST,
                gfx::Size(icon_size, icon_size));
  return ui::ImageModel::FromImageSkia(
      gfx::ImageSkiaOperations::CreateImageWithRoundRectBackground(
          gfx::SizeF(kToolbarIconSize, kToolbarIconSize), /*radius=*/0,
          SK_ColorTRANSPARENT, resized_image));
}

std::optional<side_panel::customize_chrome::mojom::ActionId>
MojoActionForChromeAction(actions::ActionId action_id) {
  switch (action_id) {
    case kActionSidePanelShowBookmarks:
      return side_panel::customize_chrome::mojom::ActionId::kShowBookmarks;
    case kActionSidePanelShowHistoryCluster:
      return side_panel::customize_chrome::mojom::ActionId::kShowHistoryCluster;
    case kActionSidePanelShowReadAnything:
      return side_panel::customize_chrome::mojom::ActionId::kShowReadAnything;
    case kActionSidePanelShowReadingList:
      return side_panel::customize_chrome::mojom::ActionId::kShowReadingList;
    case kActionSidePanelShowLensOverlayResults:
      return side_panel::customize_chrome::mojom::ActionId::kShowLensOverlay;
    case kActionHome:
      return side_panel::customize_chrome::mojom::ActionId::kHome;
    case kActionForward:
      return side_panel::customize_chrome::mojom::ActionId::kForward;
    case kActionNewIncognitoWindow:
      return side_panel::customize_chrome::mojom::ActionId::kNewIncognitoWindow;
    case kActionShowPasswordsBubbleOrPage:
      return side_panel::customize_chrome::mojom::ActionId::
          kShowPasswordManager;
    case kActionShowPaymentsBubbleOrPage:
      return side_panel::customize_chrome::mojom::ActionId::kShowPaymentMethods;
    case kActionShowAddressesBubbleOrPage:
      return side_panel::customize_chrome::mojom::ActionId::kShowAddresses;
    case kActionShowDownloads:
      return side_panel::customize_chrome::mojom::ActionId::kShowDownloads;
    case kActionClearBrowsingData:
      return side_panel::customize_chrome::mojom::ActionId::kClearBrowsingData;
    case kActionPrint:
      return side_panel::customize_chrome::mojom::ActionId::kPrint;
    case kActionShowTranslate:
      return side_panel::customize_chrome::mojom::ActionId::kShowTranslate;
    case kActionSendTabToSelf:
      return side_panel::customize_chrome::mojom::ActionId::kSendTabToSelf;
    case kActionQrCodeGenerator:
      return side_panel::customize_chrome::mojom::ActionId::kQrCodeGenerator;
    case kActionRouteMedia:
      return side_panel::customize_chrome::mojom::ActionId::kRouteMedia;
    case kActionTaskManager:
      return side_panel::customize_chrome::mojom::ActionId::kTaskManager;
    case kActionDevTools:
      return side_panel::customize_chrome::mojom::ActionId::kDevTools;
    case kActionShowChromeLabs:
      return side_panel::customize_chrome::mojom::ActionId::kShowChromeLabs;
    case kActionCopyUrl:
      return side_panel::customize_chrome::mojom::ActionId::kCopyLink;
    case kActionTabSearch:
      return side_panel::customize_chrome::mojom::ActionId::kTabSearch;
    case kActionSplitTab:
      return side_panel::customize_chrome::mojom::ActionId::kSplitTab;
    case kActionSidePanelShowContextualTasks:
      return side_panel::customize_chrome::mojom::ActionId::kContextualTasks;
    case kActionTtcToolbar:
      return side_panel::customize_chrome::mojom::ActionId::kTtc;
    case kActionSidePanelShowTabsFromOtherDevices:
      return side_panel::customize_chrome::mojom::ActionId::
          kShowTabsFromOtherDevices;
    case kActionGlicSmartSelectionToolbar:
      return side_panel::customize_chrome::mojom::ActionId::kGlicSmartSelection;
    default:
      return std::nullopt;
  }
}

std::optional<actions::ActionId> ChromeActionForMojoAction(
    side_panel::customize_chrome::mojom::ActionId action_id) {
  switch (action_id) {
    case side_panel::customize_chrome::mojom::ActionId::kShowBookmarks:
      return kActionSidePanelShowBookmarks;
    case side_panel::customize_chrome::mojom::ActionId::kShowHistoryCluster:
      return kActionSidePanelShowHistoryCluster;
    case side_panel::customize_chrome::mojom::ActionId::kShowReadAnything:
      return kActionSidePanelShowReadAnything;
    case side_panel::customize_chrome::mojom::ActionId::kShowReadingList:
      return kActionSidePanelShowReadingList;
    case side_panel::customize_chrome::mojom::ActionId::
        kShowTabsFromOtherDevices:
      return kActionSidePanelShowTabsFromOtherDevices;
    case side_panel::customize_chrome::mojom::ActionId::kShowLensOverlay:
      return kActionSidePanelShowLensOverlayResults;
    case side_panel::customize_chrome::mojom::ActionId::kHome:
      return kActionHome;
    case side_panel::customize_chrome::mojom::ActionId::kForward:
      return kActionForward;
    case side_panel::customize_chrome::mojom::ActionId::kNewIncognitoWindow:
      return kActionNewIncognitoWindow;
    case side_panel::customize_chrome::mojom::ActionId::kShowPasswordManager:
      return kActionShowPasswordsBubbleOrPage;
    case side_panel::customize_chrome::mojom::ActionId::kShowPaymentMethods:
      return kActionShowPaymentsBubbleOrPage;
    case side_panel::customize_chrome::mojom::ActionId::kShowAddresses:
      return kActionShowAddressesBubbleOrPage;
    case side_panel::customize_chrome::mojom::ActionId::kShowDownloads:
      return kActionShowDownloads;
    case side_panel::customize_chrome::mojom::ActionId::kClearBrowsingData:
      return kActionClearBrowsingData;
    case side_panel::customize_chrome::mojom::ActionId::kPrint:
      return kActionPrint;
    case side_panel::customize_chrome::mojom::ActionId::kShowTranslate:
      return kActionShowTranslate;
    case side_panel::customize_chrome::mojom::ActionId::kSendTabToSelf:
      return kActionSendTabToSelf;
    case side_panel::customize_chrome::mojom::ActionId::kQrCodeGenerator:
      return kActionQrCodeGenerator;
    case side_panel::customize_chrome::mojom::ActionId::kRouteMedia:
      return kActionRouteMedia;
    case side_panel::customize_chrome::mojom::ActionId::kTaskManager:
      return kActionTaskManager;
    case side_panel::customize_chrome::mojom::ActionId::kDevTools:
      return kActionDevTools;
    case side_panel::customize_chrome::mojom::ActionId::kShowChromeLabs:
      return kActionShowChromeLabs;
    case side_panel::customize_chrome::mojom::ActionId::kCopyLink:
      return kActionCopyUrl;
    case side_panel::customize_chrome::mojom::ActionId::kTabSearch:
      return kActionTabSearch;
    case side_panel::customize_chrome::mojom::ActionId::kSplitTab:
      return kActionSplitTab;
    case side_panel::customize_chrome::mojom::ActionId::kContextualTasks:
      return kActionSidePanelShowContextualTasks;
    case side_panel::customize_chrome::mojom::ActionId::kTtc:
      return kActionTtcToolbar;
    case side_panel::customize_chrome::mojom::ActionId::kGlicSmartSelection:
      return kActionGlicSmartSelectionToolbar;
    default:
      return std::nullopt;
  }
}

side_panel::customize_chrome::mojom::AgentEntryPointPosition
ToMojoEntryPointPosition(agents::prefs::EntryPointPosition position) {
  using MojoPosition =
      side_panel::customize_chrome::mojom::AgentEntryPointPosition;
  switch (position) {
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

agents::prefs::EntryPointPosition FromMojoEntryPointPosition(
    side_panel::customize_chrome::mojom::AgentEntryPointPosition position) {
  using MojoPosition =
      side_panel::customize_chrome::mojom::AgentEntryPointPosition;
  switch (position) {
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

side_panel::customize_chrome::mojom::AgentLeftClickAction ToMojoLeftClickAction(
    agents::prefs::LeftClickAction action) {
  using MojoAction = side_panel::customize_chrome::mojom::AgentLeftClickAction;
  switch (action) {
    case agents::prefs::LeftClickAction::kOpenFlyout:
      return MojoAction::kOpenFlyout;
    case agents::prefs::LeftClickAction::kNewFullScreenChat:
      return MojoAction::kNewFullScreenChat;
    case agents::prefs::LeftClickAction::kChatAboutCurrentTab:
      return MojoAction::kChatAboutCurrentTab;
  }
  NOTREACHED();
}

agents::prefs::LeftClickAction FromMojoLeftClickAction(
    side_panel::customize_chrome::mojom::AgentLeftClickAction action) {
  using MojoAction = side_panel::customize_chrome::mojom::AgentLeftClickAction;
  switch (action) {
    case MojoAction::kOpenFlyout:
      return agents::prefs::LeftClickAction::kOpenFlyout;
    case MojoAction::kNewFullScreenChat:
      return agents::prefs::LeftClickAction::kNewFullScreenChat;
    case MojoAction::kChatAboutCurrentTab:
      return agents::prefs::LeftClickAction::kChatAboutCurrentTab;
  }
  NOTREACHED();
}

side_panel::customize_chrome::mojom::AgentSidePanelPosition
ToMojoSidePanelPosition(bool right_aligned) {
  using MojoSidePanelPosition =
      side_panel::customize_chrome::mojom::AgentSidePanelPosition;
  return right_aligned ? MojoSidePanelPosition::kRight
                       : MojoSidePanelPosition::kLeft;
}

bool FromMojoSidePanelPosition(
    side_panel::customize_chrome::mojom::AgentSidePanelPosition position) {
  using MojoSidePanelPosition =
      side_panel::customize_chrome::mojom::AgentSidePanelPosition;
  switch (position) {
    case MojoSidePanelPosition::kLeft:
      return false;
    case MojoSidePanelPosition::kRight:
      return true;
  }
  NOTREACHED();
}

side_panel::customize_chrome::mojom::AgentHoverBehavior ToMojoHoverBehavior(
    agents::prefs::HoverBehavior behavior) {
  using MojoBehavior = side_panel::customize_chrome::mojom::AgentHoverBehavior;
  switch (behavior) {
    case agents::prefs::HoverBehavior::kOff:
      return MojoBehavior::kOff;
    case agents::prefs::HoverBehavior::kOpenFlyoutNotPersistent:
      return MojoBehavior::kOpenFlyoutNotPersistent;
    case agents::prefs::HoverBehavior::kOpenFlyoutPermanent:
      return MojoBehavior::kOpenFlyoutPermanent;
  }
  NOTREACHED();
}

agents::prefs::HoverBehavior FromMojoHoverBehavior(
    side_panel::customize_chrome::mojom::AgentHoverBehavior behavior) {
  using MojoBehavior = side_panel::customize_chrome::mojom::AgentHoverBehavior;
  switch (behavior) {
    case MojoBehavior::kOff:
      return agents::prefs::HoverBehavior::kOff;
    case MojoBehavior::kOpenFlyoutNotPersistent:
      return agents::prefs::HoverBehavior::kOpenFlyoutNotPersistent;
    case MojoBehavior::kOpenFlyoutPermanent:
      return agents::prefs::HoverBehavior::kOpenFlyoutPermanent;
  }
  NOTREACHED();
}

side_panel::customize_chrome::mojom::AgentTabIndicatorStyle
ToMojoTabIndicatorStyle(agents::prefs::TabIndicatorStyle style) {
  using MojoStyle = side_panel::customize_chrome::mojom::AgentTabIndicatorStyle;
  switch (style) {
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

side_panel::customize_chrome::mojom::AgentFlyoutContent ToMojoFlyoutContent(
    agents::prefs::FlyoutContent content) {
  using MojoContent = side_panel::customize_chrome::mojom::AgentFlyoutContent;
  switch (content) {
    case agents::prefs::FlyoutContent::kChrome:
      return MojoContent::kChrome;
    case agents::prefs::FlyoutContent::kAgent:
      return MojoContent::kAgent;
  }
  NOTREACHED();
}

agents::prefs::TabIndicatorStyle FromMojoTabIndicatorStyle(
    side_panel::customize_chrome::mojom::AgentTabIndicatorStyle style) {
  using MojoStyle = side_panel::customize_chrome::mojom::AgentTabIndicatorStyle;
  switch (style) {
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

agents::prefs::FlyoutContent FromMojoFlyoutContent(
    side_panel::customize_chrome::mojom::AgentFlyoutContent content) {
  using MojoContent = side_panel::customize_chrome::mojom::AgentFlyoutContent;
  switch (content) {
    case MojoContent::kChrome:
      return agents::prefs::FlyoutContent::kChrome;
    case MojoContent::kAgent:
      return agents::prefs::FlyoutContent::kAgent;
  }
  NOTREACHED();
}
}  // namespace

CustomizeToolbarHandler::CustomizeToolbarHandler(
    mojo::PendingReceiver<
        side_panel::customize_chrome::mojom::CustomizeToolbarHandler> handler,
    mojo::PendingRemote<
        side_panel::customize_chrome::mojom::CustomizeToolbarClient> client,
    content::WebContents* web_contents)
    : client_(std::move(client)),
      receiver_(this, std::move(handler)),
      web_contents_(web_contents),
      model_(PinnedToolbarActionsModel::Get(
          Profile::FromBrowserContext(web_contents_->GetBrowserContext()))) {
  model_observation_.Observe(model_);
  pref_change_registrar_.Init(prefs());

  pref_change_registrar_.Add(
      prefs::kShowHomeButton,
      base::BindRepeating(&CustomizeToolbarHandler::OnActionPinnedChanged,
                          base::Unretained(this), kActionHome,
                          prefs::kShowHomeButton));
  pref_change_registrar_.Add(
      prefs::kShowForwardButton,
      base::BindRepeating(&CustomizeToolbarHandler::OnActionPinnedChanged,
                          base::Unretained(this), kActionForward,
                          prefs::kShowForwardButton));
  pref_change_registrar_.Add(
      prefs::kPinSplitTabButton,
      base::BindRepeating(&CustomizeToolbarHandler::OnActionPinnedChanged,
                          base::Unretained(this), kActionSplitTab,
                          prefs::kPinSplitTabButton));

  if (IsAgentsEnabled()) {
    auto on_agent_settings_changed =
        base::BindRepeating(&CustomizeToolbarHandler::OnAgentSettingsChanged,
                            base::Unretained(this));
    pref_change_registrar_.Add(agents::prefs::kAgentsEntryPointPosition,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsLeftClickAction,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsSidePanelRightAligned,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsHoverBehavior,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsHoverDelayMs,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsTabIndicatorStyle,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(
        agents::prefs::kAgentsShowNotificationCenterButton,
        on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsShowActuationOverlay,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(prefs::kVerticalTabsEnabled,
                               on_agent_settings_changed);
    pref_change_registrar_.Add(agents::prefs::kAgentsFlyoutContent,
                               on_agent_settings_changed);
  }
}

CustomizeToolbarHandler::~CustomizeToolbarHandler() = default;

void CustomizeToolbarHandler::ListActions(ListActionsCallback callback) {
  std::vector<side_panel::customize_chrome::mojom::ActionPtr> actions;
  const raw_ptr<BrowserWindowInterface> bwi =
      webui::GetBrowserWindowInterface(web_contents_);
  if (!bwi) {
    std::move(callback).Run(std::move(actions));
    return;
  }

  const ui::ColorProvider& provider = web_contents_->GetColorProvider();
  const int icon_color_id = ui::kColorSysOnSurface;
  const float scale_factor =
      display::Screen::Get()
          ->GetDisplayNearestWindow(web_contents_->GetTopLevelNativeWindow())
          .device_scale_factor();

  auto home_action = side_panel::customize_chrome::mojom::Action::New(
      MojoActionForChromeAction(kActionHome).value(),
      base::UTF16ToUTF8(l10n_util::GetStringUTF16(IDS_ACCNAME_HOME)),
      prefs()->GetBoolean(prefs::kShowHomeButton), false,
      side_panel::customize_chrome::mojom::CategoryId::kNavigation,
      GURL(webui::EncodePNGAndMakeDataURI(
          ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? kHomeIcon
                  : kNavigateHomeChromeRefreshOldIcon,
              icon_color_id)
              .Rasterize(&provider),
          scale_factor)));

  auto forward_action = side_panel::customize_chrome::mojom::Action::New(
      MojoActionForChromeAction(kActionForward).value(),
      base::UTF16ToUTF8(l10n_util::GetStringUTF16(IDS_ACCNAME_FORWARD)),
      prefs()->GetBoolean(prefs::kShowForwardButton), false,
      side_panel::customize_chrome::mojom::CategoryId::kNavigation,
      GURL(webui::EncodePNGAndMakeDataURI(
          ui::ImageModel::FromVectorIcon(
              features::IsRoundedIconsEnabled()
                  ? vector_icons::kArrowForwardIcon
                  : vector_icons::kForwardArrowChromeRefreshOldIcon,
              icon_color_id)
              .Rasterize(&provider),
          scale_factor)));

  actions.push_back(std::move(home_action));
  actions.push_back(std::move(forward_action));

  auto split_tab_action = side_panel::customize_chrome::mojom::Action::New(
      MojoActionForChromeAction(kActionSplitTab).value(),
      base::UTF16ToUTF8(l10n_util::GetStringUTF16(IDS_PIN_SPLIT_TAB_TOGGLE)),
      prefs()->GetBoolean(prefs::kPinSplitTabButton), false,
      side_panel::customize_chrome::mojom::CategoryId::kNavigation,
      GURL(webui::EncodePNGAndMakeDataURI(
          ui::ImageModel::FromVectorIcon(features::IsRoundedIconsEnabled()
                                             ? kSplitSceneIcon
                                             : kSplitSceneOldIcon,
                                         icon_color_id)
              .Rasterize(&provider),
          scale_factor)));

  actions.push_back(std::move(split_tab_action));

  const auto add_action =
      [&actions, this, &provider, scale_factor, bwi](
          actions::ActionId id,
          side_panel::customize_chrome::mojom::CategoryId category) {
        actions::ActionItem* const scope_action =
            BrowserActions::From(bwi)->root_action_item();
        actions::ActionItem* const action_item =
            actions::ActionManager::Get().FindAction(id, scope_action);
        if (!action_item || !action_item->GetVisible()) {
          return;
        }

        if (!action_observations_.contains(id)) {
          action_observations_.emplace(
              id, action_item->AddActionChangedCallback(base::BindRepeating(
                      &CustomizeToolbarHandler::OnActionItemChanged,
                      base::Unretained(this))));
        }

        switch (static_cast<actions::ActionPinnableState>(
            action_item->GetProperty(actions::kActionItemPinnableKey))) {
          case actions::ActionPinnableState::kNotPinnable:
            return;
          case actions::ActionPinnableState::kPinnable:
          case actions::ActionPinnableState::kEnterpriseControlled:
            break;
          default:
            NOTREACHED();
        }

        // If the icon is a vector icon, recolor it to match the spec.
        // Non-vector icons cannot be recolored.
        const ui::ImageModel& original_icon = action_item->GetImage();
        const int icon_size_delta =
            action_item->GetProperty(chrome::kActionItemIconSizeDeltaKey);
        ui::ImageModel recolored_icon;
        if (icon_size_delta < 0 &&
            (original_icon.IsVectorIcon() || original_icon.IsImage())) {
          recolored_icon = CreatePaddedIcon(original_icon, icon_size_delta,
                                            icon_color_id, provider);
        } else if (original_icon.IsVectorIcon()) {
          recolored_icon = ui::ImageModel::FromVectorIcon(
              *original_icon.GetVectorIcon().vector_icon(), icon_color_id,
              original_icon.GetVectorIcon().icon_size());
        } else {
          recolored_icon = original_icon;
        }

        bool has_enterprise_controlled_pinned_state =
            action_item->GetProperty(actions::kActionItemPinnableKey) ==
            std::underlying_type_t<actions::ActionPinnableState>(
                actions::ActionPinnableState::kEnterpriseControlled);
        auto mojo_action = side_panel::customize_chrome::mojom::Action::New(
            MojoActionForChromeAction(id).value(),
            base::UTF16ToUTF8(action_item->GetText()), model_->Contains(id),
            has_enterprise_controlled_pinned_state, category,
            GURL(webui::EncodePNGAndMakeDataURI(
                recolored_icon.Rasterize(&provider), scale_factor)));
        actions.push_back(std::move(mojo_action));
      };

  add_action(kActionNewIncognitoWindow,
             side_panel::customize_chrome::mojom::CategoryId::kNavigation);

  add_action(kActionShowPasswordsBubbleOrPage,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionShowPaymentsBubbleOrPage,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionShowAddressesBubbleOrPage,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionSidePanelShowBookmarks,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionSidePanelShowReadingList,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionSidePanelShowTabsFromOtherDevices,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionSidePanelShowHistoryCluster,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionShowDownloads,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);
  add_action(kActionClearBrowsingData,
             side_panel::customize_chrome::mojom::CategoryId::kYourChrome);

  add_action(kActionPrint,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  if (base::FeatureList::IsEnabled(
          contextual_tasks::kEnableContextualTasksPinButtonInToolbar)) {
    add_action(kActionSidePanelShowContextualTasks,
               side_panel::customize_chrome::mojom::CategoryId::kTools);
  }
  add_action(kActionTtcToolbar,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionSidePanelShowLensOverlayResults,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionGlicSmartSelectionToolbar,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionShowTranslate,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionQrCodeGenerator,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionRouteMedia,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionSidePanelShowReadAnything,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionCopyUrl,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionSendTabToSelf,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionTaskManager,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionDevTools,
             side_panel::customize_chrome::mojom::CategoryId::kTools);
  add_action(kActionShowChromeLabs,
             side_panel::customize_chrome::mojom::CategoryId::kTools);

  std::move(callback).Run(std::move(actions));
}

void CustomizeToolbarHandler::ListCategories(ListCategoriesCallback callback) {
  std::vector<side_panel::customize_chrome::mojom::CategoryPtr> categories;

  categories.push_back(side_panel::customize_chrome::mojom::Category::New(
      side_panel::customize_chrome::mojom::CategoryId::kNavigation,
      l10n_util::GetStringUTF8(IDS_NTP_CUSTOMIZE_TOOLBAR_CATEGORY_NAVIGATION)));
  categories.push_back(side_panel::customize_chrome::mojom::Category::New(
      side_panel::customize_chrome::mojom::CategoryId::kYourChrome,
      l10n_util::GetStringUTF8(
          IDS_NTP_CUSTOMIZE_TOOLBAR_CATEGORY_YOUR_CHROME)));
  categories.push_back(side_panel::customize_chrome::mojom::Category::New(
      side_panel::customize_chrome::mojom::CategoryId::kTools,
      l10n_util::GetStringUTF8(
          IDS_NTP_CUSTOMIZE_TOOLBAR_CATEGORY_TOOLS_AND_ACTIONS)));

  std::move(callback).Run(std::move(categories));
}

void CustomizeToolbarHandler::PinAction(
    side_panel::customize_chrome::mojom::ActionId action_id,
    bool pin) {
  const std::optional<actions::ActionId> chrome_action =
      ChromeActionForMojoAction(action_id);
  if (!chrome_action.has_value()) {
    mojo::ReportBadMessage("PinAction called with an unsupported action.");
    return;
  }

  switch (chrome_action.value()) {
    case kActionHome:
      prefs()->SetBoolean(prefs::kShowHomeButton, pin);
      break;
    case kActionForward:
      prefs()->SetBoolean(prefs::kShowForwardButton, pin);
      break;
    case kActionSplitTab:
      prefs()->SetBoolean(prefs::kPinSplitTabButton, pin);
      break;
    default:
      model_->UpdatePinnedState(chrome_action.value(), pin);
      const std::optional<std::string> metrics_name =
          actions::ActionIdMap::ActionIdToString(chrome_action.value());
      CHECK(metrics_name.has_value());
      base::RecordComputedAction(base::StrCat(
          {"Actions.PinnedToolbarButton.", pin ? "Pinned" : "Unpinned",
           ".ByCustomizeChromeSidePanel.", metrics_name.value()}));
      base::RecordComputedAction(base::StrCat({"Actions.PinnedToolbarButton.",
                                               pin ? "Pinned" : "Unpinned",
                                               ".ByCustomizeChromeSidePanel"}));
  }
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::GetIsCustomized(
    GetIsCustomizedCallback callback) {
  std::move(callback).Run(!model_->IsDefault());
}

void CustomizeToolbarHandler::ResetToDefault() {
  model_->ResetToDefault();
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::GetAgentSettings(
    GetAgentSettingsCallback callback) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  std::move(callback).Run(BuildAgentSettings());
}

void CustomizeToolbarHandler::GetIsAgentsCustomized(
    GetIsAgentsCustomizedCallback callback) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  std::move(callback).Run(IsAgentsCustomized());
}

void CustomizeToolbarHandler::ResetAgentSettingsToDefault() {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  bool settings_changed = false;
  {
    base::AutoReset<raw_ptr<bool>> changed_flag(
        &agent_settings_changed_while_suppressed_, &settings_changed);
    prefs()->ClearPref(agents::prefs::kAgentsEntryPointPosition);
    prefs()->ClearPref(agents::prefs::kAgentsLeftClickAction);
    prefs()->ClearPref(agents::prefs::kAgentsSidePanelRightAligned);
    prefs()->ClearPref(agents::prefs::kAgentsHoverBehavior);
    prefs()->ClearPref(agents::prefs::kAgentsHoverDelayMs);
    prefs()->ClearPref(agents::prefs::kAgentsTabIndicatorStyle);
    prefs()->ClearPref(agents::prefs::kAgentsFlyoutContent);
    prefs()->ClearPref(agents::prefs::kAgentsShowNotificationCenterButton);
    prefs()->ClearPref(agents::prefs::kAgentsShowActuationOverlay);
  }
  if (settings_changed) {
    OnAgentSettingsChanged();
  }
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentEntryPointPosition(
    side_panel::customize_chrome::mojom::AgentEntryPointPosition position) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  const agents::prefs::EntryPointPosition pref_position =
      FromMojoEntryPointPosition(position);
  if (pref_position == agents::prefs::EntryPointPosition::kFollowGlic &&
      !IsFollowGlicPositionSupported()) {
    return;
  }
  prefs()->SetInteger(agents::prefs::kAgentsEntryPointPosition,
                      static_cast<int>(pref_position));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentLeftClickAction(
    side_panel::customize_chrome::mojom::AgentLeftClickAction action) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetInteger(agents::prefs::kAgentsLeftClickAction,
                      static_cast<int>(FromMojoLeftClickAction(action)));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentSidePanelPosition(
    side_panel::customize_chrome::mojom::AgentSidePanelPosition position) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetBoolean(agents::prefs::kAgentsSidePanelRightAligned,
                      FromMojoSidePanelPosition(position));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentHoverBehavior(
    side_panel::customize_chrome::mojom::AgentHoverBehavior behavior) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetInteger(agents::prefs::kAgentsHoverBehavior,
                      static_cast<int>(FromMojoHoverBehavior(behavior)));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentHoverDelay(base::TimeDelta delay) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  const base::TimeDelta clamped_delay =
      std::clamp(delay, base::TimeDelta(),
                 base::Milliseconds(agents::prefs::kMaxHoverDelayMs));
  prefs()->SetInteger(agents::prefs::kAgentsHoverDelayMs,
                      static_cast<int>(clamped_delay.InMilliseconds()));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentTabIndicatorStyle(
    side_panel::customize_chrome::mojom::AgentTabIndicatorStyle style) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  const agents::prefs::TabIndicatorStyle pref_style =
      FromMojoTabIndicatorStyle(style);
  if (pref_style == agents::prefs::TabIndicatorStyle::kAroundTab &&
      !IsAroundTabIndicatorSupported()) {
    return;
  }
  prefs()->SetInteger(agents::prefs::kAgentsTabIndicatorStyle,
                      static_cast<int>(pref_style));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentFlyoutContent(
    side_panel::customize_chrome::mojom::AgentFlyoutContent content) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetInteger(agents::prefs::kAgentsFlyoutContent,
                      static_cast<int>(FromMojoFlyoutContent(content)));
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentShowNotificationCenterButton(bool show) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetBoolean(agents::prefs::kAgentsShowNotificationCenterButton, show);
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::SetAgentShowActuationOverlay(bool show) {
  if (!IsAgentsEnabled()) {
    receiver_.ReportBadMessage("Agents are not enabled for this profile.");
    return;
  }
  prefs()->SetBoolean(agents::prefs::kAgentsShowActuationOverlay, show);
  customize_chrome::NotifyCustomizationApplied(web_contents_);
}

void CustomizeToolbarHandler::OnActionsChanged() {
  client_->NotifyActionsUpdated();
}

void CustomizeToolbarHandler::OnActionPinnedChanged(actions::ActionId id,
                                                    std::string_view pref) {
  const std::optional<side_panel::customize_chrome::mojom::ActionId>
      mojo_action_id = MojoActionForChromeAction(id);
  if (!mojo_action_id.has_value()) {
    return;
  }

  const bool pinned = prefs()->GetBoolean(pref);
  client_->SetActionPinned(mojo_action_id.value(), pinned);
}

void CustomizeToolbarHandler::OnActionItemChanged() {
  client_->NotifyActionsUpdated();
}

void CustomizeToolbarHandler::OnAgentSettingsChanged() {
  if (agent_settings_changed_while_suppressed_) {
    *agent_settings_changed_while_suppressed_ = true;
    return;
  }
  client_->SetAgentSettings(BuildAgentSettings());
}

bool CustomizeToolbarHandler::IsAgentsEnabled() const {
  return agents::AgentServiceFactory::GetForProfile(Profile::FromBrowserContext(
             web_contents_->GetBrowserContext())) != nullptr;
}

bool CustomizeToolbarHandler::IsFollowGlicPositionSupported() const {
  return glic::GlicEnabling::IsProfileEligible(
      Profile::FromBrowserContext(web_contents_->GetBrowserContext()));
}

bool CustomizeToolbarHandler::IsAroundTabIndicatorSupported() const {
  return base::FeatureList::IsEnabled(tabs::kTabStripUnification) ||
         prefs()->GetBoolean(prefs::kVerticalTabsEnabled);
}

bool CustomizeToolbarHandler::IsAgentsCustomized() const {
  if (!IsAgentsEnabled()) {
    return false;
  }
  const PrefService* pref_service = prefs();
  agents::prefs::EntryPointPosition entry_point_position =
      agents::prefs::GetEntryPointPosition(pref_service);
  if (entry_point_position == agents::prefs::EntryPointPosition::kFollowGlic &&
      !IsFollowGlicPositionSupported()) {
    entry_point_position = agents::prefs::kDefaultEntryPointPosition;
  }
  agents::prefs::TabIndicatorStyle indicator_style =
      agents::prefs::GetTabIndicatorStyle(pref_service);
  if (indicator_style == agents::prefs::TabIndicatorStyle::kAroundTab &&
      !IsAroundTabIndicatorSupported()) {
    indicator_style = agents::prefs::kDefaultTabIndicatorStyle;
  }
  return entry_point_position != agents::prefs::kDefaultEntryPointPosition ||
         agents::prefs::GetLeftClickAction(pref_service) !=
             agents::prefs::kDefaultLeftClickAction ||
         agents::prefs::IsSidePanelRightAligned(pref_service) !=
             agents::prefs::GetDefaultSidePanelRightAligned() ||
         agents::prefs::GetHoverBehavior(pref_service) !=
             agents::prefs::kDefaultHoverBehavior ||
         agents::prefs::GetHoverDelay(pref_service) !=
             base::Milliseconds(agents::prefs::kDefaultHoverDelayMs) ||
         indicator_style != agents::prefs::kDefaultTabIndicatorStyle ||
         agents::prefs::GetFlyoutContent(pref_service) !=
             agents::prefs::kDefaultFlyoutContent ||
         agents::prefs::ShouldShowNotificationCenterButton(pref_service) !=
             agents::prefs::kDefaultShowNotificationCenterButton ||
         agents::prefs::ShouldShowActuationOverlay(pref_service) !=
             agents::prefs::kDefaultShowActuationOverlay;
}

side_panel::customize_chrome::mojom::AgentSettingsPtr
CustomizeToolbarHandler::BuildAgentSettings() const {
  const PrefService* pref_service = prefs();
  const bool follow_glic_supported = IsFollowGlicPositionSupported();
  agents::prefs::EntryPointPosition entry_point_position =
      agents::prefs::GetEntryPointPosition(pref_service);
  if (entry_point_position == agents::prefs::EntryPointPosition::kFollowGlic &&
      !follow_glic_supported) {
    entry_point_position = agents::prefs::kDefaultEntryPointPosition;
  }
  const bool around_tab_supported = IsAroundTabIndicatorSupported();
  agents::prefs::TabIndicatorStyle indicator_style =
      agents::prefs::GetTabIndicatorStyle(pref_service);
  if (indicator_style == agents::prefs::TabIndicatorStyle::kAroundTab &&
      !around_tab_supported) {
    indicator_style = agents::prefs::kDefaultTabIndicatorStyle;
  }
  return side_panel::customize_chrome::mojom::AgentSettings::New(
      ToMojoEntryPointPosition(entry_point_position), follow_glic_supported,
      ToMojoLeftClickAction(agents::prefs::GetLeftClickAction(pref_service)),
      ToMojoSidePanelPosition(
          agents::prefs::IsSidePanelRightAligned(pref_service)),
      ToMojoHoverBehavior(agents::prefs::GetHoverBehavior(pref_service)),
      agents::prefs::GetHoverDelay(pref_service),
      ToMojoTabIndicatorStyle(indicator_style), around_tab_supported,
      ToMojoFlyoutContent(agents::prefs::GetFlyoutContent(pref_service)),
      agents::prefs::ShouldShowNotificationCenterButton(pref_service),
      agents::prefs::ShouldShowActuationOverlay(pref_service));
}

PrefService* CustomizeToolbarHandler::prefs() const {
  return Profile::FromBrowserContext(web_contents_->GetBrowserContext())
      ->GetPrefs();
}
