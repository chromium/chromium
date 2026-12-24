// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/infobars/infobar_container_view.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <numeric>

#include "base/auto_reset.h"
#include "base/containers/adapters.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/infobars/batch_progress_tracker.h"
#include "chrome/browser/ui/views/infobars/infobar_view.h"
#include "chrome/grit/generated_resources.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/insets_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/cascading_property.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

class ContentShadow : public views::View {
  METADATA_HEADER(ContentShadow, views::View)

 public:
  ContentShadow();

 protected:
  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void OnPaint(gfx::Canvas* canvas) override;
  void OnThemeChanged() override;
};

ContentShadow::ContentShadow() {
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
}

gfx::Size ContentShadow::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  return gfx::Size(0, views::BubbleBorder::GetBorderAndShadowInsets().height());
}

void ContentShadow::OnPaint(gfx::Canvas* canvas) {
  // Outdent the sides to make the shadow appear uniform in the corners.
  gfx::RectF container_bounds(parent()->GetLocalBounds());
  View::ConvertRectToTarget(parent(), this, &container_bounds);
  container_bounds.Inset(
      gfx::InsetsF::VH(0, -views::BubbleBorder::kShadowBlur));

  views::BubbleBorder::DrawBorderAndShadow(gfx::RectFToSkRect(container_bounds),
                                           canvas, GetColorProvider());
}

void ContentShadow::OnThemeChanged() {
  views::View::OnThemeChanged();
  // ContentShadow is a layer, it needs to be manually marked for redraw when
  // the theme changes.
  SchedulePaint();
}

BEGIN_METADATA(ContentShadow)
END_METADATA

}  // namespace

constexpr int kSeparatorHeightDip = 1;

InfoBarContainerView::InfoBarContainerView(Delegate* delegate)
    : infobars::InfoBarContainerWithPriority(delegate) {
  // Views default to visible. InfoBarContainerView previously relied on its
  // initial layout pass to discover that it had no infobars and hide itself.
  // When startup layout is deferred while invisible, relying on layout causes
  // queries like UpdateWindowControlsOverlayAvailable() to see an empty
  // container as visible. Start hidden by default until infobars are added.
  SetVisible(false);
  SetID(VIEW_ID_INFO_BAR_CONTAINER);
  SetProperty(views::kElementIdentifierKey, kInfoBarContainerElementId);
  content_shadow_ = AddChildView(std::make_unique<ContentShadow>());
  views::SetCascadingColorProviderColor(this, views::kCascadingBackgroundColor,
                                        kColorToolbar);
  SetBackground(
      views::CreateSolidBackground(kColorInfoBarContentAreaSeparator));

  GetViewAccessibility().SetRole(ax::mojom::Role::kGroup);
  GetViewAccessibility().SetName(
      l10n_util::GetStringUTF8(IDS_ACCNAME_INFOBAR_CONTAINER));
}

InfoBarContainerView::~InfoBarContainerView() {
  RemoveAllInfoBarsForDestruction();
}

bool InfoBarContainerView::IsEmpty() const {
  // NOTE: Can't check if the size IsEmpty() since it's always 0-width.
  return GetPreferredSize().height() == 0;
}

void InfoBarContainerView::Layout(PassKey) {
  const auto set_bounds = [this](int top, View* child) {
    const int height = static_cast<InfoBarView*>(child)->computed_height();
    // Only add a separator between two infobars that both have non-zero height,
    // matching CalculatePreferredSize().
    const int add_separator_height =
        (top > 0 && height > 0) ? kSeparatorHeightDip : 0;
    child->SetBounds(0, top + add_separator_height, width(), height);
    return child->bounds().bottom();
  };
  CHECK_EQ(content_shadow_, children().back(), base::NotFatalUntil::M162);
  const int top = std::accumulate(children().begin(),
                                  std::prev(children().end()), 0, set_bounds);

  // The shadow is positioned flush with the bottom infobar, with the separator
  // there drawn by the shadow code (so we don't have to extend our bounds out
  // to be able to draw it; see comments in CalculatePreferredSize() on why the
  // shadow is drawn outside the container bounds).
  content_shadow_->SetBounds(0, top, width(),
                             content_shadow_->GetPreferredSize().height());
}

