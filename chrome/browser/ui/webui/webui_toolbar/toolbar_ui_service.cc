// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/toolbar_ui_service.h"

#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/notimplemented.h"
#include "base/strings/stringprintf.h"
#include "base/types/expected.h"
#include "chrome/browser/ui/webui/metrics_reporter/metrics_reporter.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "mojo/public/cpp/bindings/clone_traits.h"
#include "mojo/public/mojom/base/error.mojom.h"

namespace {
using Code = mojo_base::mojom::Code;
using Error = mojo_base::mojom::Error;

// Measurement marks.
constexpr char kChangeVisibleModeToLoadingStartMark[] =
    "ToolbarUI.ChangeVisibleModeToLoading.Start";
constexpr char kChangeVisibleModeToNotLoadingStartMark[] =
    "ToolbarUI.ChangeVisibleModeToNotLoading.Start";
}  // namespace

namespace toolbar_ui_api {

ToolbarUIService::ToolbarUIService(
    mojo::PendingReceiver<toolbar_ui_api::mojom::ToolbarUIService> service,
    std::unique_ptr<ToolbarStateFetcher> state_fetcher,
    std::unique_ptr<IconTableFetcher> icon_table_fetcher,
    MetricsReporter* metrics_reporter,
    ToolbarUIServiceDelegate* delegate)
    : service_(this, std::move(service)),
      state_fetcher_(std::move(state_fetcher)),
      icon_table_fetcher_(std::move(icon_table_fetcher)),
      metrics_reporter_(metrics_reporter),
      delegate_(delegate) {
  CHECK(state_fetcher_);
}

ToolbarUIService::~ToolbarUIService() = default;

void ToolbarUIService::SetDelegate(ToolbarUIServiceDelegate* delegate) {
  delegate_ = delegate;
}

void ToolbarUIService::OnToolbarStateChanged(const mojom::ToolbarState& state) {
  auto* mark = state.reload_control_state->is_navigation_loading
                   ? kChangeVisibleModeToLoadingStartMark
                   : kChangeVisibleModeToNotLoadingStartMark;
  metrics_reporter_->Mark(mark);

  // We want to call this even if no one is listening since they'll just get
  // all the info as the initial state.
  auto icon_updates = icon_table_fetcher_->TakePendingUpdates();

  if (observers_.empty()) {
    return;
  }

  auto it = observers_.begin();
  while (true) {
    const auto& observer = *it;
    ++it;
    if (it == observers_.end()) {
      // Last item, can avoid some copies.
      observer->OnToolbarStateChanged(std::move(icon_updates), state.Clone());
      break;
    } else {
      observer->OnToolbarStateChanged(mojo::Clone(icon_updates), state.Clone());
    }
  }
}

void ToolbarUIService::GetInitialState(GetInitialStateCallback callback) {
  auto result = toolbar_ui_api::mojom::InitialState::New();
  result->state = state_fetcher_->GetToolbarState();
  result->icons = icon_table_fetcher_->GetFullState();

  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIObserver> observer;
  result->update_stream = observer.BindNewPipeAndPassReceiver();

  observers_.Add(std::move(observer));

  std::move(callback).Run(std::move(result));
}

void ToolbarUIService::OnFocusRequested(mojom::FocusRequestTarget target) {
  for (const auto& observer : observers_) {
    observer->OnFocusRequested(target);
  }
}

void ToolbarUIService::ShowSplitTabsActionMenu() {
  for (const auto& observer : observers_) {
    observer->ShowSplitTabsActionMenu();
  }
}

void ToolbarUIService::FlushObserversForTesting() {
  observers_.FlushForTesting();  // IN-TEST
}

void ToolbarUIService::ShowContextMenu(
    toolbar_ui_api::mojom::ContextMenuType menu_type,
    const gfx::RectF& bounds_in_css_pixels,
    ui::mojom::MenuSourceType source,
    std::optional<uint32_t> show_menu_token) {
  if (delegate_) {
    delegate_->HandleContextMenu(menu_type, bounds_in_css_pixels, source,
                                 show_menu_token);
  }
}

void ToolbarUIService::ShowOverflowMenu(
    std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
    const gfx::RectF& bounds_in_css_pixels,
    ui::mojom::MenuSourceType source,
    ShowOverflowMenuCallback callback) {
  if (delegate_) {
    delegate_->ShowOverflowMenu(std::move(controls), bounds_in_css_pixels,
                                source, std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(mojo_base::mojom::Error::New(
        mojo_base::mojom::Code::kFailedPrecondition,
        "ToolbarUIService: null delegate_ for ShowOverflowMenu")));
  }
}

void ToolbarUIService::OnOmniboxAction(
    toolbar_ui_api::mojom::OmniboxActionPtr action,
    OnOmniboxActionCallback callback) {
  if (delegate_) {
    std::move(callback).Run(delegate_->OnOmniboxAction(std::move(action)));
  } else {
    std::move(callback).Run(base::unexpected(
        Error::New(Code::kFailedPrecondition,
                   "ToolbarUIService: null delegate_ for OnOmniboxAction")));
  }
}

void ToolbarUIService::OnPageInitialized() {
  if (delegate_) {
    delegate_->OnPageInitialized();
  }
}

void ToolbarUIService::ShowContentSettingsBubble(
    ::toolbar_ui_api::mojom::ContentSettingImageType type,
    bool is_pointer_interaction,
    ShowContentSettingsBubbleCallback callback) {
  if (delegate_) {
    delegate_->ShowContentSettingsBubble(type, is_pointer_interaction,
                                         std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(
        Error::New(Code::kFailedPrecondition,
                   base::StringPrintf("ToolbarUIService: cannot create bubble "
                                      "without delegate_ for type: %d",
                                      static_cast<int32_t>(type)))));
  }
}

void ToolbarUIService::OnContentSettingImagePointerDown(
    ::toolbar_ui_api::mojom::ContentSettingImageType type) {
  if (delegate_) {
    delegate_->OnContentSettingImagePointerDown(type);
  }
}


void ToolbarUIService::OnPageActionClick(
    ::toolbar_ui_api::mojom::PageActionId action_id,
    ::toolbar_ui_api::mojom::PageActionTrigger trigger,
    OnPageActionClickCallback callback) {
  if (delegate_) {
    delegate_->OnPageActionClick(action_id, trigger, std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("ToolbarUIService: cannot click page action "
                           "(action_id=%d, trigger=%d) without delegate_",
                           static_cast<int>(action_id),
                           static_cast<int>(trigger)))));
  }
}

