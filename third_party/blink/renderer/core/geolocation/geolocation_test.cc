// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/geolocation/geolocation.h"

#include <utility>

#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "services/device/public/mojom/geolocation.mojom-blink.h"
#include "services/device/public/mojom/geoposition.mojom-blink.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/geolocation/geolocation_service.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-blink.h"
#include "third_party/blink/public/platform/browser_interface_broker_proxy.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/frame/navigator.h"
#include "third_party/blink/renderer/core/geolocation/geolocation_coordinates.h"
#include "third_party/blink/renderer/core/geolocation/geolocation_position_error.h"
#include "third_party/blink/renderer/core/geolocation/geoposition.h"
#include "third_party/blink/renderer/core/testing/page_test_base.h"
#include "third_party/blink/renderer/platform/heap/process_heap.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/wtf/functional.h"
#include "third_party/blink/renderer/platform/wtf/vector.h"

namespace blink {

namespace {

using PositionResult = base::expected<Geoposition*, GeolocationPositionError*>;

device::mojom::blink::GeopositionResultPtr MakeValidPositionResult(
    double latitude = 37.422) {
  auto position = device::mojom::blink::Geoposition::New();
  position->latitude = latitude;
  position->longitude = -122.084;
  position->accuracy = 10.0;
  position->timestamp = base::Time::Now();
  return device::mojom::blink::GeopositionResult::NewPosition(
      std::move(position));
}

class FakeGeolocation final : public device::mojom::blink::Geolocation {
 public:
  void Bind(mojo::PendingReceiver<device::mojom::blink::Geolocation> receiver) {
    receiver_.reset();
    pending_callback_.Reset();
    receiver_.Bind(std::move(receiver));
  }

  void SetAutoReplyLatitudes(Vector<double> latitudes) {
    auto_reply_latitudes_ = std::move(latitudes);
    next_auto_reply_index_ = 0;
  }

  // device::mojom::blink::Geolocation:
  void SetHighAccuracyHint(bool) override {}

  void QueryNextPosition(QueryNextPositionCallback callback) override {
    if (next_auto_reply_index_ < auto_reply_latitudes_.size()) {
      std::move(callback).Run(MakeValidPositionResult(
          auto_reply_latitudes_[next_auto_reply_index_++]));
      return;
    }
    EXPECT_FALSE(pending_callback_);
    pending_callback_ = std::move(callback);
  }

 private:
  mojo::Receiver<device::mojom::blink::Geolocation> receiver_{this};
  QueryNextPositionCallback pending_callback_;
  Vector<double> auto_reply_latitudes_;
  wtf_size_t next_auto_reply_index_ = 0;
};

class FakeGeolocationService final : public mojom::blink::GeolocationService {
 public:
  enum class Mode {
    kDeny,
    kGrant,
  };

  void BindHandle(mojo::ScopedMessagePipeHandle handle) {
    receivers_.Add(this,
                   mojo::PendingReceiver<mojom::blink::GeolocationService>(
                       std::move(handle)));
  }

  void SetMode(Mode mode) { mode_ = mode; }
  FakeGeolocation& GetGeolocation() { return geolocation_; }

  // mojom::blink::GeolocationService:
  void CreateGeolocation(
      mojo::PendingReceiver<device::mojom::blink::Geolocation> receiver,
      bool user_gesture,
      mojom::blink::GeolocationAccuracy accuracy,
      CreateGeolocationCallback callback) override {
    if (mode_ == Mode::kDeny) {
      // Mirrors GeolocationServiceImpl::CreateGeolocationWithPermissionResult
      // when denied: invoke callback with DENIED and drop `receiver`, queuing
      // both OnGeolocationPermissionStatusUpdated(DENIED) and a connection
      // error on the renderer's kMiscPlatformAPI task runner.
      std::move(callback).Run(mojom::blink::PermissionStatus::DENIED);
      return;
    }
    geolocation_.Bind(std::move(receiver));
    std::move(callback).Run(mojom::blink::PermissionStatus::GRANTED);
  }

