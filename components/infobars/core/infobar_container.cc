// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/infobars/core/infobar_container.h"

#include <stddef.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "components/infobars/core/infobar.h"
#include "components/infobars/core/infobar_delegate.h"
#include "components/infobars/core/infobar_manager.h"

namespace infobars {

InfoBarContainer::Delegate::~Delegate() = default;

InfoBarContainer::InfoBarContainer(Delegate* delegate)
    : delegate_(delegate), ignore_infobar_state_changed_(false) {}

InfoBarContainer::~InfoBarContainer() {
  // RemoveAllInfoBarsForDestruction() should have already cleared our infobars.
  DCHECK(infobars_.empty());
}

void InfoBarContainer::ChangeInfoBarManager(InfoBarManager* infobar_manager) {
  scoped_observation_.Reset();

  bool state_changed = false;
  {
    // Ignore intermediate state changes.  We'll manually trigger processing
    // once we're finished.
    base::AutoReset<bool> ignore_changes(&ignore_infobar_state_changed_, true);

    // Hides all infobars in this container without animation.
    while (!infobars_.empty()) {
      InfoBar* infobar = infobars_.front();
      // Inform the infobar that it's hidden.  If it was already closing, this
      // deletes it.  Otherwise, this ensures the infobar will be deleted if
      // it's closed while it's not in an InfoBarContainer.
      infobar->Hide(false);
      state_changed = true;
    }

    if (infobar_manager) {
      scoped_observation_.Observe(infobar_manager);

      for (size_t i = 0; i < manager()->infobars().size(); ++i) {
        AddInfoBar(manager()->infobars()[i], i, false);
        state_changed = true;
      }
    }
  }

  // Now that everything is up to date, signal the delegate to re-layout.
  if (state_changed) {
    OnInfoBarStateChanged(false);
  }
}

void InfoBarContainer::OnInfoBarStateChanged(bool is_animating) {
  if (ignore_infobar_state_changed_) {
    return;
  }
  if (delegate_) {
    delegate_->InfoBarContainerStateChanged(is_animating);
  }
  PlatformSpecificInfoBarStateChanged(is_animating);
}

void InfoBarContainer::RemoveInfoBar(InfoBar* infobar) {
  infobar->set_container(nullptr);
  CHECK_GT(std::erase(infobars_, infobar), 0u);
  PlatformSpecificRemoveInfoBar(infobar);
}

bool InfoBarContainer::ShouldHideInFullscreen() const {
  CHECK(scoped_observation_.IsObserving());
  return manager()->ShouldHideInFullscreen();
}

void InfoBarContainer::RemoveAllInfoBarsForDestruction() {
  // Before we remove any children, we reset |delegate_|, so that no removals
  // will result in us trying to call
  // delegate_->InfoBarContainerStateChanged().  This is important because at
  // this point |delegate_| may be shutting down, and it's at best unimportant
  // and at worst disastrous to call that.
  delegate_ = nullptr;
  ChangeInfoBarManager(nullptr);
}

void InfoBarContainer::OnInfoBarAdded(InfoBar* infobar) {
  AddInfoBar(infobar, infobars_.size(), true);
}

void InfoBarContainer::OnInfoBarRemoved(InfoBar* infobar, bool animate) {
  CHECK(scoped_observation_.IsObserving());
  PlatformSpecificWillRemoveInfoBar(infobar);
  infobar->Hide(manager()->animations_enabled() && animate);
}

void InfoBarContainer::OnInfoBarReplaced(InfoBar* old_infobar,
                                         InfoBar* new_infobar) {
  PlatformSpecificReplaceInfoBar(old_infobar, new_infobar);
  InfoBars::const_iterator i = std::ranges::find(infobars_, old_infobar);
  CHECK(i != infobars_.end());
  size_t position = i - infobars_.begin();
  old_infobar->Hide(false);
  AddInfoBar(new_infobar, std::min(position, infobars_.size()), false);
}

void InfoBarContainer::OnManagerWillBeDestroyed(
    InfoBarManager* infobar_manager) {
  CHECK_EQ(manager(), infobar_manager);
  scoped_observation_.Reset();
}

void InfoBarContainer::AddInfoBar(InfoBar* infobar,
                                  size_t position,
                                  bool animate) {
  DCHECK(!std::ranges::contains(infobars_, infobar));
  DCHECK_LE(position, infobars_.size());
  infobars_.insert(infobars_.begin() + position, infobar);
  PlatformSpecificAddInfoBar(infobar, position);
  infobar->set_container(this);
  CHECK(manager());
  {
    // The delegate's layout can remove and delete the infobar, e.g. by
    // reloading a discarded tab, so notify it only once we're done here.
    base::AutoReset<bool> ignore_changes(&ignore_infobar_state_changed_, true);
    infobar->Show(manager()->animations_enabled() && animate);
  }

  // Record the infobar being displayed.
  DCHECK_NE(InfoBarDelegate::INVALID, infobar->GetIdentifier());
  base::UmaHistogramSparse("InfoBar.Shown", infobar->GetIdentifier());
  base::UmaHistogramExactLinear("InfoBar.CountAtShow", infobars_.size(), 10);

  // Notify the delegate before PlatformSpecificInfoBarShown() so the container
  // is laid out and visible before focus restoration runs, while guarding
  // against the delegate synchronously removing or deleting `infobar`.
  base::WeakPtr<InfoBar> weak_infobar = infobar->AsWeakPtr();
  OnInfoBarStateChanged(std::as_const(*infobar).animation().is_animating());
  if (weak_infobar && weak_infobar->owner() &&
      std::ranges::contains(infobars_, weak_infobar.get())) {
    PlatformSpecificInfoBarShown(weak_infobar.get());
  }
}

}  // namespace infobars