void ToolbarUIService::OnPageActionChipShowingChanged(
    ::toolbar_ui_api::mojom::PageActionId action_id,
    bool is_showing,
    OnPageActionChipShowingChangedCallback callback) {
  if (delegate_) {
    delegate_->OnPageActionChipShowingChanged(action_id, is_showing,
                                              std::move(callback));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        base::StringPrintf("ToolbarUIService: cannot change page action "
                           "chip showing (action_id=%d) without delegate_",
                           static_cast<int>(action_id)))));
  }
}

void ToolbarUIService::InvokePinnedToolbarAction(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id) {
  if (delegate_) {
    delegate_->InvokePinnedToolbarAction(action_id);
  }
}

void ToolbarUIService::OnLocationBarFocusWithinChanged(bool focused) {
  if (delegate_) {
    delegate_->OnLocationBarFocusWithinChanged(focused);
  }
}

void ToolbarUIService::MovePinnedToolbarAction(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id,
    int32_t target_index) {
  if (delegate_) {
    delegate_->MovePinnedToolbarAction(action_id, target_index);
  }
}

void ToolbarUIService::MovePinnedToolbarActionBy(
    toolbar_ui_api::mojom::PinnedToolbarAction action_id,
    int32_t delta) {
  if (delegate_) {
    delegate_->MovePinnedToolbarActionBy(action_id, delta);
  }
}

void ToolbarUIService::MoveExtensionAction(const std::string& extension_id,
                                           int32_t target_index) {
  if (delegate_) {
    delegate_->MoveExtensionAction(extension_id, target_index);
  }
}

void ToolbarUIService::MoveExtensionActionBy(const std::string& extension_id,
                                             int32_t delta) {
  if (delegate_) {
    delegate_->MoveExtensionActionBy(extension_id, delta);
  }
}

void ToolbarUIService::OnLhsChipMousePressed(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    bool is_middle_click) {
  if (delegate_) {
    delegate_->OnLhsChipMousePressed(identifier, is_middle_click);
  }
}

void ToolbarUIService::OnLhsChipClicked(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    bool is_mouse_interaction,
    uint32_t state_token) {
  if (delegate_) {
    delegate_->OnLhsChipClicked(identifier, is_mouse_interaction, state_token);
  }
}

void ToolbarUIService::OnLhsChipPointerEntered(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (delegate_) {
    delegate_->OnLhsChipPointerEntered(identifier);
  }
}

void ToolbarUIService::OnLhsChipPointerExited(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (delegate_) {
    delegate_->OnLhsChipPointerExited(identifier);
  }
}

void ToolbarUIService::OnLhsChipFocusChanged(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    bool focused) {
  if (delegate_) {
    delegate_->OnLhsChipFocusChanged(identifier, focused);
  }
}

void ToolbarUIService::OnLhsChipExpandAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (delegate_) {
    delegate_->OnLhsChipExpandAnimationEnded(identifier);
  }
}

void ToolbarUIService::OnLhsChipCollapseAnimationEnded(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
  if (delegate_) {
    delegate_->OnLhsChipCollapseAnimationEnded(identifier);
  }
}

void ToolbarUIService::OnLhsChipDrag(
    toolbar_ui_api::mojom::LhsChipIdentifier identifier,
    ui::mojom::DragEventSource source) {
  if (delegate_) {
    delegate_->OnLhsChipDrag(identifier, source);
  }
}

