// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_HANDLER_H_
#define CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_HANDLER_H_

#include <string_view>
#include <unordered_map>

#include "base/callback_list.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/ui/toolbar/pinned_toolbar/pinned_toolbar_actions_model.h"
#include "chrome/browser/ui/webui/customize_toolbar/customize_toolbar.mojom.h"
#include "components/prefs/pref_change_registrar.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "ui/actions/action_id.h"

namespace content {
class WebContents;
}  // namespace content

class CustomizeToolbarHandler
    : public side_panel::customize_chrome::mojom::CustomizeToolbarHandler,
      public PinnedToolbarActionsModel::Observer {
 public:
  CustomizeToolbarHandler(
      mojo::PendingReceiver<
          side_panel::customize_chrome::mojom::CustomizeToolbarHandler> handler,
      mojo::PendingRemote<
          side_panel::customize_chrome::mojom::CustomizeToolbarClient> client,
      content::WebContents* web_contents);

  CustomizeToolbarHandler(const CustomizeToolbarHandler&) = delete;
  CustomizeToolbarHandler& operator=(const CustomizeToolbarHandler&) = delete;

  ~CustomizeToolbarHandler() override;

  // side_panel::customize_chrome::mojom::CustomizeToolbarHandler:
  void ListActions(ListActionsCallback callback) override;
  void ListCategories(ListCategoriesCallback callback) override;
  void PinAction(side_panel::customize_chrome::mojom::ActionId action_id,
                 bool pin) override;
  void GetIsCustomized(GetIsCustomizedCallback callback) override;
  void ResetToDefault() override;
  void GetAgentSettings(GetAgentSettingsCallback callback) override;
  void GetIsAgentsCustomized(GetIsAgentsCustomizedCallback callback) override;
  void ResetAgentSettingsToDefault() override;
  void SetAgentEntryPointPosition(
      side_panel::customize_chrome::mojom::AgentEntryPointPosition position)
      override;
  void SetAgentLeftClickAction(
      side_panel::customize_chrome::mojom::AgentLeftClickAction action)
      override;
  void SetAgentSidePanelPosition(
      side_panel::customize_chrome::mojom::AgentSidePanelPosition position)
      override;
  void SetAgentHoverBehavior(
      side_panel::customize_chrome::mojom::AgentHoverBehavior behavior)
      override;
  void SetAgentHoverDelay(base::TimeDelta delay) override;
  void SetAgentTabIndicatorStyle(
      side_panel::customize_chrome::mojom::AgentTabIndicatorStyle style)
      override;
  void SetAgentFlyoutContent(
      side_panel::customize_chrome::mojom::AgentFlyoutContent content) override;
  void SetAgentShowNotificationCenterButton(bool show) override;
  void SetAgentShowActuationOverlay(bool show) override;

  // PinnedToolbarActionsModel::Observer:
  void OnActionsChanged() override;

 private:
  void OnActionPinnedChanged(actions::ActionId id, std::string_view pref);
  void OnActionItemChanged();
  void OnAgentSettingsChanged();

  bool IsAgentsEnabled() const;
  bool IsFollowGlicPositionSupported() const;
  bool IsAroundTabIndicatorSupported() const;
  bool IsAgentsCustomized() const;
  side_panel::customize_chrome::mojom::AgentSettingsPtr BuildAgentSettings()
      const;

  PrefService* prefs() const;

  mojo::Remote<side_panel::customize_chrome::mojom::CustomizeToolbarClient>
      client_;
  mojo::Receiver<side_panel::customize_chrome::mojom::CustomizeToolbarHandler>
      receiver_;

  raw_ptr<content::WebContents> web_contents_;
  raw_ptr<PinnedToolbarActionsModel> model_;

  base::ScopedObservation<PinnedToolbarActionsModel,
                          PinnedToolbarActionsModel::Observer>
      model_observation_{this};
  std::unordered_map<actions::ActionId, base::CallbackListSubscription>
      action_observations_;

  PrefChangeRegistrar pref_change_registrar_;
  // Non-null while `ResetAgentSettingsToDefault()` is clearing agent prefs so
  // intermediate pref notifications are coalesced into a single client update.
  raw_ptr<bool> agent_settings_changed_while_suppressed_ = nullptr;
};

#endif  // CHROME_BROWSER_UI_WEBUI_CUSTOMIZE_TOOLBAR_CUSTOMIZE_TOOLBAR_HANDLER_H_
