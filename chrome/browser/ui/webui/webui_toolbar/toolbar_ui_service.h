// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_TOOLBAR_UI_SERVICE_H_
#define CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_TOOLBAR_UI_SERVICE_H_

#include <variant>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/icon_table_fetcher.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher.h"
#include "components/browser_apis/ui_controllers/toolbar/extensions_bar_data_model.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "mojo/public/mojom/base/error.mojom.h"
#include "ui/base/mojom/menu_source_type.mojom-shared.h"
#include "ui/base/pointer/touch_ui_controller.h"
#include "ui/gfx/geometry/rect_f.h"

class MetricsReporter;

namespace toolbar_ui_api {

class ToolbarUIService : public toolbar_ui_api::mojom::ToolbarUIService {
 public:
  class ToolbarUIServiceDelegate {
   public:
    virtual ~ToolbarUIServiceDelegate() = default;
    virtual void HandleContextMenu(
        toolbar_ui_api::mojom::ContextMenuType menu_type,
        const gfx::RectF& bounds_in_css_pixels,
        ui::mojom::MenuSourceType source,
        std::optional<uint32_t> show_menu_token) = 0;
    virtual void ShowOverflowMenu(
        std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
        const gfx::RectF& bounds_in_css_pixels,
        ui::mojom::MenuSourceType source,
        ShowOverflowMenuCallback callback) = 0;
    virtual void ShowContentSettingsBubble(
        ::toolbar_ui_api::mojom::ContentSettingImageType type,
        bool is_pointer_interaction,
        ShowContentSettingsBubbleCallback callback) = 0;
    virtual void OnContentSettingImagePointerDown(
        ::toolbar_ui_api::mojom::ContentSettingImageType type) = 0;
    virtual void OnPageActionClick(
        ::toolbar_ui_api::mojom::PageActionId action_id,
        ::toolbar_ui_api::mojom::PageActionTrigger trigger,
        OnPageActionClickCallback callback) = 0;
    virtual void OnPageActionChipShowingChanged(
        ::toolbar_ui_api::mojom::PageActionId action_id,
        bool is_showing,
        OnPageActionChipShowingChangedCallback callback) = 0;
    virtual void OnPageInitialized() = 0;
    virtual void InvokePinnedToolbarAction(
        toolbar_ui_api::mojom::PinnedToolbarAction action_id) = 0;
    virtual void OnLocationBarFocusWithinChanged(bool focused) = 0;
    virtual void MovePinnedToolbarAction(
        toolbar_ui_api::mojom::PinnedToolbarAction action_id,
        int32_t target_index) = 0;
    virtual void MovePinnedToolbarActionBy(
        toolbar_ui_api::mojom::PinnedToolbarAction action_id,
        int32_t delta) = 0;
    virtual void MoveExtensionAction(const std::string& extension_id,
                                     int32_t target_index) = 0;
    virtual void MoveExtensionActionBy(const std::string& extension_id,
                                       int32_t delta) = 0;
    virtual void OnLhsChipMousePressed(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier,
        bool is_middle_click) = 0;
    virtual void OnLhsChipClicked(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier,
        bool is_mouse_interaction,
        uint32_t state_token) = 0;
    virtual void OnLhsChipPointerEntered(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier) = 0;
    virtual void OnLhsChipPointerExited(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier) = 0;
    virtual void OnLhsChipFocusChanged(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier,
        bool focused) = 0;
    virtual void OnLhsChipExpandAnimationEnded(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier) = 0;
    virtual void OnLhsChipCollapseAnimationEnded(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier) = 0;
    virtual void OnLhsChipDrag(
        toolbar_ui_api::mojom::LhsChipIdentifier identifier,
        ui::mojom::DragEventSource source) = 0;
    virtual void OnHomeButtonDropUrl() = 0;
    virtual void OnHomeButtonDropFile(const gfx::PointF& drop_position) = 0;
    virtual void OnHomeButtonDropText(const std::string& text) = 0;
    virtual void OnToolbarDropUrl() = 0;
    virtual void OnToolbarDropText(const std::string& text) = 0;
    virtual void OnToolbarDropFile(const gfx::PointF& drop_position) = 0;
    virtual base::expected<std::monostate, mojo_base::mojom::ErrorPtr>
    OnOmniboxAction(toolbar_ui_api::mojom::OmniboxActionPtr action) = 0;
    virtual void ShowAvatarMenu() = 0;
    virtual void SetAvatarButtonHovered(bool hovered) = 0;
    virtual void SetAvatarButtonFocused(bool focused) = 0;
    virtual void SetAvatarButtonIPHPromoShowing(bool showing) = 0;
    virtual void OnAppMenuFocusChanged(bool focused) = 0;
    virtual void ExecuteExtensionAction(
        extensions_bar::mojom::ExtensionActionIdPtr id) = 0;
    virtual void ShowExtensionContextMenu(
        extensions_bar::mojom::ExtensionActionIdPtr id,
        ui::mojom::MenuSourceType source) = 0;
    virtual void UpdateExtensionHoverCard(
        const std::optional<std::string>& extension_id,
        toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) = 0;
    virtual base::expected<
        toolbar_ui_api::mojom::AdjustOmniboxTextForCopyResultPtr,
        mojo_base::mojom::ErrorPtr>
    AdjustOmniboxTextForCopy(const std::u16string& text,
                             int32_t selection_start) = 0;
    virtual void OnPerformanceInterventionButtonClicked() = 0;
    virtual void OnMediaButtonClicked() = 0;
    virtual void OnGlicButtonClicked() = 0;
    virtual void OnGlicActorTaskIconClicked() = 0;
    virtual void FocusOut(bool reverse) = 0;
  };