void ToolbarUIService::OnHomeButtonDropUrl() {
  if (delegate_) {
    delegate_->OnHomeButtonDropUrl();
  }
}

void ToolbarUIService::OnHomeButtonDropFile(const gfx::PointF& drop_position) {
  if (delegate_) {
    delegate_->OnHomeButtonDropFile(drop_position);
  }
}

void ToolbarUIService::OnHomeButtonDropText(const std::string& text) {
  if (delegate_) {
    delegate_->OnHomeButtonDropText(text);
  }
}

void ToolbarUIService::OnToolbarDropUrl() {
  if (delegate_) {
    delegate_->OnToolbarDropUrl();
  }
}

void ToolbarUIService::OnToolbarDropText(const std::string& text) {
  if (delegate_) {
    delegate_->OnToolbarDropText(text);
  }
}

void ToolbarUIService::OnToolbarDropFile(const gfx::PointF& drop_position) {
  if (delegate_) {
    delegate_->OnToolbarDropFile(drop_position);
  }
}

void ToolbarUIService::ShowAvatarMenu(ShowAvatarMenuCallback callback) {
  if (delegate_) {
    delegate_->ShowAvatarMenu();
    std::move(callback).Run({});
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        "ToolbarUIService: cannot show avatar menu without delegate_")));
  }
}

void ToolbarUIService::SetAvatarButtonHovered(
    bool hovered,
    SetAvatarButtonHoveredCallback callback) {
  if (delegate_) {
    delegate_->SetAvatarButtonHovered(hovered);
    std::move(callback).Run({});
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        "ToolbarUIService: cannot hover on avatar without delegate_")));
  }
}

void ToolbarUIService::SetAvatarButtonFocused(
    bool focused,
    SetAvatarButtonFocusedCallback callback) {
  if (delegate_) {
    delegate_->SetAvatarButtonFocused(focused);
    std::move(callback).Run({});
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        "ToolbarUIService: cannot focus on avatar without delegate_")));
  }
}

void ToolbarUIService::SetAvatarButtonIphPromoShowing(
    bool showing,
    SetAvatarButtonIphPromoShowingCallback callback) {
  if (delegate_) {
    delegate_->SetAvatarButtonIPHPromoShowing(showing);
    std::move(callback).Run({});
  } else {
    std::move(callback).Run(
        base::unexpected(Error::New(Code::kFailedPrecondition,
                                    "ToolbarUIService: cannot set IPH promo "
                                    "showing on avatar without delegate_")));
  }
}

void ToolbarUIService::OnAppMenuFocusChanged(bool focused) {
  if (delegate_) {
    delegate_->OnAppMenuFocusChanged(focused);
  }
}

void ToolbarUIService::ExecuteExtensionAction(
    extensions_bar::mojom::ExtensionActionIdPtr id) {
  if (delegate_) {
    delegate_->ExecuteExtensionAction(std::move(id));
  }
}

void ToolbarUIService::ShowExtensionContextMenu(
    extensions_bar::mojom::ExtensionActionIdPtr id,
    ui::mojom::MenuSourceType source) {
  if (delegate_) {
    delegate_->ShowExtensionContextMenu(std::move(id), source);
  }
}

void ToolbarUIService::UpdateExtensionHoverCard(
    const std::optional<std::string>& extension_id,
    toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type) {
  if (update_type ==
          toolbar_ui_api::mojom::ExtensionHoverCardUpdateType::kEvent &&
      extension_id.has_value()) {
    return;
  }
  if (extension_id.has_value() && extension_id->empty()) {
    return;
  }
  if (delegate_) {
    delegate_->UpdateExtensionHoverCard(extension_id, update_type);
  }
}

void ToolbarUIService::AdjustOmniboxTextForCopy(
    const std::u16string& text,
    int32_t selection_start,
    AdjustOmniboxTextForCopyCallback callback) {
  if (delegate_) {
    std::move(callback).Run(
        delegate_->AdjustOmniboxTextForCopy(text, selection_start));
  } else {
    std::move(callback).Run(base::unexpected(Error::New(
        Code::kFailedPrecondition,
        "ToolbarUIService: null delegate_ for AdjustOmniboxTextForCopy")));
  }
}

void ToolbarUIService::OnPerformanceInterventionButtonClicked() {
  if (delegate_) {
    delegate_->OnPerformanceInterventionButtonClicked();
  }
}

void ToolbarUIService::OnMediaButtonClicked() {
  if (delegate_) {
    delegate_->OnMediaButtonClicked();
  }
}

void ToolbarUIService::OnGlicButtonClicked() {
  if (delegate_) {
    delegate_->OnGlicButtonClicked();
  }
}

void ToolbarUIService::OnGlicActorTaskIconClicked() {
  if (delegate_) {
    delegate_->OnGlicActorTaskIconClicked();
  }
}

void ToolbarUIService::FocusOut(bool reverse) {
  if (delegate_) {
    delegate_->FocusOut(reverse);
  }
}

}  // namespace toolbar_ui_api
