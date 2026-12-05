// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/actor_surface_handle.h"

#include <cstdint>
#include <limits>
#include <optional>
#include <ostream>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface.h"

namespace actor {
namespace {

// Lookup table to back ActorSurfaceHandle::Get().
//
// The tab bookkeeping below is compiled out on iOS, which doesn't use
// TabInterface. These ifdefs can go away if TabInterface becomes
// cross-platform.
class ActorSurfaceLookup {
 public:
  static ActorSurfaceLookup& GetInstance() {
    static base::NoDestructor<ActorSurfaceLookup> lookup;
    return *lookup;
  }

  ActorSurface* Get(ActorSurfaceHandle actor_surface_handle) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto it = registered_surfaces_.find(actor_surface_handle);
    return it == registered_surfaces_.end() ? nullptr : it->second.get();
  }

  int32_t GetNextRawValue() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (base::FeatureList::IsEnabled(kUseTabHandleAsSurfaceHandle)) {
      // TODO(b/565820285): Remove with kUseTabHandleAsSurfaceHandle. While it
      // is enabled, tab-backed surfaces take their tab's (positive) raw value
      // in ActorSurfaceRegistry, so every handle minted here is for a headless
      // surface and counts down from -1 to stay clear of tab values.
      CHECK_GT(next_headless_handle_, std::numeric_limits<int32_t>::min());
      return next_headless_handle_--;
    }
    CHECK_LT(next_handle_, std::numeric_limits<int32_t>::max());
    return next_handle_++;
  }

  void Register(ActorSurfaceHandle actor_surface_handle,
                ActorSurface* surface) {
    CHECK(!actor_surface_handle.is_null());
    CHECK(surface);
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto [it, inserted] =
        registered_surfaces_.emplace(actor_surface_handle, surface);
    CHECK(inserted) << "Duplicate ActorSurfaceHandle: " << actor_surface_handle;
  }

  void Unregister(ActorSurfaceHandle actor_surface_handle) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    auto it = registered_surfaces_.find(actor_surface_handle);
    CHECK(it != registered_surfaces_.end());
#if !BUILDFLAG(IS_IOS)
    std::optional<tabs::TabHandle> tab = it->second->GetTabHandle();
#endif  // !BUILDFLAG(IS_IOS)
    registered_surfaces_.erase(it);

#if !BUILDFLAG(IS_IOS)
    // Without a task runner (e.g. very late in shutdown) the entry could never
    // be cleared, so don't record it.
    if (!tab || !base::SequencedTaskRunner::HasCurrentDefault()) {
      return;
    }
    recently_destroyed_tabs_[*tab] = actor_surface_handle;
    // Clear the destroyed handle after a PostTask. Safe to use base::Unretained
    // since ActorSurfaceLookup is a singleton.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&ActorSurfaceLookup::ForgetDestroyedTab,
                                  base::Unretained(this), *tab));
#endif  // !BUILDFLAG(IS_IOS)
  }

#if !BUILDFLAG(IS_IOS)
  // Linear in the number of live surfaces (roughly the number of open tabs),
  // which keeps this lookup consistent with each surface's current backing
  // without a second index to maintain. Falls back to surfaces destroyed
  // earlier in the current task; see `recently_destroyed_tabs_`.
  ActorSurfaceHandle GetForTab(tabs::TabHandle tab) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    for (const auto& [actor_surface_handle, surface] : registered_surfaces_) {
      if (surface->GetTabHandle() == tab) {
        return actor_surface_handle;
      }
    }
    // Maybe the tab was just deleted. Find it from the recent deletions.
    auto it = recently_destroyed_tabs_.find(tab);
    return it == recently_destroyed_tabs_.end() ? ActorSurfaceHandle::Null()
                                                : it->second;
  }

  // Linear in the number of live surfaces, like GetForTab().
  ActorSurfaceHandle GetForWebContents(
      const content::WebContents* web_contents) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    for (const auto& [actor_surface_handle, surface] : registered_surfaces_) {
      if (surface->GetWebContents() == web_contents) {
        return actor_surface_handle;
      }
    }
    return ActorSurfaceHandle::Null();
  }

  // Inverse of GetForTab(). Falls back to surfaces destroyed earlier in the
  // current task; see `recently_destroyed_tabs_`.
  tabs::TabHandle GetTabForHandle(
      ActorSurfaceHandle actor_surface_handle) const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (ActorSurface* surface = Get(actor_surface_handle)) {
      return surface->GetTabHandle().value_or(tabs::TabHandle::Null());
    }
    // Maybe the surface's tab was just deleted. Find it from the recent
    // deletions.
    for (const auto& [tab, destroyed_handle] : recently_destroyed_tabs_) {
      if (destroyed_handle == actor_surface_handle) {
        return tab;
      }
    }
    return tabs::TabHandle::Null();
  }