  ToolbarUIService(
      mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService> service,
      std::unique_ptr<ToolbarStateFetcher> state_fetcher,
      std::unique_ptr<IconTableFetcher> icon_table_fetcher,
      MetricsReporter* metrics_reporter,
      ToolbarUIServiceDelegate* delegate);

  ToolbarUIService(const ToolbarUIService&) = delete;
  ToolbarUIService& operator=(const ToolbarUIService&) = delete;

  ~ToolbarUIService() override;

  void SetDelegate(ToolbarUIServiceDelegate* delegate);

  void OnToolbarStateChanged(const mojom::ToolbarState& state);
  void OnFocusRequested(toolbar_ui_api::mojom::FocusRequestTarget target);
  void ShowSplitTabsActionMenu();

  // Blocks until every ToolbarUIObserver message sent so far has been
  // dispatched by the WebUI.
  void FlushObserversForTesting();

  // toolbar_ui_api::mojom::ToolbarUIService:
  void GetInitialState(GetInitialStateCallback callback) override;
  void ShowContextMenu(toolbar_ui_api::mojom::ContextMenuType menu_type,
                       const gfx::RectF& bounds_in_css_pixels,
                       ui::mojom::MenuSourceType source,
                       std::optional<uint32_t> show_menu_token) override;
  void ShowOverflowMenu(
      std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
      const gfx::RectF& bounds_in_css_pixels,
      ui::mojom::MenuSourceType source,
      ShowOverflowMenuCallback callback) override;
  void OnOmniboxAction(toolbar_ui_api::mojom::OmniboxActionPtr action,
                       OnOmniboxActionCallback callback) override;
  void OnPageInitialized() override;
  void ShowContentSettingsBubble(
      ::toolbar_ui_api::mojom::ContentSettingImageType type,
      bool is_pointer_interaction,
      ShowContentSettingsBubbleCallback callback) override;
  void OnContentSettingImagePointerDown(
      ::toolbar_ui_api::mojom::ContentSettingImageType type) override;
  void OnPageActionClick(::toolbar_ui_api::mojom::PageActionId action_id,
                         ::toolbar_ui_api::mojom::PageActionTrigger trigger,
                         OnPageActionClickCallback callback) override;
  void OnPageActionChipShowingChanged(
      ::toolbar_ui_api::mojom::PageActionId action_id,
      bool is_showing,
      OnPageActionChipShowingChangedCallback callback) override;
  void InvokePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id) override;
  void OnLocationBarFocusWithinChanged(bool focused) override;
  void MovePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id,
      int32_t target_index) override;
  void MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction action_id,
      int32_t delta) override;
  void MoveExtensionAction(const std::string& extension_id,
                           int32_t target_index) override;
  void MoveExtensionActionBy(const std::string& extension_id,
                             int32_t delta) override;
  void OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier,
      bool is_middle_click) override;
  void OnLhsChipClicked(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                        bool is_mouse_interaction,
                        uint32_t state_token) override;
  void OnLhsChipPointerEntered(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipPointerExited(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipFocusChanged(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier,
      bool focused) override;
  void OnLhsChipExpandAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipCollapseAnimationEnded(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) override;
  void OnLhsChipDrag(toolbar_ui_api::mojom::LhsChipIdentifier identifier,
                     ui::mojom::DragEventSource source) override;
  void OnHomeButtonDropUrl() override;
  void OnHomeButtonDropFile(const gfx::PointF& drop_position) override;
  void OnHomeButtonDropText(const std::string& text) override;
  void OnToolbarDropUrl() override;
  void OnToolbarDropText(const std::string& text) override;
  void OnToolbarDropFile(const gfx::PointF& drop_position) override;
  void ShowAvatarMenu(ShowAvatarMenuCallback callback) override;
  void SetAvatarButtonHovered(bool hovered,
                              SetAvatarButtonHoveredCallback callback) override;
  void SetAvatarButtonFocused(bool focused,
                              SetAvatarButtonFocusedCallback callback) override;
  void SetAvatarButtonIphPromoShowing(
      bool showing,
      SetAvatarButtonIphPromoShowingCallback callback) override;
  void OnAppMenuFocusChanged(bool focused) override;
  void ExecuteExtensionAction(
      extensions_bar::mojom::ExtensionActionIdPtr id) override;
  void ShowExtensionContextMenu(extensions_bar::mojom::ExtensionActionIdPtr id,
                                ui::mojom::MenuSourceType source) override;
  void UpdateExtensionHoverCard(
      const std::optional<std::string>& extension_id,
      toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) override;
  void AdjustOmniboxTextForCopy(
      const std::u16string& text,
      int32_t selection_start,
      AdjustOmniboxTextForCopyCallback callback) override;
  void OnPerformanceInterventionButtonClicked() override;
  void OnMediaButtonClicked() override;
  // Handles click events from the WebUI Glic button by forwarding them to the
  // delegate.
  void OnGlicButtonClicked() override;
  // Handles click events from the WebUI Glic actor task icon by forwarding
  // them to the delegate.
  void OnGlicActorTaskIconClicked() override;

  void FocusOut(bool reverse) override;

 private:
  mojo::Receiver<toolbar_ui_api::mojom::ToolbarUIService> service_;
  mojo::RemoteSet<toolbar_ui_api::mojom::ToolbarUIObserver> observers_;

  std::unique_ptr<ToolbarStateFetcher> state_fetcher_;
  std::unique_ptr<IconTableFetcher> icon_table_fetcher_;

  // Not owned.
  raw_ptr<MetricsReporter> metrics_reporter_;
  raw_ptr<ToolbarUIServiceDelegate> delegate_;

  // Must be the last member.
  base::WeakPtrFactory<ToolbarUIService> weak_ptr_factory_{this};
};

}  // namespace toolbar_ui_api

#endif  // CHROME_BROWSER_UI_WEBUI_WEBUI_TOOLBAR_TOOLBAR_UI_SERVICE_H_