 private:
  Mode mode_ = Mode::kDeny;
  FakeGeolocation geolocation_;
  mojo::ReceiverSet<mojom::blink::GeolocationService> receivers_;
};

}  // namespace

class GeolocationTest : public PageTestBase {
 protected:
  // PageTestBase:
  void SetUp() override {
    // Enable `HeapVectorPromptlyFree` so reallocation UAFs fail
    // deterministically in tests.
    was_promptly_free_enabled_ = ProcessHeap::IsHeapVectorPromptlyFreeEnabled();
    ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(/*enabled=*/true);

    PageTestBase::SetUp();
    NavigateTo(KURL("https://example.com/"));
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::GeolocationService::Name_,
        blink::BindRepeating(&FakeGeolocationService::BindHandle,
                             blink::Unretained(&service_)));
  }

  void TearDown() override {
    GetFrame().GetBrowserInterfaceBroker().SetBinderForTesting(
        mojom::blink::GeolocationService::Name_, {});
    PageTestBase::TearDown();
    ProcessHeap::SetHeapVectorPromptlyFreeEnabledForTesting(
        was_promptly_free_enabled_);
  }

  Geolocation* GetGeolocation() {
    return Geolocation::geolocation(*GetFrame().DomWindow()->navigator());
  }

  FakeGeolocationService& Service() { return service_; }

 private:
  bool was_promptly_free_enabled_ = false;
  FakeGeolocationService service_;
};

TEST_F(GeolocationTest, ReentrantHandleErrorWatchers) {
  Service().SetMode(FakeGeolocationService::Mode::kDeny);
  Geolocation* geolocation = GetGeolocation();

  constexpr int kInnerCount = 64;
  int outer_calls = 0;
  int inner_calls = 0;
  bool did_trigger_inner = false;
  base::RunLoop outer_loop;
  base::RunLoop inner_loop(base::RunLoop::Type::kNestableTasksAllowed);

  auto inner_watcher = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error()->code(),
              GeolocationPositionError::kPermissionDenied);
    if (++inner_calls == kInnerCount) {
      inner_loop.Quit();
    }
  });
  // Trigger the nested RunLoop from whichever outer watcher runs first so the
  // outer loop always reads a subsequent entry after inner reallocation.
  auto outer_watcher = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error()->code(),
              GeolocationPositionError::kPermissionDenied);
    if (!did_trigger_inner) {
      did_trigger_inner = true;
      // Register enough watchers to force backing reallocation if
      // HandleError() reused a member vector.
      for (int i = 0; i < kInnerCount; ++i) {
        geolocation->WatchPosition(inner_watcher);
      }
      // Pump the queued Mojo disconnect error re-entrantly.
      inner_loop.Run();
    }
    if (++outer_calls == 2) {
      outer_loop.Quit();
    }
  });

  geolocation->WatchPosition(outer_watcher);
  geolocation->WatchPosition(outer_watcher);
  outer_loop.Run();

  EXPECT_EQ(outer_calls, 2);
  EXPECT_EQ(inner_calls, kInnerCount);
  EXPECT_FALSE(geolocation->HasPendingActivity());
}

