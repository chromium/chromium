// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_HOVER_CARD_ANCHOR_TARGET_H_
#define CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_HOVER_CARD_ANCHOR_TARGET_H_

#include <variant>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_footer_view.h"
#include "chrome/browser/ui/views/tabs/hovercard/fade_label_view.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/view_tracker.h"

namespace tabs {
struct TabData;
struct TabGroupData;
}  // namespace tabs

class TabResourceUsage;

struct TabCardData {
  TabCardData();
  ~TabCardData();
  FadeLabelViewData title_data;
  FadeLabelViewData domain_data;
  AlertFooterRowData alert_data;

  // The `CollaborationMessagingRowData` needs the Widget from the
  // TabHoverCardBubbleView so we make it in that class instead of here.
  gfx::Image collaboration_avatar;
  bool show_collaboration_messaging = false;
  std::u16string collaboration_message;

  scoped_refptr<const TabResourceUsage> tab_resource_usage;
  scoped_refptr<ThumbnailImage> thumbnail;
  bool show_discard_status = false;
  bool is_tab_discarded = false;
  bool is_crashed = false;
};

struct GroupCardData {
  GroupCardData();
  ~GroupCardData();
  FadeLabelViewData group_title_data;
  std::vector<FadeLabelViewData> tab_title_data;
  FadeLabelViewData excess_tab_data;
};

namespace views {
class View;
}  // namespace views

// HoverCardAnchorTarget is a base class for targets that display a
// TabHoverCardBubbleView on hover. It supplies the necessary data for
// anchoring and rendering, and can be implemented by Views such as Tab and
// TabView as well as non-View targets backed by a `views::ViewSubregionAnchor`
// on a shared host view (e.g., WebView).
class HoverCardAnchorTarget {
 public:
  using CardData = std::variant<std::monostate, TabCardData, GroupCardData>;

  explicit HoverCardAnchorTarget(views::View* view = nullptr);
  virtual ~HoverCardAnchorTarget();

  // Returns true if the anchor target should get a thumbnail on
  // its hover card.
  virtual bool NeedsToShowThumbnail() const = 0;

  // Determines if `this` is a valid target.
  virtual bool IsValidHoverCardTarget() const = 0;

  const CardData& data() const { return hover_card_data_; }

  virtual views::BubbleAnchor GetAnchor() = 0;

  // Returns the backing `views::View` observed for deletion and visibility
  // changes, or nullptr if this target is not backed by a `views::View` (or if
  // the backing view has already been destroyed).
  views::View* GetView();
  const views::View* GetView() const;

  // Returns the screen-space bounds of this anchor target. Defaults to the
  // backing `views::View`'s anchor bounds when present, or an empty rect
  // otherwise. Subclasses backed by a `views::ViewSubregionAnchor` or virtual
  // geometry should override this to return their target bounds.
  virtual gfx::Rect GetHoverCardAnchorBoundsInScreen() const;

  // Returns true if this target (or one of its descendants) currently has
  // keyboard focus, allowing hover cards to show immediately without delay.
  // Defaults to checking focus on the backing `views::View`. Subclasses that
  // share a backing view across multiple logical targets (e.g. a WebView
  // hosting WebUI tabs) should override this to report the logical target's
  // focus state.
  virtual bool HasKeyboardFocus() const;

  virtual views::BubbleBorder::Arrow GetAnchorPosition() const = 0;

  // Registers a callback invoked synchronously when this target is destroyed.
  base::CallbackListSubscription RegisterDestroyingCallback(
      base::OnceClosure callback);

 protected:
  void SetHoverCardDataFrom(const tabs::TabData& data);
  void SetHoverCardDataFrom(const tabs::TabGroupData& group_data);

 private:
  views::ViewTracker view_tracker_;
  CardData hover_card_data_;
  base::OnceClosureList destroying_callbacks_;
};

#endif  // CHROME_BROWSER_UI_VIEWS_TABS_HOVERCARD_HOVER_CARD_ANCHOR_TARGET_H_
