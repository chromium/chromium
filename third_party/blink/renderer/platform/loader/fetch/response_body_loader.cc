// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/response_body_loader.h"

#include <algorithm>
#include <utility>

#include "base/auto_reset.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/metrics/histogram_macros.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "services/network/public/cpp/loading_params.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/mojom/navigation/renderer_eviction_reason.mojom-blink.h"
#include "third_party/blink/renderer/platform/back_forward_cache_buffer_limit_tracker.h"
#include "third_party/blink/renderer/platform/back_forward_cache_utils.h"
#include "third_party/blink/renderer/platform/loader/fetch/back_forward_cache_loader_helper.h"
#include "third_party/blink/renderer/platform/loader/fetch/fetch_context.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_loader.h"
#include "third_party/blink/renderer/platform/loader/fetch/url_loader/navigation_body_loader.h"
#include "third_party/blink/renderer/platform/scheduler/public/thread_scheduler.h"
#include "third_party/blink/renderer/platform/wtf/deque.h"
#include "third_party/blink/renderer/platform/wtf/shared_buffer.h"
#include "third_party/blink/renderer/platform/wtf/text/string_builder.h"

namespace blink {

BASE_FEATURE(kPreventReentrantResponseBodyLoaderStateChange,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSynchronousPipeReadyFetchLookahead,
             base::FEATURE_DISABLED_BY_DEFAULT);

class ResponseBodyLoader::DelegatingBytesConsumer final
    : public BytesConsumer,
      public BytesConsumer::Client {
 public:
  DelegatingBytesConsumer(
      BytesConsumer& bytes_consumer,
      ResponseBodyLoader& loader,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner)
      : bytes_consumer_(bytes_consumer),
        loader_(loader),
        task_runner_(std::move(task_runner)) {}

  Result BeginRead(base::span<const char>& buffer) override {
    CHECK(!in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    // `ReportSynchronously()` holds `bytes_consumer_`'s two-phase read open
    // while it calls `loader_`. A read or drain nested in that call would use
    // `bytes_consumer_` in the middle of that read.
    CHECK(!in_synchronous_report_);
    buffer = {};
    switch (GetPublicState()) {
      case PublicState::kReadableOrWaiting:
        break;
      case PublicState::kClosed:
        if (bytes_consumer_client_ &&
            base::FeatureList::IsEnabled(
                kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
          ClearClient();
        }
        HandleResult(Result::kDone);
        return Result::kDone;
      case PublicState::kErrored:
        if (bytes_consumer_client_ &&
            base::FeatureList::IsEnabled(
                kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
          ClearClient();
        }
        HandleResult(Result::kError);
        return Result::kError;
    }
    // When the loader is suspended for non back/forward cache reason, return
    // with kShouldWait.
    if (IsSuspendedButNotForBackForwardCache()) {
      return Result::kShouldWait;
    }
    auto result = bytes_consumer_->BeginRead(buffer);
    if (result == Result::kOk && ShouldReportSynchronously(buffer)) {
      result = ReportSynchronously(buffer);
      if (result != Result::kOk) {
        buffer = {};
      }
    }
    if (result == Result::kOk) {
      buffer = buffer.first(std::min(buffer.size(), lookahead_bytes_));
      if (buffer.empty()) {
        result = bytes_consumer_->EndRead(0);
        buffer = {};
        if (result == Result::kOk) {
          result = Result::kShouldWait;
          if (in_on_state_change_) {
            waiting_for_lookahead_bytes_ = true;
          } else {
            task_runner_->PostTask(
                FROM_HERE,
                base::BindOnce(&DelegatingBytesConsumer::OnStateChange,
                               WrapPersistent(this)));
          }
        }
      }
    }
    if (result == Result::kOk) {
      in_two_phase_read_ = true;
    } else if ((result == Result::kDone || result == Result::kError) &&
               bytes_consumer_client_ &&
               base::FeatureList::IsEnabled(
                   kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
      ClearClient();
    }
    HandleResult(result);
    return result;
  }
  Result EndRead(size_t read_size) override {
    CHECK(!in_synchronous_report_);  // See `BeginRead()`.
    CHECK(in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    DCHECK_LE(read_size, lookahead_bytes_);
    lookahead_bytes_ -= read_size;
    // Keep `in_two_phase_read_` active across `bytes_consumer_->EndRead()` so
    // synchronous state-change callbacks do not re-enter `OnStateChange()`.
    auto result = bytes_consumer_->EndRead(read_size);
    in_two_phase_read_ = false;
    switch (GetPublicState()) {
      case PublicState::kReadableOrWaiting:
        break;
      case PublicState::kClosed:
        has_pending_on_state_change_ = false;
        if (bytes_consumer_client_ &&
            base::FeatureList::IsEnabled(
                kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
          ClearClient();
        }
        HandleResult(Result::kDone);
        return Result::kDone;
      case PublicState::kErrored:
        has_pending_on_state_change_ = false;
        if (bytes_consumer_client_ &&
            base::FeatureList::IsEnabled(
                kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
          ClearClient();
        }
        HandleResult(Result::kError);
        return Result::kError;
    }
    if ((result == Result::kDone || result == Result::kError) &&
        bytes_consumer_client_ &&
        base::FeatureList::IsEnabled(
            kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
      ClearClient();
    }
    HandleResult(result);
    if (result == Result::kDone || result == Result::kError) {
      has_pending_on_state_change_ = false;
    } else if (!in_on_state_change_ && state_ == State::kLoading &&
               !loader_->IsAbortedOrFinished() &&
               std::exchange(has_pending_on_state_change_, false)) {
      task_runner_->PostTask(
          FROM_HERE, base::BindOnce(&DelegatingBytesConsumer::OnStateChange,
                                    WrapPersistent(this)));
    }
    return result;
  }
  scoped_refptr<BlobDataHandle> DrainAsBlobDataHandle(
      BlobSizePolicy policy) override {
    CHECK(!in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    CHECK(!in_synchronous_report_);  // See `BeginRead()`.
    if (loader_->IsAborted()) {
      return nullptr;
    }
    auto handle = bytes_consumer_->DrainAsBlobDataHandle(policy);
    if (handle) {
      HandleResult(Result::kDone);
    }
    return handle;
  }
  scoped_refptr<EncodedFormData> DrainAsFormData() override {
    CHECK(!in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    CHECK(!in_synchronous_report_);  // See `BeginRead()`.
    if (loader_->IsAborted()) {
      return nullptr;
    }
    auto form_data = bytes_consumer_->DrainAsFormData();
    if (form_data) {
      HandleResult(Result::kDone);
    }
    return form_data;
  }
  mojo::ScopedDataPipeConsumerHandle DrainAsDataPipe(
      DrainedDataPipeClient** client) override {
    CHECK(!in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    CHECK(!in_synchronous_report_);  // See `BeginRead()`.
    if (client) {
      *client = nullptr;
    }
    if (loader_->IsAborted()) {
      return {};
    }
    auto handle = bytes_consumer_->DrainAsDataPipe(nullptr);
    if (handle) {
      if (client) {
        *client = loader_.Get();
      }
      if (bytes_consumer_->GetPublicState() == PublicState::kClosed) {
        HandleResult(Result::kDone);
      }
    }
    return handle;
  }
  void SetClient(BytesConsumer::Client* client) override {
    DCHECK(!bytes_consumer_client_);
    DCHECK(client);
    if (GetPublicState() != PublicState::kReadableOrWaiting) {
      return;
    }
    bytes_consumer_client_ = client;
  }
  void ClearClient() override { bytes_consumer_client_ = nullptr; }
  void Cancel() override {
    CHECK(!in_two_phase_read_ ||
          !base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead));
    if (GetPublicState() != PublicState::kReadableOrWaiting) {
      return;
    }

    state_ = State::kCancelled;
    has_pending_on_state_change_ = false;

    if (in_on_state_change_) {
      has_pending_state_change_signal_ = true;
      return;
    }
    if (in_synchronous_report_) {
      // `bytes_consumer_` cannot be cancelled in its two-phase read, and a
      // task posted here could run in a nested run loop before that read
      // ends. `ReportSynchronously()` posts `CancelSync()` after ending the
      // read.
      return;
    }
    PostCancelSync();
  }
  PublicState GetPublicState() const override {
    // Once our public state is Closed or Errored, it must remain so.
    if (state_ == State::kDone || state_ == State::kCancelled) {
      return PublicState::kClosed;
    }
    if (state_ == State::kErrored) {
      return PublicState::kErrored;
    }
    return bytes_consumer_->GetPublicState();
  }
  Error GetError() const override {
    if (bytes_consumer_->GetPublicState() == PublicState::kErrored) {
      return bytes_consumer_->GetError();
    }
    DCHECK(loader_->IsAborted());
    return Error{"Response body loading was aborted"};
  }
  String DebugName() const override {
    StringBuilder builder;
    builder.Append("DelegatingBytesConsumer(");
    builder.Append(bytes_consumer_->DebugName());
    builder.Append(")");
    return builder.ReleaseString();
  }

  void Abort() {
    if (state_ != State::kLoading) {
      return;
    }
    state_ = (bytes_consumer_->GetPublicState() == PublicState::kClosed)
                 ? State::kDone
                 : State::kErrored;
    has_pending_on_state_change_ = false;
    if (in_synchronous_report_) {
      // The reader is inside `BeginRead()`, which returns the terminal state.
      // Notifying the client below would re-enter the reader from its own
      // call.
      ClearClient();
      return;
    }
    if (in_two_phase_read_ &&
        base::FeatureList::IsEnabled(
            kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
      // Defer surfacing the terminal state until EndRead() completes.
      ClearClient();
      return;
    }
    if (bytes_consumer_client_) {
      BytesConsumer::Client* client = bytes_consumer_client_;
      if (base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
        ClearClient();
      }
      client->OnStateChange();
    }
  }

  void OnStateChange() override {
    if ((loader_->IsAbortedOrFinished() || state_ != State::kLoading) &&
        (base::FeatureList::IsEnabled(
             kDeferBytesConsumerStateChangeInTwoPhaseRead) ||
         base::FeatureList::IsEnabled(
             kPreventReentrantResponseBodyLoaderStateChange))) {
      return;
    }
    if (in_synchronous_report_) {
      // Reading now would begin a second two-phase read on `bytes_consumer_`.
      // Defer the notification so `EndRead()` handles it if `BeginRead()`
      // succeeds, or `ReportSynchronously()` discards it if `BeginRead()` ends
      // the read without handing it to the reader.
      has_pending_on_state_change_ = true;
      return;
    }
    if (in_on_state_change_ &&
        base::FeatureList::IsEnabled(
            kPreventReentrantResponseBodyLoaderStateChange)) {
      reentered_on_state_change_ = true;
      return;
    }
    if (in_two_phase_read_ &&
        base::FeatureList::IsEnabled(
            kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
      has_pending_on_state_change_ = true;
      return;
    }
    DCHECK(!in_on_state_change_);
    DCHECK(!has_pending_state_change_signal_);
    DCHECK(!waiting_for_lookahead_bytes_);
    DCHECK(!reentered_on_state_change_);
    base::AutoReset<bool> auto_reset_for_in_on_state_change(
        &in_on_state_change_, true);
    base::AutoReset<bool> auto_reset_for_has_pending_state_change_signal(
        &has_pending_state_change_signal_, false);
    base::AutoReset<bool> auto_reset_for_waiting_for_lookahead_bytes(
        &waiting_for_lookahead_bytes_, false);
    base::AutoReset<bool> auto_reset_for_reentered_on_state_change(
        &reentered_on_state_change_, false);

    // Do not proceed to read the data if loader is aborted, suspended for non
    // back/forward cache reason, or the state is cancelled.
    if (loader_->IsAbortedOrFinished() ||
        IsSuspendedButNotForBackForwardCache() || state_ == State::kCancelled) {
      return;
    }

    // Proceed to read the data, even if in back/forward cache.
    while (state_ == State::kLoading) {
      reentered_on_state_change_ = false;
      // Peek available bytes from |bytes_consumer_| and report them to
      // |loader_|.
      base::span<const char> buffer;
      // Possible state change caused by BeginRead will be realized by the
      // following logic, so we don't need to worry about it here.
      auto result = bytes_consumer_->BeginRead(buffer);
      if (result == Result::kOk) {
        if (lookahead_bytes_ < buffer.size()) {
          loader_->DidReceiveData(buffer.subspan(lookahead_bytes_));
          lookahead_bytes_ = buffer.size();
        }
        if (lookahead_bytes_ > 0) {
          synchronous_report_budget_bytes_ =
              network::kMaxNumConsumedBytesInTask;
        }
        // Possible state change caused by EndRead will be realized by the
        // following logic, so we don't need to worry about it here.
        result = bytes_consumer_->EndRead(0);
      }
      waiting_for_lookahead_bytes_ = false;
      if ((result == Result::kOk || result == Result::kShouldWait) &&
          lookahead_bytes_ == 0) {
        // We have no information to notify the client.
        break;
      }
      // Record the terminal state before notifying the client, which may
      // Cancel() on seeing it.
      HandleResult(result);
      if (bytes_consumer_client_) {
        BytesConsumer::Client* client = bytes_consumer_client_;
        if (state_ != State::kLoading &&
            base::FeatureList::IsEnabled(
                kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
          ClearClient();
        }
        client->OnStateChange();
      }
      if (!waiting_for_lookahead_bytes_) {
        break;
      }
    }

    if (!reentered_on_state_change_) {
      switch (GetPublicState()) {
        case PublicState::kReadableOrWaiting:
          break;
        case PublicState::kClosed:
          HandleResult(Result::kDone);
          break;
        case PublicState::kErrored:
          HandleResult(Result::kError);
          break;
      }
    }

    if (has_pending_state_change_signal_) {
      switch (state_) {
        case State::kLoading:
          NOTREACHED();
        case State::kDone:
          loader_->DidFinishLoadingBody();
          break;
        case State::kErrored:
          loader_->DidFailLoadingBody();
          break;
        case State::kCancelled:
          CancelSync();
          break;
      }
    }

    const bool should_repost =
        std::exchange(has_pending_on_state_change_, false) ||
        reentered_on_state_change_;
    if (should_repost && state_ == State::kLoading &&
        !loader_->IsAbortedOrFinished()) {
      if (in_two_phase_read_ &&
          base::FeatureList::IsEnabled(
              kDeferBytesConsumerStateChangeInTwoPhaseRead)) {
        has_pending_on_state_change_ = true;
      } else if (!IsSuspendedButNotForBackForwardCache()) {
        task_runner_->PostTask(
            FROM_HERE, base::BindOnce(&DelegatingBytesConsumer::OnStateChange,
                                      WrapPersistent(this)));
      }
    }
  }

  void Trace(Visitor* visitor) const override {
    visitor->Trace(bytes_consumer_);
    visitor->Trace(loader_);
    visitor->Trace(bytes_consumer_client_);
    BytesConsumer::Trace(visitor);
  }

 private:
  enum class State {
    kLoading,
    kDone,
    kErrored,
    kCancelled,
  };

  void CancelSync() {
    bytes_consumer_->Cancel();
    loader_->DidCancelLoadingBody();
  }

  void PostCancelSync() {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(&DelegatingBytesConsumer::CancelSync,
                                          WrapWeakPersistent(this)));
  }

  bool ShouldReportSynchronously(base::span<const char> buffer) const {
    if (lookahead_bytes_ != 0 || buffer.empty() ||
        synchronous_report_budget_bytes_ == 0) {
      return false;
    }
    // `OnStateChange()` reports the bytes in the same task once `BeginRead()`
    // returns `kShouldWait`, and handles any nested `Cancel()`.
    if (in_on_state_change_) {
      return false;
    }
    // While suspended for the back/forward cache, reported bytes count against
    // the cache's buffer limit and can evict the page; leave that to the posted
    // `OnStateChange()` task.
    if (loader_->IsSuspended()) {
      return false;
    }
    return base::FeatureList::IsEnabled(kSynchronousPipeReadyFetchLookahead) &&
           !ThreadScheduler::Current()->ShouldYieldForHighPriorityWork();
  }

  // Reports to `loader_` the head of `buffer`, which `bytes_consumer_` handed
  // out for a two-phase read and of which nothing is reported yet. Returns
  // what `BeginRead()` returns to the reader. The two-phase read on
  // `bytes_consumer_` stays open only when that is `kOk`.
  Result ReportSynchronously(base::span<const char> buffer) {
    // The accounting below and `Cancel()` rely on what
    // `ShouldReportSynchronously()` checked.
    CHECK_EQ(lookahead_bytes_, 0u);
    CHECK(!in_on_state_change_);
    const size_t size =
        std::min(buffer.size(), synchronous_report_budget_bytes_);
    base::AutoReset<bool> auto_reset_for_in_synchronous_report(
        &in_synchronous_report_, true);
    loader_->DidReceiveData(buffer.first(size));
    lookahead_bytes_ = size;
    synchronous_report_budget_bytes_ -= size;
    if (state_ == State::kLoading && !IsSuspendedButNotForBackForwardCache()) {
      return Result::kOk;
    }
    // End the read while `in_synchronous_report_` stays true so synchronous
    // callbacks from `EndRead(0)` cannot re-enter `OnStateChange()`, then clear
    // `has_pending_on_state_change_` because no reader `EndRead()` will follow.
    const Result result = bytes_consumer_->EndRead(0);
    has_pending_on_state_change_ = false;
    if (state_ == State::kLoading) {
      // `Resume()` will post `OnStateChange()` for the already-reported bytes;
      // surface any terminal result from `EndRead(0)` directly.
      return result == Result::kOk ? Result::kShouldWait : result;
    }
    if (state_ == State::kCancelled) {
      PostCancelSync();
    }
    return GetPublicState() == PublicState::kClosed ? Result::kDone
                                                    : Result::kError;
  }

  void HandleResult(Result result) {
    if (state_ != State::kLoading) {
      return;
    }

    if (result == Result::kDone) {
      state_ = State::kDone;
      if (in_on_state_change_) {
        has_pending_state_change_signal_ = true;
      } else {
        task_runner_->PostTask(
            FROM_HERE, base::BindOnce(&ResponseBodyLoader::DidFinishLoadingBody,
                                      WrapWeakPersistent(loader_.Get())));
      }
    }

    if (result == Result::kError) {
      state_ = State::kErrored;
      if (in_on_state_change_) {
        has_pending_state_change_signal_ = true;
      } else {
        task_runner_->PostTask(
            FROM_HERE, base::BindOnce(&ResponseBodyLoader::DidFailLoadingBody,
                                      WrapWeakPersistent(loader_.Get())));
      }
    }
  }

  bool IsSuspendedButNotForBackForwardCache() {
    return loader_->IsSuspended() && !loader_->IsSuspendedForBackForwardCache();
  }

  const Member<BytesConsumer> bytes_consumer_;
  const Member<ResponseBodyLoader> loader_;
  Member<BytesConsumer::Client> bytes_consumer_client_;
  const scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  // The size of body which has been reported to |loader_|.
  size_t lookahead_bytes_ = 0;
  // The number of bytes `BeginRead()` may still synchronously report to
  // `loader_` instead of making the reader wait for `OnStateChange()`. Only
  // `OnStateChange()` sets it, when reported bytes are ready for the reader, so
  // that
  // - the first bytes of a body are reported by `OnStateChange()`, which runs
  //   behind the tasks that were queued before it, and
  // - a reader that keeps reading while bytes keep arriving returns to the
  //   task queue after at most `network::kMaxNumConsumedBytesInTask` bytes.
  size_t synchronous_report_budget_bytes_ = 0;
  State state_ = State::kLoading;
  bool in_two_phase_read_ = false;
  bool in_on_state_change_ = false;
  // Set when OnStateChange is invoked while a two-phase read is active so it
  // can be re-posted asynchronously after EndRead() completes.
  bool has_pending_on_state_change_ = false;
  // Set when |state_| changes in OnStateChange.
  bool has_pending_state_change_signal_ = false;
  // Set when BeginRead returns kShouldWait due to |lookahead_bytes_| in
  // OnStateChange.
  bool waiting_for_lookahead_bytes_ = false;
  // Set when OnStateChange is invoked re-entrantly while already executing.
  bool reentered_on_state_change_ = false;
  // True while `ReportSynchronously()` holds `bytes_consumer_`'s two-phase read
  // open (notifying `loader_`, whose client can re-enter `this`, `loader_`, or
  // a nested run loop, and ending that read on early exit).
  bool in_synchronous_report_ = false;
};

class ResponseBodyLoader::Buffer final
    : public GarbageCollected<ResponseBodyLoader::Buffer> {
 public:
  explicit Buffer(ResponseBodyLoader* owner) : owner_(owner) {}

  bool IsEmpty() const { return buffered_data_.empty(); }

  void Clear() {
    buffered_data_.clear();
    offset_in_current_chunk_ = 0;
  }

  // Add |buffer| to |buffered_data_|.
  void AddChunk(base::span<const char> buffer) {
    if (buffer.empty()) {
      return;
    }
    TRACE_EVENT2("loading", "ResponseBodyLoader::Buffer::AddChunk",
                 "total_bytes_read", static_cast<int>(total_bytes_read_),
                 "added_bytes", static_cast<int>(buffer.size()));
    Vector<char> new_chunk;
    new_chunk.append_range(buffer);
    buffered_data_.emplace_back(std::move(new_chunk));
  }

  // Dispatches the frontmost chunk in |buffered_data_|. Returns the size of
  // the data that got dispatched.
  size_t DispatchChunk(size_t max_chunk_size) {
    CHECK(!buffered_data_.empty());
    CHECK_GT(max_chunk_size, 0u);
    // Detach or copy the bytes to dispatch before notifying the owner.
    const Vector<char>& front_chunk = buffered_data_.front();
    CHECK_LT(offset_in_current_chunk_, front_chunk.size());
    const size_t remaining_size = front_chunk.size() - offset_in_current_chunk_;
    // Send as much of the chunk as possible without exceeding |max_chunk_size|.
    const size_t sent_size = std::min(remaining_size, max_chunk_size);
    if (sent_size == remaining_size) {
      // We will finish sending the chunk at the front of the queue; pop it so
      // that we'll send the next chunk next time.
      const size_t offset = std::exchange(offset_in_current_chunk_, 0);
      Vector<char> current_chunk = buffered_data_.TakeFirst();
      owner_->DidReceiveData(
          base::span(current_chunk).subspan(offset, sent_size));
      return sent_size;
    }

    Vector<char> partial_chunk;
    partial_chunk.append_range(
        base::span(front_chunk).subspan(offset_in_current_chunk_, sent_size));
    offset_in_current_chunk_ += sent_size;
    owner_->DidReceiveData(base::span(partial_chunk));
    return sent_size;
  }

  void Trace(Visitor* visitor) const { visitor->Trace(owner_); }

 private:
  const Member<ResponseBodyLoader> owner_;
  // We save the response body read when suspended as a queue of chunks so that
  // we can free memory as soon as we finish sending a chunk completely.
  Deque<Vector<char>> buffered_data_;
  size_t offset_in_current_chunk_ = 0;
  size_t total_bytes_read_ = 0;
};

ResponseBodyLoader::ResponseBodyLoader(
    BytesConsumer& bytes_consumer,
    ResponseBodyLoaderClient& client,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    BackForwardCacheLoaderHelper* back_forward_cache_loader_helper)
    : task_runner_(std::move(task_runner)),
      bytes_consumer_(bytes_consumer),
      client_(client),
      back_forward_cache_loader_helper_(back_forward_cache_loader_helper) {
  bytes_consumer_->SetClient(this);
  body_buffer_ = MakeGarbageCollected<Buffer>(this);
}

mojo::ScopedDataPipeConsumerHandle ResponseBodyLoader::DrainAsDataPipe(
    ResponseBodyLoaderClient** client) {
  DCHECK(!started_);
  DCHECK(!drained_as_datapipe_);
  DCHECK(!drained_as_bytes_consumer_);
  DCHECK(!aborted_);

  *client = nullptr;
  DCHECK(bytes_consumer_);
  auto data_pipe = bytes_consumer_->DrainAsDataPipe(nullptr);
  if (!data_pipe) {
    return data_pipe;
  }

  drained_as_datapipe_ = true;
  bytes_consumer_ = nullptr;
  *client = this;
  return data_pipe;
}

BytesConsumer& ResponseBodyLoader::DrainAsBytesConsumer() {
  DCHECK(!started_);
  DCHECK(!drained_as_datapipe_);
  DCHECK(!drained_as_bytes_consumer_);
  DCHECK(!aborted_);
  DCHECK(bytes_consumer_);
  DCHECK(!delegating_bytes_consumer_);

  delegating_bytes_consumer_ = MakeGarbageCollected<DelegatingBytesConsumer>(
      *bytes_consumer_, *this, task_runner_);
  bytes_consumer_->ClearClient();
  bytes_consumer_->SetClient(delegating_bytes_consumer_);
  bytes_consumer_ = nullptr;
  drained_as_bytes_consumer_ = true;
  return *delegating_bytes_consumer_;
}

bool ResponseBodyLoader::IsAbortedOrFinished() const {
  return aborted_ ||
         (finished_ && base::FeatureList::IsEnabled(
                           kPreventReentrantResponseBodyLoaderStateChange));
}

void ResponseBodyLoader::DidReceiveData(base::span<const char> data) {
  if (IsAbortedOrFinished()) {
    return;
  }

  if (IsSuspendedForBackForwardCache()) {
    // Track the data size for both total per-process bytes and per-request
    // bytes.
    DidBufferLoadWhileInBackForwardCache(data.size());
    if (!BackForwardCacheBufferLimitTracker::Get()
             .IsUnderPerProcessBufferLimit()) {
      EvictFromBackForwardCache(
          mojom::blink::RendererEvictionReason::kNetworkExceedsBufferLimit);
    }
  }

  client_->DidReceiveData(data);
}

void ResponseBodyLoader::DidReceiveDecodedData(
    const String& data,
    std::unique_ptr<SecureStringDigest> digest) {
  if (IsAbortedOrFinished()) {
    return;
  }

  client_->DidReceiveDecodedData(data, std::move(digest));
}

void ResponseBodyLoader::DidFinishLoadingBody() {
  if (IsAbortedOrFinished()) {
    return;
  }

  TRACE_EVENT0("blink", "ResponseBodyLoader::DidFinishLoadingBody");

  if (IsSuspended()) {
    finish_signal_is_pending_ = true;
    return;
  }

  finish_signal_is_pending_ = false;
  finished_ = true;
  client_->DidFinishLoadingBody();
}

void ResponseBodyLoader::DidFailLoadingBody() {
  if (IsAbortedOrFinished()) {
    return;
  }

  TRACE_EVENT0("blink", "ResponseBodyLoader::DidFailLoadingBody");

  if (IsSuspended()) {
    fail_signal_is_pending_ = true;
    return;
  }

  fail_signal_is_pending_ = false;
  finished_ = true;
  client_->DidFailLoadingBody();
}

void ResponseBodyLoader::DidCancelLoadingBody() {
  if (IsAbortedOrFinished()) {
    return;
  }

  TRACE_EVENT0("blink", "ResponseBodyLoader::DidCancelLoadingBody");

  if (IsSuspended()) {
    cancel_signal_is_pending_ = true;
    return;
  }

  cancel_signal_is_pending_ = false;
  finished_ = true;
  client_->DidCancelLoadingBody();
}

void ResponseBodyLoader::EvictFromBackForwardCache(
    mojom::blink::RendererEvictionReason reason) {
  if (!back_forward_cache_loader_helper_)
    return;
  DCHECK(IsSuspendedForBackForwardCache());
  back_forward_cache_loader_helper_->EvictFromBackForwardCache(reason);
}

void ResponseBodyLoader::ResetBackForwardCacheBufferedBytes() {
  bfcache_buffered_bytes_.Reset();
}

void ResponseBodyLoader::DidBufferLoadWhileInBackForwardCache(
    size_t num_bytes) {
  if (!IsSuspendedForBackForwardCache()) {
    return;
  }
  bfcache_buffered_bytes_.Add(num_bytes);
}

void ResponseBodyLoader::Start() {
  DCHECK(!started_);
  DCHECK(!drained_as_datapipe_);
  DCHECK(!drained_as_bytes_consumer_);

  started_ = true;
  OnStateChange();
}

void ResponseBodyLoader::WillCreateBlobFromDrainedDataPipe() {
  // Called synchronously from a drain, which is refused once aborted.
  CHECK(!aborted_);
  client_->WillCreateBlobFromDrainedDataPipe();
}

void ResponseBodyLoader::DidCreateBlobFromDrainedDataPipe(
    const scoped_refptr<BlobDataHandle>& blob) {
  if (aborted_) {
    return;
  }
  client_->DidCreateBlobFromDrainedDataPipe(blob);
}

void ResponseBodyLoader::Abort() {
  if (aborted_)
    return;

  aborted_ = true;
  bfcache_buffered_bytes_.Reset();

  if (body_buffer_) {
    body_buffer_->Clear();
  }

  if (bytes_consumer_ && !in_two_phase_read_) {
    bytes_consumer_->Cancel();
  }

  if (delegating_bytes_consumer_) {
    delegating_bytes_consumer_->Abort();
  }
}

void ResponseBodyLoader::Suspend(LoaderFreezeMode mode) {
  if (aborted_)
    return;

  bool was_suspended = (suspended_state_ == LoaderFreezeMode::kStrict);

  suspended_state_ = mode;
  if (mode != LoaderFreezeMode::kBufferIncoming) {
    bfcache_buffered_bytes_.Reset();
  }
  if (IsSuspendedForBackForwardCache()) {
    DCHECK(IsInflightNetworkRequestBackForwardCacheSupportEnabled());
    // If we're already suspended (but not for back-forward cache), we might've
    // ignored some OnStateChange calls.
    if (was_suspended && !IsAbortedOrFinished()) {
      task_runner_->PostTask(FROM_HERE,
                             base::BindOnce(&ResponseBodyLoader::OnStateChange,
                                            WrapPersistent(this)));
    }
  }
}

void ResponseBodyLoader::EvictFromBackForwardCacheIfDrainedAsBytesConsumer() {
  if (drained_as_bytes_consumer_) {
    if (!base::FeatureList::IsEnabled(
            features::kAllowDatapipeDrainedAsBytesConsumerInBFCache)) {
      EvictFromBackForwardCache(
          mojom::blink::RendererEvictionReason::
              kNetworkRequestDatapipeDrainedAsBytesConsumer);
    }
  }
}

void ResponseBodyLoader::Resume() {
  if (aborted_)
    return;

  DCHECK(IsSuspended());
  suspended_state_ = LoaderFreezeMode::kNone;
  bfcache_buffered_bytes_.Reset();

  if (IsAbortedOrFinished()) {
    return;
  }

  if (finish_signal_is_pending_) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ResponseBodyLoader::DidFinishLoadingBody,
                                  WrapPersistent(this)));
  } else if (fail_signal_is_pending_) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ResponseBodyLoader::DidFailLoadingBody,
                                  WrapPersistent(this)));
  } else if (cancel_signal_is_pending_) {
    task_runner_->PostTask(
        FROM_HERE, base::BindOnce(&ResponseBodyLoader::DidCancelLoadingBody,
                                  WrapPersistent(this)));
  } else if (delegating_bytes_consumer_) {
    // While suspended, the drained consumer may have swallowed a readable
    // notification without reading (and thus without re-arming the underlying
    // consumer's watcher). Re-notify it so it reads the buffered data.
    // https://crbug.com/571671613
    task_runner_->PostTask(
        FROM_HERE,
        base::BindOnce(&DelegatingBytesConsumer::OnStateChange,
                       WrapPersistent(delegating_bytes_consumer_.Get())));
  } else {
    task_runner_->PostTask(FROM_HERE,
                           base::BindOnce(&ResponseBodyLoader::OnStateChange,
                                          WrapPersistent(this)));
  }
}

void ResponseBodyLoader::OnStateChange() {
  if (!started_)
    return;

  if ((in_on_state_change_ || finished_) &&
      base::FeatureList::IsEnabled(
          kPreventReentrantResponseBodyLoaderStateChange)) {
    return;
  }

  TRACE_EVENT0("blink", "ResponseBodyLoader::OnStateChange");
  base::AutoReset<bool> auto_reset_for_in_on_state_change(&in_on_state_change_,
                                                          true);

  size_t num_bytes_consumed = 0;
  while (!IsAbortedOrFinished() &&
         (!IsSuspended() || IsSuspendedForBackForwardCache())) {
    const size_t chunk_size = network::kMaxNumConsumedBytesInTask;
    if (chunk_size == num_bytes_consumed) {
      // We've already consumed many bytes in this task. Defer the remaining
      // to the next task.
      task_runner_->PostTask(FROM_HERE,
                             base::BindOnce(&ResponseBodyLoader::OnStateChange,
                                            WrapPersistent(this)));
      return;
    }

    if (!IsSuspended() && body_buffer_ && !body_buffer_->IsEmpty()) {
      // We need to empty |body_buffer_| first before reading more from
      // |bytes_consumer_|.
      num_bytes_consumed +=
          body_buffer_->DispatchChunk(chunk_size - num_bytes_consumed);
      continue;
    }

    base::span<const char> buffer;
    auto result = bytes_consumer_->BeginRead(buffer);
    if (result == BytesConsumer::Result::kShouldWait)
      return;
    if (result == BytesConsumer::Result::kOk) {
      TRACE_EVENT1("blink", "ResponseBodyLoader::OnStateChange", "available",
                   buffer.size());

      base::AutoReset<bool> auto_reset_for_in_two_phase_read(
          &in_two_phase_read_, true);
      buffer = buffer.first(
          std::min(buffer.size(), chunk_size - num_bytes_consumed));
      if (IsSuspendedForBackForwardCache()) {
        // Save the read data into |body_buffer_| instead.
        DidBufferLoadWhileInBackForwardCache(buffer.size());
        body_buffer_->AddChunk(buffer);
        if (!BackForwardCacheBufferLimitTracker::Get()
                 .IsUnderPerProcessBufferLimit()) {
          // We've read too much data while suspended for back-forward cache.
          // Evict the page from the back-forward cache.
          result = bytes_consumer_->EndRead(buffer.size());
          EvictFromBackForwardCache(
              mojom::blink::RendererEvictionReason::kNetworkExceedsBufferLimit);
          return;
        }
      } else {
        DCHECK(!IsSuspended());
        DidReceiveData(buffer);
      }
      result = bytes_consumer_->EndRead(buffer.size());
      num_bytes_consumed += buffer.size();

      if (aborted_) {
        // As we cannot call Cancel in two-phase read, we need to call it here.
        bytes_consumer_->Cancel();
      }
    }
    DCHECK_NE(result, BytesConsumer::Result::kShouldWait);
    if (IsSuspendedForBackForwardCache() &&
        result != BytesConsumer::Result::kOk) {
      // Don't dispatch finish/failure messages when suspended. We'll dispatch
      // them later when we call OnStateChange again after resuming.
      return;
    }
    if (result == BytesConsumer::Result::kDone) {
      DidFinishLoadingBody();
      return;
    }
    if (result != BytesConsumer::Result::kOk) {
      DidFailLoadingBody();
      Abort();
      return;
    }
  }
}

void ResponseBodyLoader::Trace(Visitor* visitor) const {
  visitor->Trace(bytes_consumer_);
  visitor->Trace(delegating_bytes_consumer_);
  visitor->Trace(client_);
  visitor->Trace(body_buffer_);
  visitor->Trace(back_forward_cache_loader_helper_);
  ResponseBodyLoaderDrainableInterface::Trace(visitor);
  ResponseBodyLoaderClient::Trace(visitor);
  BytesConsumer::Client::Trace(visitor);
}

}  // namespace blink
