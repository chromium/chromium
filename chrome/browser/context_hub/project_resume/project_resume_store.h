// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_RESUME_STORE_H_
#define CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_RESUME_STORE_H_

#include <optional>
#include <vector>

#include "base/functional/callback_forward.h"

namespace personal_context::proto {
class ProjectCard;
}  // namespace personal_context::proto

namespace context_hub {

// Abstract interface for storing a snapshot of Project Resume cards in the
// browser. Cards are kept as the Context Memory Service `ProjectCard` protos.
// Results are delivered through callbacks, like the other Context Hub stores,
// so that an implementation can be backed by storage that is not readable on
// the calling sequence. Implementations may run callbacks synchronously.
class ProjectResumeStore {
 public:
  // Run when a write has completed. May be null.
  using OperationCallback = base::OnceClosure;
  using GetCardsCallback = base::OnceCallback<void(
      std::optional<std::vector<personal_context::proto::ProjectCard>>)>;

  virtual ~ProjectResumeStore() = default;

  // Replaces the cached Project Resume snapshot and stamps its update time.
  // Implementations may keep only a bounded prefix of `cards`, so a later
  // `GetCards()` can return fewer cards than were passed here. Pass `cards` in
  // the order in which they should be kept.
  virtual void SetCards(std::vector<personal_context::proto::ProjectCard> cards,
                        OperationCallback callback) = 0;

  // Runs `callback` with the cached Project Resume snapshot if present and
  // within TTL, or with `std::nullopt` if no snapshot has been stored or the
  // cached snapshot has expired. An expired snapshot is discarded. An empty
  // vector means a snapshot with no cards was stored.
  virtual void GetCards(GetCardsCallback callback) = 0;

  // Clears any cached Project Resume snapshot.
  virtual void Clear(OperationCallback callback) = 0;
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_PROJECT_RESUME_STORE_H_