gfx::Size InfoBarContainerView::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  const auto enlarge_size = [](const gfx::Size& size, const View* child) {
    const gfx::Size child_size = child->GetPreferredSize();
    // Only add a separator between two infobars that both have non-zero height;
    // otherwise a zero-height closing or opening infobar would inflate the
    // preferred height by kSeparatorHeightDip and make IsEmpty() return false.
    const int add_separator_height =
        (size.height() > 0 && child_size.height() > 0) ? kSeparatorHeightDip
                                                       : 0;
    return gfx::Size(
        std::max(size.width(), child_size.width()),
        size.height() + child_size.height() + add_separator_height);
  };
  // Don't reserve space for the bottom shadow here.  Because the shadow paints
  // to its own layer and this class doesn't, it can paint outside the size
  // computed here.  Not including the shadow bounds means the browser will
  // automatically lay out web content beginning below the bottom infobar
  // (instead of below the shadow), and clicks in the shadow region will go to
  // the web content instead of the infobars; both of these effects are
  // desirable.  On the other hand, it also means the browser doesn't know the
  // shadow is there and could lay out something atop it or size the window too
  // small for it; but these are unlikely.
  CHECK_EQ(content_shadow_, children().back(), base::NotFatalUntil::M162);
  return std::accumulate(children().cbegin(), std::prev(children().cend()),
                         gfx::Size(), enlarge_size);
}

void InfoBarContainerView::ChangeInfoBarManager(
    infobars::InfoBarManager* infobar_manager) {
  if (infobar_manager &&
      base::FeatureList::IsEnabled(features::kInfoBarQueuedCountPill)) {
    // Subscribe the tab's tracker before `InfoBarContainerWithPriority`
    // subscribes `this`, so `BatchProgressTracker` reconciles removals and
    // replacements prior to the container's observer callbacks.
    BatchProgressTracker::GetOrCreate(*infobar_manager);
  }
  {
    base::AutoReset<bool> defer(&defer_indicator_updates_, true);
    InfoBarContainerWithPriority::ChangeInfoBarManager(infobar_manager);
  }
  UpdateQueuedIndicator();
}

void InfoBarContainerView::PlatformSpecificAddInfoBar(
    infobars::InfoBar* infobar,
    size_t position) {
  AddChildViewAt(static_cast<InfoBarView*>(infobar),
                 static_cast<int>(position));
  if (!defer_indicator_updates_) {
    UpdateQueuedIndicator();
  }
}

void InfoBarContainerView::PlatformSpecificRemoveInfoBar(
    infobars::InfoBar* infobar) {
  auto* infobar_view = static_cast<InfoBarView*>(infobar);
  if (queued_indicator_host_ == infobar) {
    queued_indicator_host_ = nullptr;
    indicator_shown_on_host_at_ = base::TimeTicks();
  }

  infobar_view->SetQueuedInfoBarPosition(0, 0,
                                         base::PassKey<InfoBarContainerView>());
  RemoveChildView(infobar_view);
  if (!defer_indicator_updates_) {
    UpdateQueuedIndicator(infobar);
  }
}

void InfoBarContainerView::PlatformSpecificWillRemoveInfoBar(
    infobars::InfoBar* infobar) {
  // If there are no pending infobars to surface, there's no need to track
  // focus for restoration, as no new infobar will immediately appear.
  if (!HasPendingInfoBars()) {
    restore_focus_on_next_shown_ = false;
    return;
  }

  auto* focus_manager = GetFocusManager();
  if (!focus_manager) {
    restore_focus_on_next_shown_ = false;
    return;
  }

  // Determine the currently focused view. In environments where the window
  // might not be fully active (e.g., Wayland during tests or under certain
  // window manager states), `GetFocusedView()` returns null. In these cases,
  // we must fall back to `GetStoredFocusView()` which tracks the view that
  // *will* receive focus when the widget becomes active.
  views::View* focused_view = focus_manager->GetFocusedView();
  if (!focused_view) {
    focused_view = focus_manager->GetStoredFocusView();
  }

  // Only restore focus to the next infobar if the focus currently resides
  // within the infobar being removed. This prevents stealing focus from
  // unrelated UI elements when a background infobar is dismissed.
  restore_focus_on_next_shown_ =
      static_cast<InfoBarView*>(infobar)->Contains(focused_view);
}

void InfoBarContainerView::PlatformSpecificInfoBarShown(
    infobars::InfoBar* infobar) {
  auto* info_bar_view = static_cast<InfoBarView*>(infobar);
  CHECK(info_bar_view);

  if (!restore_focus_on_next_shown_) {
    return;
  }

  // Reset the flag to ensure focus is only restored once per removal event.
  restore_focus_on_next_shown_ = false;

  // Prefer focusing the dismiss button if available, as it's the most common
  // interactive element. If the infobar lacks a dismiss button, fall back to
  // focusing the entire infobar view to maintain accessibility context.
  views::View* view_to_focus =
      info_bar_view->GetViewByElementId(InfoBarView::kDismissButtonElementId);
  if (!view_to_focus) {
    view_to_focus = info_bar_view;
  }

  views::Widget* widget = GetWidget();
  if (widget && !widget->IsActive() && GetFocusManager()) {
    GetFocusManager()->SetStoredFocusView(view_to_focus);
  } else {
    view_to_focus->RequestFocus();
  }
}

