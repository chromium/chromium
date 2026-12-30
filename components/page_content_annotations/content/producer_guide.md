# Page Content Pipeline (`Producer<T>`) Guide

The page content pipeline connects browser-process stages that extract and
transform per-page artifacts (such as `PageContentExtractionService` ->
`PageEmbeddingsService` -> `PageCategoryClassifierBridgeImpl`) using four
primitives:

*   **`Producer<T>`** and **`SubscriberRegistry<T>`** (`producer.h`):
    Demand-driven push subscriptions that only activate upstream work while
    downstream subscribers exist.
*   **`LogicalPageHandle`** (`logical_page_handle.h`): Read-only lifecycle
    handle representing a single logical page load of a primary `content::Page`.
*   **`ScopedStageExecutionTracker`** (`scoped_stage_execution_tracker.h`):
    Move-only RAII telemetry tracker emitting per-stage `.Status`, `.Latency`,
    and cumulative `.TotalLatency` histograms.

See the respective headers for full class contracts, and
[pces_guide.md](pces_guide.md) for `PageContentExtractionService` caching and
legacy observer/on-demand APIs.

## Choosing a stage pattern

Default to the simplest pattern that fits your stage:

| Stage characteristics | Pattern | Reference |
| :--- | :--- | :--- |
| Fast CPU transform (no I/O, no model) | **Synchronous** inside `OnUpstreamArtifact()` | — |
| Async work without a cancellable job handle or cache (**default for async**) | **Stateless pass-through** on a `base::SequencedTaskRunner` | `PageCategoryClassifierBridgeImpl` |
| Owns cancellable job handles, per-page cache, or deferred scheduling | **Stateful per-page map** with `RegisterInvalidatedCallback()` | `PageEmbeddingsService` |

Avoid adding a per-page map or `RegisterInvalidatedCallback()` unless the stage
owns per-page resources that must be aborted or torn down synchronously on
invalidation. `ScopedStageExecutionTracker` observes `LogicalPageHandle`
invalidation automatically, so telemetry never requires per-page state.

## Typical async stage (stateless pass-through)

```cpp
class MyStageService : public KeyedService, public Producer<MyArtifact> {
 public:
  MyStageService(Producer<UpstreamArtifact>& upstream,
                 scoped_refptr<base::SequencedTaskRunner> background_runner)
      : upstream_(upstream),
        background_runner_(std::move(background_runner)) {}

  base::CallbackListSubscription Subscribe(
      std::string_view stage_name,
      ConsumerCallback<MyArtifact> callback) override {
    return subscriber_registry_.Subscribe(stage_name, std::move(callback));
  }

 private:
  void OnSubscribersChanged() override {
    if (!subscriber_registry_.HasSubscribers()) {
      upstream_subscription_.reset();
      return;
    }

    if (!upstream_subscription_) {
      upstream_subscription_ = upstream_->Subscribe(
          "MyStage",
          base::BindRepeating(&MyStageService::OnUpstreamArtifact,
                              base::Unretained(this)));
    }
  }

  void OnUpstreamArtifact(LogicalPageHandle& logical_page,
                          ScopedStageExecutionTracker tracker,
                          const UpstreamArtifact& upstream_artifact) {
    if (!HasRequiredInputs(upstream_artifact)) {
      tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSkipped);
      return;
    }

    background_runner_->PostTaskAndReplyWithResult(
        FROM_HERE,
        base::BindOnce(&ComputeArtifactOnBackgroundThread,
                       ExtractBackgroundInput(upstream_artifact)),
        base::BindOnce(&MyStageService::OnArtifactComputed,
                       weak_ptr_factory_.GetWeakPtr(),
                       logical_page.GetWeakPtr(), std::move(tracker)));
  }

  void OnArtifactComputed(base::WeakPtr<LogicalPageHandle> logical_page,
                          ScopedStageExecutionTracker tracker,
                          std::optional<MyArtifact> artifact) {
    if (!logical_page || !subscriber_registry_.HasSubscribers()) {
      // `tracker` already recorded `kPageNavigatedOrClosed` if `logical_page`
      // invalidated, or records `kCancelled` on destruction if demand dropped
      // to zero.
      return;
    }
    if (!artifact) {
      tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kFailed);
      return;
    }
    tracker.SetExecutionStatus(ScopedStageExecutionTracker::Status::kSucceeded);
    subscriber_registry_.Notify(*logical_page, tracker, *artifact);
  }

  const raw_ref<Producer<UpstreamArtifact>> upstream_;
  const scoped_refptr<base::SequencedTaskRunner> background_runner_;
  SubscriberRegistry<MyArtifact> subscriber_registry_{*this};
  std::optional<base::CallbackListSubscription> upstream_subscription_;
  base::WeakPtrFactory<MyStageService> weak_ptr_factory_{this};
};
```

## Key integration rules

*   **Record `kSucceeded` before `Notify()`.** Calling
    `tracker.SetExecutionStatus(Status::kSucceeded)` immediately before
    `subscriber_registry_.Notify()` satisfies the downstream tracker
    precondition and excludes downstream stage work from this stage's
    `.Latency`.
*   **Do not pass `kPageNavigatedOrClosed` manually.** Invalidations are
    observed automatically; on async reply, return early without calling
    `SetExecutionStatus()` if `logical_page` is null (or if demand has dropped
    to zero, so destruction records `kCancelled`).
*   **Snapshot page metadata synchronously.** If you need `GURL` or
    `ukm::SourceId` from `logical_page.page()` across an async hop, capture
    them in `OnUpstreamArtifact()`.
*   **Register `stage_name` in UMA XML.** Add every stage name to
    `<variants name="PageContentMediatorStageName">` in
    `tools/metrics/histograms/metadata/optimization/histograms.xml`.
