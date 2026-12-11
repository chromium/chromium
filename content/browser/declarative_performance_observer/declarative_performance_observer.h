// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DECLARATIVE_PERFORMANCE_OBSERVER_DECLARATIVE_PERFORMANCE_OBSERVER_H_
#define CONTENT_BROWSER_DECLARATIVE_PERFORMANCE_OBSERVER_DECLARATIVE_PERFORMANCE_OBSERVER_H_

#include <optional>
#include <string>
#include <utility>

#include "base/containers/enum_set.h"
#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/time/time.h"
#include "base/values.h"
#include "content/common/content_export.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/visibility.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/base/network_anonymization_key.h"
#include "services/network/public/mojom/declarative_performance_observer.mojom.h"
#include "third_party/blink/public/mojom/timing/declarative_performance_observer.mojom.h"
#include "third_party/blink/public/mojom/timing/performance_navigation_timing.mojom-forward.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

class DeclarativePerformanceObserverStore;
class NavigationHandle;
class StoragePartition;

// Observes and buffers performance timeline entries (navigation timing,
// visibility state changes, and performance marks) for a single committed
// document.
//
// Created per-document when a navigation commits with a valid
// Performance-Observer policy. Buffers entries in memory up to a session quota
// (or session end) and queues reporting beacons via the NetworkContext. Relies
// on DeclarativePerformanceObserverCoordinator to forward tab-scoped
// WebContentsObserver lifecycle updates (visibility flips, BFCache
// transitions).
class CONTENT_EXPORT DeclarativePerformanceObserver
    : public DocumentUserData<DeclarativePerformanceObserver>,
      public blink::mojom::DeclarativePerformanceObserverHost {
 public:
  ~DeclarativePerformanceObserver() override;

  DeclarativePerformanceObserver(const DeclarativePerformanceObserver&) =
      delete;
  DeclarativePerformanceObserver& operator=(
      const DeclarativePerformanceObserver&) = delete;

  // Called by DeclarativePerformanceObserverCoordinator:
  void OnVisibilityChanged(Visibility visibility);
  void OnFrameDeleted();
  void OnEnterBFCache();
  void OnDidFinishNavigation(NavigationHandle* navigation_handle);
  void OnPrerenderActivation(NavigationHandle* navigation_handle);

  // blink::mojom::DeclarativePerformanceObserverHost:
  void DidObservePerformanceEntries(
      std::vector<blink::mojom::DeclarativePerformanceEntryPtr> entries)
      override;

  // Serializes `data` into the Reporting API JSON dictionary shape matching
  // `PerformanceNavigationTiming.toJSON()`.
  //
  // Preconditions: `data.entry`, `data.resource`, and nested vector elements
  // must be non-null; `NotRestoredReasonsData` nesting depth must not exceed
  // `blink::mojom::kMaxNotRestoredReasonsDepth` (violating these hits `CHECK`);
  // non-`ServerTimingInfo` doubles must be finite, enums valid, and strings
  // valid UTF-8. Callers accepting untrusted renderer payloads must enforce the
  // trust-boundary contract in `performance_navigation_timing.mojom` (including
  // `mojo::ReportBadMessage()` and deriving `entry->name` from trusted browser
  // state) before calling. Normalizes non-finite `ServerTimingInfo.duration` to
  // JSON `null`, sanitizes `initiator_url` and `NotRestoredReasonsData.url`,
  // and emits `entry->name` verbatim. Two feature-gating exceptions apply vs.
  // per-context `toJSON()`: `notRestoredReasons` is always emitted (`null` when
  // absent), and `workerMatchedRouterSource`/`workerFinalRouterSource` follow
  // the process-wide `base::Feature` flag.
  static base::DictValue SerializeNavigationTimingData(
      const blink::mojom::PerformanceNavigationTimingData& data);

  // Records a pre-header navigation failure entry for `handle`'s origin into
  // `partition`'s persistent store when that origin has opted in to early
  // failure capture. No-ops when `handle` or `partition` is null or when the
  // origin has no opt-in policy.
  static void RecordEarlyNavigationFailure(NavigationHandle* handle,
                                           StoragePartition* partition);

  // Queues and dispatches a single-session report using a transient reporting
  // source when a primary main-frame navigation with cryptographic non-opaque
  // commit `origin` is aborted after receiving response headers and before
  // committing a document.
  static void FlushAbortedPostHeaderNavigation(
      NavigationHandle* handle,
      const url::Origin& origin,
      StoragePartition* partition,
      const std::optional<base::flat_map<std::string, std::string>>&
          reporting_endpoints);

  static void Bind(
      RenderFrameHost* rfh,
      mojo::PendingReceiver<blink::mojom::DeclarativePerformanceObserverHost>
          receiver);

  void SetStoragePartitionForTesting(  // IN-TEST
      StoragePartition* storage_partition);

  void SetMaxBufferedEntriesForTesting(size_t max_entries) {
    max_buffered_entries_for_testing_ = max_entries;
  }

  const base::DictValue* GetNavigationEntryForTesting() const {
    return navigation_slot_.entry();
  }

  void SetRendererNavigationSnapshotCallbackForTesting(
      base::RepeatingClosure callback) {
    renderer_navigation_snapshot_callback_for_testing_ = std::move(callback);
  }

 private:
  friend class DocumentUserData<DeclarativePerformanceObserver>;

  // Owns the session's single serialized `navigation` entry, enforces a
  // caller-supplied byte budget on updates, and rejects renderer writes once
  // sealed (e.g., on BackForwardCache restore).
  class NavigationSlot {
   public:
    enum class Source {
      kNone,
      kBrowserFallback,
      kRendererSnapshot,
    };

    NavigationSlot();
    NavigationSlot(const NavigationSlot&) = delete;
    NavigationSlot& operator=(const NavigationSlot&) = delete;
    ~NavigationSlot();

    bool has_entry() const { return entry_.has_value(); }
    bool is_sealed() const { return sealed_; }
    size_t bytes() const { return bytes_; }
    const base::DictValue* entry() const { return entry_ ? &*entry_ : nullptr; }

    // Stores `entry` when `entry.EstimateMemoryUsage() <= remaining_bytes` and
    // records `source`, returning false solely on byte-budget overflow. Browser
    // writes clear the slot on overflow (preserving `seal` for BFCache
    // restores); renderer writes preserve any existing entry on overflow and
    // require `!is_sealed()` and `!seal`.
    bool TrySet(base::DictValue entry,
                size_t remaining_bytes,
                Source source,
                bool seal = false);
    void SealEmpty();
    void SetActivationStartIfBrowserFallback(double activation_start_ms);
    std::optional<base::DictValue> Take();

   private:
    std::optional<base::DictValue> entry_;
    size_t bytes_ = 0;
    Source source_ = Source::kNone;
    bool sealed_ = false;
  };

  DeclarativePerformanceObserver(RenderFrameHost* rfh,
                                 NavigationHandle* navigation_handle);

  void BindReceiver(
      mojo::PendingReceiver<blink::mojom::DeclarativePerformanceObserverHost>
          receiver);

  StoragePartition* GetStoragePartition() const;
  // Queues `body` as a `performance-observer` report for `url` under
  // `reporting_source_` and immediately triggers `SendReportsForSource()` so
  // each report is dispatched without waiting for the periodic Reporting API
  // delivery timer or being batched with subsequent lifecycle flushes.
  void QueueAndSendReport(const GURL& url, base::DictValue body);
  bool TryStoreNavigationEntry(
      const blink::mojom::PerformanceNavigationTimingData& entry,
      NavigationSlot::Source source,
      bool seal = false);
  void AddEntryToBuffer(base::DictValue entry);
  void FlushMetrics();
  void AppendSessionEndEntry();
  void EndSessionAndFlush();

  // The persistent store backing this document's partition, or null if the
  // partition has none.
  DeclarativePerformanceObserverStore* GetEarlyFailureStore() const;

  // Hands the stored early failure reports for this document's origin over to
  // `OnEarlyFailureReportsTaken`, deleting them from the store.
  void TakeEarlyFailureReports();

  void OnEarlyFailureReportsTaken(base::ListValue reports);

  std::string reporting_endpoint_;
  base::EnumSet<network::mojom::PerformanceEntryType> enabled_types_;
  std::optional<base::flat_set<std::string>> include_user_timing_;

  static constexpr size_t kMaxDocumentBufferBytes = 640 * 1024;

  // Enforce a maximum entry count to prevent OOM. While the 640KB memory limit
  // would normally be sufficient, memory tracking only accounts for dynamic
  // heap allocations. We need to prevent memory exhaustion from the overhead
  // of the objects themselves when spammed with empty or tiny entries.
  // A typical entry takes ~256 bytes (meaning the 640KB limit accommodates
  // around 2,500 entries). We set the entry count limit to 10,000 to ensure
  // legitimate websites hit the memory limit first, while capping the maximum
  // object overhead to under 2MB.
  static constexpr size_t kMaxBufferedEntries = 10000;

  size_t current_buffer_bytes_ = 0;
  size_t max_buffered_entries_for_testing_ = 0;
  size_t peak_buffer_bytes_ = 0;
  NavigationSlot navigation_slot_;
  base::ListValue buffered_entries_;
  bool buffer_limit_exceeded_ = false;
  bool started_in_foreground_ = false;
  bool is_session_ended_ = false;
  base::TimeTicks navigation_start_;
  GURL committed_url_;
  net::NetworkAnonymizationKey network_anonymization_key_;
  base::UnguessableToken reporting_source_;
  std::optional<raw_ptr<StoragePartition>> storage_partition_for_testing_;
  base::RepeatingClosure renderer_navigation_snapshot_callback_for_testing_;

  mojo::Receiver<blink::mojom::DeclarativePerformanceObserverHost> receiver_{
      this};

  base::WeakPtrFactory<DeclarativePerformanceObserver> weak_factory_{this};

  DOCUMENT_USER_DATA_KEY_DECL();
};

}  // namespace content

#endif  // CONTENT_BROWSER_DECLARATIVE_PERFORMANCE_OBSERVER_DECLARATIVE_PERFORMANCE_OBSERVER_H_