void InfoBarContainerView::PlatformSpecificPendingInfoBarCountChanged(
    size_t count) {
  if (!defer_indicator_updates_) {
    UpdateQueuedIndicator();
  }
}

void InfoBarContainerView::OnInfoBarRemoved(infobars::InfoBar* infobar,
                                            bool animate) {
  if (infobar == queued_indicator_host_ &&
      !indicator_shown_on_host_at_.is_null()) {
    base::UmaHistogramLongTimes(
        "InfoBar.PendingIndicator.HostResolveTime",
        base::TimeTicks::Now() - indicator_shown_on_host_at_);
    indicator_shown_on_host_at_ = base::TimeTicks();
  }

  {
    base::AutoReset<bool> defer(&defer_indicator_updates_, true);
    InfoBarContainerWithPriority::OnInfoBarRemoved(infobar, animate);
  }
  UpdateQueuedIndicator(infobar);
}

void InfoBarContainerView::OnInfoBarReplaced(infobars::InfoBar* old_infobar,
                                             infobars::InfoBar* new_infobar) {
  const bool was_indicator_host = (old_infobar == queued_indicator_host_);
  const base::TimeTicks indicator_shown_at = indicator_shown_on_host_at_;
  {
    base::AutoReset<bool> defer(&defer_indicator_updates_, true);
    InfoBarContainerWithPriority::OnInfoBarReplaced(old_infobar, new_infobar);
  }
  if (was_indicator_host) {
    indicator_shown_on_host_at_ = indicator_shown_at;
  }
  UpdateQueuedIndicator(/*removing=*/nullptr,
                        /*preserve_indicator_host=*/was_indicator_host);
  if (was_indicator_host && indicator_shown_on_host_at_.is_null() &&
      !indicator_shown_at.is_null()) {
    base::UmaHistogramLongTimes("InfoBar.PendingIndicator.HostResolveTime",
                                base::TimeTicks::Now() - indicator_shown_at);
  }
}

void InfoBarContainerView::UpdateQueuedIndicator(
    const infobars::InfoBar* removing,
    bool preserve_indicator_host) {
  if (defer_indicator_updates_ ||
      !base::FeatureList::IsEnabled(features::kInfoBarQueuedCountPill)) {
    return;
  }

  const size_t pending_count = PendingInfoBarCount();
  bool checked_bottom_staying = false;
  bool has_staying_eligible_bar = false;
  InfoBarView* host = nullptr;

  for (infobars::InfoBar* infobar : base::Reversed(infobars())) {
    if (infobar == removing || !infobar->owner()) {
      continue;
    }

    const bool eligible = BatchProgressTracker::IsEligibleInfoBar(infobar);
    if (!checked_bottom_staying) {
      checked_bottom_staying = true;
      if (eligible) {
        host = static_cast<InfoBarView*>(infobar);
      }
    }
    if (eligible) {
      has_staying_eligible_bar = true;
      break;
    }
  }

  BatchProgressTracker::Position position;
  if (auto* tracker = BatchProgressTracker::Get(manager())) {
    position =
        tracker->ResolvePosition(host, has_staying_eligible_bar, pending_count);
  }
  if (!position.should_show()) {
    host = nullptr;
  }

  // Only hide the previous host's label if that infobar is staying open (e.g.
  // suppressed by a newly arrived critical-security bar). Leaving the label
  // intact on a closing infobar avoids a horizontal layout jump during its
  // exit animation.
  if (queued_indicator_host_ && queued_indicator_host_ != host &&
      queued_indicator_host_ != removing && queued_indicator_host_->owner()) {
    queued_indicator_host_->SetQueuedInfoBarPosition(
        0, 0, base::PassKey<InfoBarContainerView>());
  }

  const InfoBarView* previous_host = queued_indicator_host_;
  queued_indicator_host_ = host;
  if (!host) {
    indicator_shown_on_host_at_ = base::TimeTicks();
    return;
  }

  host->SetQueuedInfoBarPosition(position.index, position.total,
                                 base::PassKey<InfoBarContainerView>());

  if (pending_count == 0) {
    indicator_shown_on_host_at_ = base::TimeTicks();
    return;
  }

  const bool newly_shown_with_pending =
      (host != previous_host && !preserve_indicator_host) ||
      indicator_shown_on_host_at_.is_null();
  if (newly_shown_with_pending) {
    indicator_shown_on_host_at_ = base::TimeTicks::Now();
    if (host->delegate()) {
      base::UmaHistogramSparse("InfoBar.PendingIndicator.Shown",
                               host->delegate()->GetIdentifier());
    }
    base::UmaHistogramExactLinear("InfoBar.PendingIndicator.CountAtShow",
                                  base::saturated_cast<int>(pending_count), 10);
  }
}

BEGIN_METADATA(InfoBarContainerView)
END_METADATA
