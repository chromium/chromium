// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_IN_MEMORY_PROJECT_RESUME_STORE_H_
#define CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_IN_MEMORY_PROJECT_RESUME_STORE_H_

#include <stddef.h>

#include <optional>
#include <vector>

#include "base/time/time.h"
#include "chrome/browser/context_hub/project_resume/project_resume_store.h"

namespace personal_context::proto {
class ProjectCard;
}  // namespace personal_context::proto

namespace context_hub {

// In-memory implementation of `ProjectResumeStore` with TTL expiration.
// Nothing is persisted to disk; the snapshot lives only as long as this
// object.
class InMemoryProjectResumeStore : public ProjectResumeStore {
 public:
  // Maximum number of cards kept in a snapshot. This is a safety bound on
  // memory use, not a product limit: `SetCards()` drops any cards past it from
  // the end of the list.
  static constexpr size_t kMaxProjectCards = 50;

  InMemoryProjectResumeStore();
  InMemoryProjectResumeStore(const InMemoryProjectResumeStore&) = delete;
  InMemoryProjectResumeStore& operator=(const InMemoryProjectResumeStore&) =
      delete;
  ~InMemoryProjectResumeStore() override;

  // ProjectResumeStore:
  void SetCards(std::vector<personal_context::proto::ProjectCard> cards,
                OperationCallback callback) override;
  void GetCards(GetCardsCallback callback) override;
  void Clear(OperationCallback callback) override;

 private:
  struct Snapshot {
    std::vector<personal_context::proto::ProjectCard> cards;
    // When `cards` was stored. Wall-clock time rather than `base::TimeTicks`
    // so that the TTL keeps counting while the device is suspended.
    base::Time stored_at;
  };

  bool IsExpired() const;

  // The cached snapshot, or `std::nullopt` if none has been stored.
  std::optional<Snapshot> snapshot_;

  const base::TimeDelta ttl_;
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_PROJECT_RESUME_IN_MEMORY_PROJECT_RESUME_STORE_H_