TEST_F(GeolocationTest, ReentrantHandleErrorOneShots) {
  Service().SetMode(FakeGeolocationService::Mode::kDeny);
  Geolocation* geolocation = GetGeolocation();

  constexpr int kInnerCount = 64;
  int outer_calls = 0;
  int inner_calls = 0;
  int extra_calls = 0;
  bool did_trigger_inner = false;
  bool did_register_extra = false;
  base::RunLoop outer_loop;
  base::RunLoop inner_loop(base::RunLoop::Type::kNestableTasksAllowed);
  base::RunLoop extra_loop;

  auto extra_one_shot = base::BindLambdaForTesting([&](PositionResult) {
    if (++extra_calls == kInnerCount) {
      extra_loop.Quit();
    }
  });
  auto inner_one_shot = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_FALSE(result.has_value());
    if (!did_register_extra) {
      did_register_extra = true;
      // Grow `one_shots_` while the outer dispatch is still iterating it to
      // trigger hash-table rehashing if HandleError() swapped member sets.
      for (int i = 0; i < kInnerCount; ++i) {
        geolocation->GetCurrentPosition(extra_one_shot);
      }
    }
    if (++inner_calls == kInnerCount) {
      inner_loop.Quit();
    }
  });
  auto outer_one_shot = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_FALSE(result.has_value());
    EXPECT_EQ(result.error()->code(),
              GeolocationPositionError::kPermissionDenied);
    if (!did_trigger_inner) {
      did_trigger_inner = true;
      for (int i = 0; i < kInnerCount; ++i) {
        geolocation->GetCurrentPosition(inner_one_shot);
      }
      inner_loop.Run();
    }
    if (++outer_calls == 2) {
      outer_loop.Quit();
    }
  });

  geolocation->GetCurrentPosition(outer_one_shot);
  geolocation->GetCurrentPosition(outer_one_shot);
  outer_loop.Run();
  if (extra_calls < kInnerCount) {
    extra_loop.Run();
  }

  EXPECT_EQ(outer_calls, 2);
  EXPECT_EQ(inner_calls, kInnerCount);
  EXPECT_EQ(extra_calls, kInnerCount);
  EXPECT_FALSE(geolocation->HasPendingActivity());
}

TEST_F(GeolocationTest, ReentrantMakeSuccessCallbacks) {
  constexpr double kOuterLatitude = 10.0;
  constexpr double kInnerLatitude = 20.0;
  Service().SetMode(FakeGeolocationService::Mode::kGrant);
  Service().GetGeolocation().SetAutoReplyLatitudes(
      {kOuterLatitude, kInnerLatitude});
  Geolocation* geolocation = GetGeolocation();

  constexpr int kInnerCount = 64;
  int outer_watcher_calls = 0;
  int inner_watcher_calls = 0;
  bool did_trigger_inner = false;
  bool is_in_inner_loop = false;
  Vector<int> watch_ids;
  base::RunLoop outer_loop;
  base::RunLoop inner_loop(base::RunLoop::Type::kNestableTasksAllowed);

  auto inner_watcher = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_TRUE(result.has_value());
    EXPECT_DOUBLE_EQ(result.value()->coords()->latitude(), kInnerLatitude);
    if (++inner_watcher_calls == kInnerCount) {
      for (int id : watch_ids) {
        geolocation->clearWatch(id);
      }
      inner_loop.Quit();
    }
  });
  auto outer_watcher = base::BindLambdaForTesting([&](PositionResult result) {
    ASSERT_TRUE(result.has_value());
    EXPECT_DOUBLE_EQ(result.value()->coords()->latitude(),
                     is_in_inner_loop ? kInnerLatitude : kOuterLatitude);
    if (++outer_watcher_calls == 4) {
      outer_loop.Quit();
    }
    if (did_trigger_inner) {
      return;
    }
    did_trigger_inner = true;
    // Registering a watcher invokes UpdateGeolocationState() while !updating_,
    // triggering QueryNextPosition() for the 2nd position and growing watcher
    // storage for the nested call.
    for (int i = 0; i < kInnerCount; ++i) {
      watch_ids.push_back(geolocation->WatchPosition(inner_watcher));
    }
    is_in_inner_loop = true;
    inner_loop.Run();
    is_in_inner_loop = false;
    EXPECT_TRUE(geolocation->HasPendingActivity());
  });

  watch_ids.push_back(geolocation->WatchPosition(outer_watcher));
  watch_ids.push_back(geolocation->WatchPosition(outer_watcher));
  outer_loop.Run();

  // Both outer watchers run once for Position 1 (outer) and once for Position 2
  // (inner).
  EXPECT_EQ(outer_watcher_calls, 4);
  EXPECT_EQ(inner_watcher_calls, kInnerCount);
  EXPECT_FALSE(geolocation->HasPendingActivity());
}

}  // namespace blink
