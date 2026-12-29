// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_CORE_ACTOR_SURFACE_H_
#define COMPONENTS_ACTOR_CORE_ACTOR_SURFACE_H_

#include <optional>

#include "base/supports_user_data.h"
#include "build/build_config.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/tabs/public/tab_interface.h"

#if !BUILDFLAG(IS_IOS)
namespace content {
class WebContents;
}  // namespace content
#endif  // !BUILDFLAG(IS_IOS)

namespace actor {

// An actuation surface for the actor, backed by either a visible browser tab
// or an unparented headless WebContents.
//
// Ownership and lifecycle:
//  - Surfaces are owned per-profile by ActorSurfaceRegistry.
//  - A surface's lifetime is strictly aligned with its backing tab or headless
//    WebContents: ActorSurfaceRegistry observes tab detach/deletion, and is
//    the only caller of its delegate's DestroyHeadlessWebContents(), so it
//    destroys the ActorSurface before its backing tab or WebContents goes away.
//    A live ActorSurface never holds a dangling tab or WebContents, and
//    GetWebContents() is always non-null.
//  - Each live surface is registered in a process-wide lookup table on
//    construction and unregistered on destruction, allowing
//    ActorSurfaceHandle::Get() to safely resolve a handle to a live
//    ActorSurface* (or nullptr once destroyed) without needing a registry
//    reference.
//  - Embedders attach per-surface data (e.g. Chrome's ActorTabData) through
//    base::SupportsUserData. It lives as long as the surface, so it is kept
//    across promotion and demotion.
class ActorSurface : public base::SupportsUserData {
 public:
  ~ActorSurface() override = default;

  // Unique ID for the surface. Stable across promotion and demotion, and safe
  // to pass around since Get() returns null if the surface is destroyed.
  virtual ActorSurfaceHandle GetHandle() const = 0;

  // True if this surface is currently backed by a visible browser tab.
  virtual bool IsTab() const = 0;

  // Nullopt when headless.
  virtual std::optional<tabs::TabHandle> GetTabHandle() const = 0;

#if !BUILDFLAG(IS_IOS)
  // Never null. For tabs this is resolved dynamically, since the tab's
  // WebContents can be swapped (e.g. on discard).
  virtual content::WebContents* GetWebContents() const = 0;
#endif  // !BUILDFLAG(IS_IOS)
};

}  // namespace actor

#endif  // COMPONENTS_ACTOR_CORE_ACTOR_SURFACE_H_
