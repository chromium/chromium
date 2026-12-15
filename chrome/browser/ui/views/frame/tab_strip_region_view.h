// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_FRAME_TAB_STRIP_REGION_VIEW_H_
#define CHROME_BROWSER_UI_VIEWS_FRAME_TAB_STRIP_REGION_VIEW_H_

#include <memory>
#include <optional>

#include "chrome/browser/ui/tabs/tab_data.h"
#include "chrome/browser/ui/views/frame/browser_root_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/tab_hover_card_host.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/accessible_pane_view.h"

namespace agents {
class AgentToolbarButtonsContainer;
}  // namespace agents

namespace tabs {
struct TabData;
}

class TabDragContext;
class TabDragTarget;
class TabHoverCardController;
class TabStripObserver;

class ExpandOnHoverLock {
 public:
  virtual ~ExpandOnHoverLock() = default;
};

enum class ExpandOnHoverLockType {
  // This forces the tab strip to collapse and prevents expansion. This should
  // be used when there is some other high priority UI element (e.g. omnibox)
  // that will overlay over the tab strip.
  kForceCollapse,
  // This forces the current state to persist. It should be used when the user
  // is interacting with a bubble or context menu so that their interaction with
  // the tab strip is not interrupted.
  kKeepCurrentState,
  // This forces the tab strip to be expanded and prevents collapse. This is
  // used during tab dragging so it is clear to the user which tab is being
  // dragged.
  kKeepExpanded
};

// This class serves as the single point of interaction for all consumers of
// tabstrip-related functionality. This should only be owned by BrowserView and
// backed by the View container responsible for managing the tabstrip.
class TabStripRegionView : public views::AccessiblePaneView,
                           public BrowserRootView::DropTarget,
                           public TabHoverCardHost {
  METADATA_HEADER(TabStripRegionView, views::AccessiblePaneView)

 public:
  ~TabStripRegionView() override = default;

  // TabHoverCardHost:
  views::Widget* GetHostWidget() override;
  bool IsVisibleOnScreen() const override;

  // -- Life Time Management --
  virtual void InitializeTabStrip() = 0;
  virtual void ResetTabStrip() = 0;

  // -- View State Queries --
  virtual agents::AgentToolbarButtonsContainer*
  GetAgentToolbarButtonsContainer();
  virtual bool IsTabStripEditable() const = 0;
  virtual void DisableTabStripEditingForTesting() = 0;
  virtual bool IsTabStripCloseable() const = 0;
  virtual void UpdateLoadingAnimations(const base::TimeDelta& elapsed_time) = 0;
  virtual std::optional<int> GetFocusedTabIndex() const = 0;
  virtual const tabs::TabData& GetTabData(const tabs::TabHandle& tab) = 0;
  virtual views::View* GetTabStripView() = 0;
  virtual bool IsPositionInWindowCaption(const gfx::Point& point) = 0;
  virtual TabHoverCardController* GetHoverCardController() = 0;

  // -- UI anchoring --
  virtual views::View* GetTabAnchorView(const tabs::TabHandle& tab) = 0;
  virtual views::View* GetTabGroupAnchorView(
      const tab_groups::TabGroupId& group) = 0;

  // -- Tab Group UI State --
  virtual void OnTabGroupFocusChanged(
      std::optional<tab_groups::TabGroupId> new_focused_group_id,
      std::optional<tab_groups::TabGroupId> old_focused_group_id) = 0;

  // --- Glass Frame --
  virtual void OnGlassFrameEligibilityChanged(bool is_eligible) = 0;

  // -- Drag and drop --
  virtual TabDragContext* GetDragContext() = 0;
  virtual TabDragTarget* GetTabDragTarget(
      const gfx::Point& point_in_screen) = 0;
  std::optional<BrowserRootView::DropIndex> GetDropIndex(
      const ui::DropTargetEvent& event) override = 0;
  BrowserRootView::DropTarget* GetDropTarget(
      gfx::Point loc_in_local_coords) override = 0;
  views::View* GetViewForDrop() override = 0;
  // These system drag & drop methods should forward the events to
  // TabDragController to support its fallback tab dragging mode in the case
  // where the platform can't support the usual run loop based mode.
  bool CanDrop(const OSExchangeData& data) override = 0;
  bool GetDropFormats(
      int* formats,
      std::set<ui::ClipboardFormatType>* format_types) override = 0;
  void OnDragEntered(const ui::DropTargetEvent& event) override = 0;
  int OnDragUpdated(const ui::DropTargetEvent& event) override = 0;
  void OnDragExited() override = 0;

  // -- Observers --
  virtual void SetTabStripObserver(TabStripObserver* observer) = 0;

  // -- Locks --
  virtual std::unique_ptr<ExpandOnHoverLock> GetExpandOnHoverLock(
      ExpandOnHoverLockType lock_type) = 0;
};

#endif  // CHROME_BROWSER_UI_VIEWS_FRAME_TAB_STRIP_REGION_VIEW_H_
