// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_PUBLIC_BROWSER_PREFETCH_HANDLE_H_
#define CONTENT_PUBLIC_BROWSER_PREFETCH_HANDLE_H_

#include <memory>
#include <optional>

#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/synchronization/atomic_flag.h"
#include "content/common/content_export.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"

namespace network {
struct URLLoaderCompletionStatus;
}  // namespace network

namespace content {

// Thread-safe state holding monotonic (`false` -> `true`) staleness,
// decoupling non-UI-thread reads from the UI-thread lifetimes of underlying
// objects. A helper class is used because `base::AtomicFlag` is not
// `base::RefCountedThreadSafe`.
//
// Threading and memory-ordering model (via `base::AtomicFlag`):
// - `SetStale()` must always be called from a single sequence (enforced by
//   `base::AtomicFlag`'s `SEQUENCE_CHECKER`) and writes with
//   `std::memory_order_release`.
// - `IsStale()` can be called on any thread and reads with
//   `std::memory_order_acquire`.
class CONTENT_EXPORT PrefetchStalenessAtomicState
    : public base::RefCountedThreadSafe<PrefetchStalenessAtomicState> {
 public:
  PrefetchStalenessAtomicState();

  PrefetchStalenessAtomicState(const PrefetchStalenessAtomicState&) = delete;
  PrefetchStalenessAtomicState& operator=(const PrefetchStalenessAtomicState&) =
      delete;

  // Called only by `PrefetchContainer::OnStale()`. Readers outside
  // `PrefetchContainer` hold
  // `scoped_refptr<const PrefetchStalenessAtomicState>`.
  void SetStale() { is_stale_.Set(); }
  bool IsStale() const { return is_stale_.IsSet(); }

 private:
  friend class base::RefCountedThreadSafe<PrefetchStalenessAtomicState>;
  ~PrefetchStalenessAtomicState();

  base::AtomicFlag is_stale_;
};

// The interface to control prefetch resources associated with this.
// If the handle is destructed, it will notify PrefetchService that the
// corresponding PrefetchContainer is no longer needed. PrefetchService will try
// to release relevant resources by its own decision with best-effort.
//
// Threading model:
// - All methods (except for move ctor/operator) must be called on the UI
//   thread.
// - Must be destroyed on the UI thread.
// - The callbacks of `Set*Callback()` are called on the UI thread.
class PrefetchHandle {
 public:
  PrefetchHandle() = default;
  virtual ~PrefetchHandle() = default;

  PrefetchHandle(const PrefetchHandle& other) = delete;
  PrefetchHandle& operator=(const PrefetchHandle& other) = delete;
  PrefetchHandle(PrefetchHandle&& other) = default;
  PrefetchHandle& operator=(PrefetchHandle&& other) = default;

  // The following callbacks are called asynchronously from their underlying
  // prefetch state transitions (with `kPrefetchAsyncPrefetchHandleCallback`
  // kill switch).

  // Sets a callback called when non-redirect header is successfully received.
  virtual void SetOnPrefetchHeadReceivedCallback(
      base::RepeatingCallback<void(const network::mojom::URLResponseHead&)>
          on_prefetch_head_received) = 0;
  // Sets a callback called when loading of prefetch failed.
  virtual void SetOnPrefetchCompletedOrFailedCallback(
      base::RepeatingCallback<
          void(const network::URLLoaderCompletionStatus& completion_status,
               const std::optional<int>& response_code)>
          on_prefetch_completed_or_failed) = 0;

  // Returns true if the underlying `PrefetchContainer` is alive.
  virtual bool IsAlive() const = 0;

  // Returns true if the prefetch is stale. Please see
  // `PrefetchContainer::GetStalenessAtomicState()` for more details.
  virtual bool IsPrefetchStale() const = 0;

 protected:
  friend class CrossThreadPrefetchHandle;

  // Returns the shared atomic staleness state for cross-thread access. May
  // return `nullptr` when this handle has no associated prefetch (e.g. when a
  // duplicate request was merged into an existing prefetch), representing an
  // always-stale handle.
  virtual scoped_refptr<const PrefetchStalenessAtomicState>
  GetStalenessAtomicState() const = 0;
};

// The cross-thread version of `PrefetchHandle` that can be owned by any thread.
// Due to the cross-thread nature, currently this is only for keep-alive, and
// other methods of `PrefetchHandle` are intentionally dropped as they can't be
// trivially called from non-UI thread.
//
// Threading model:
// - `CreateOnUIThread()` must be called on the UI thread.
// - Can be destroyed, moved, or have `IsPrefetchStale()` called on any thread.
class CONTENT_EXPORT CrossThreadPrefetchHandle final {
 public:
  static std::unique_ptr<CrossThreadPrefetchHandle> CreateOnUIThread(
      std::unique_ptr<content::PrefetchHandle> prefetch_handle);
  ~CrossThreadPrefetchHandle();

  CrossThreadPrefetchHandle(const CrossThreadPrefetchHandle& other) = delete;
  CrossThreadPrefetchHandle& operator=(const CrossThreadPrefetchHandle& other) =
      delete;
  CrossThreadPrefetchHandle(CrossThreadPrefetchHandle&& other);
  CrossThreadPrefetchHandle& operator=(CrossThreadPrefetchHandle&& other);

  // Returns true if the prefetch is stale. Please see
  // `PrefetchContainer::GetStalenessAtomicState()` for more details.
  bool IsPrefetchStale() const;

 private:
  explicit CrossThreadPrefetchHandle(
      std::unique_ptr<content::PrefetchHandle> prefetch_handle,
      scoped_refptr<const PrefetchStalenessAtomicState> is_stale);
  void Reset();

  // Must be destructed and dereferenced only on the UI thread.
  std::unique_ptr<content::PrefetchHandle> prefetch_handle_on_ui_thread_;

  // Null if the underlying `PrefetchHandle` had no associated prefetch (always
  // stale), or after move/`Reset()`.
  scoped_refptr<const PrefetchStalenessAtomicState> is_stale_;
};

}  // namespace content

#endif  // CONTENT_PUBLIC_BROWSER_PREFETCH_HANDLE_H_