#endif  // !BUILDFLAG(IS_IOS)

 private:
#if !BUILDFLAG(IS_IOS)
  void ForgetDestroyedTab(tabs::TabHandle tab) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    recently_destroyed_tabs_.erase(tab);
  }
#endif  // !BUILDFLAG(IS_IOS)

  // Map of all live surfaces across profiles, keyed by handle.
  base::flat_map<ActorSurfaceHandle, raw_ptr<ActorSurface>> registered_surfaces_
      GUARDED_BY_CONTEXT(sequence_checker_);

#if !BUILDFLAG(IS_IOS)
  // Tab-backed surfaces destroyed during the current task, keyed by their tab.
  // A tab's surface is destroyed with its TabFeatures, which happens before
  // TabStripModel notifies observers of the removal while the tab itself is
  // still alive. Keeping the handle until the current task completes lets
  // those observers still map the tab to its (now destroyed) surface handle.
  // The entry is cleaned up shortly with a PostTask, so the map never grows
  // unbounded.
  base::flat_map<tabs::TabHandle, ActorSurfaceHandle> recently_destroyed_tabs_
      GUARDED_BY_CONTEXT(sequence_checker_);
#endif  // !BUILDFLAG(IS_IOS)

  // Monotonically increasing positive handle counter (> 0). Used for all
  // surfaces when kUseTabHandleAsSurfaceHandle is disabled.
  int32_t next_handle_ GUARDED_BY_CONTEXT(sequence_checker_) = 1;

  // Will be removed after the refactor is complete. Monotonically decreasing
  // negative handle counter (< 0) used for headless surfaces while
  // kUseTabHandleAsSurfaceHandle is enabled and tab-backed surfaces reuse
  // tabs::TabHandle::raw_value().
  int32_t next_headless_handle_ GUARDED_BY_CONTEXT(sequence_checker_) = -1;

  SEQUENCE_CHECKER(sequence_checker_);
};

}  // namespace

ActorSurface* ActorSurfaceHandle::Get() const {
  if (is_null()) {
    return nullptr;
  }
  return ActorSurfaceLookup::GetInstance().Get(*this);
}

#if !BUILDFLAG(IS_IOS)
tabs::TabHandle ActorSurfaceHandle::GetTabHandle() const {
  if (is_null()) {
    return tabs::TabHandle::Null();
  }
  return ActorSurfaceLookup::GetInstance().GetTabForHandle(*this);
}

// static
ActorSurfaceHandle ActorSurfaceHandle::From(tabs::TabHandle tab) {
  if (tab == tabs::TabHandle::Null()) {
    return Null();
  }
  return ActorSurfaceLookup::GetInstance().GetForTab(tab);
}

// static
ActorSurfaceHandle ActorSurfaceHandle::From(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return Null();
  }
  if (tabs::TabInterface* tab =
          tabs::TabInterface::MaybeGetFromContents(web_contents)) {
    return From(tab->GetHandle());
  }
  // Not a tab's WebContents, so it may back a headless page.
  return ActorSurfaceLookup::GetInstance().GetForWebContents(web_contents);
}
#endif  // !BUILDFLAG(IS_IOS)

// static
ActorSurfaceHandle ActorSurfaceHandle::CreateForTesting() {
  return NextHandle();
}

// static
ActorSurfaceHandle ActorSurfaceHandle::NextHandle() {
  return ActorSurfaceHandle(
      ActorSurfaceLookup::GetInstance().GetNextRawValue());
}

// static
void ActorSurfaceHandle::Register(ActorSurfaceHandle actor_surface_handle,
                                  ActorSurface* surface) {
  ActorSurfaceLookup::GetInstance().Register(actor_surface_handle, surface);
}

// static
void ActorSurfaceHandle::Unregister(ActorSurfaceHandle actor_surface_handle) {
  ActorSurfaceLookup::GetInstance().Unregister(actor_surface_handle);
}

std::ostream& operator<<(std::ostream& os,
                         ActorSurfaceHandle actor_surface_handle) {
  return os << "ActorSurfaceHandle(" << actor_surface_handle.raw_value() << ")";
}

}  // namespace actor
