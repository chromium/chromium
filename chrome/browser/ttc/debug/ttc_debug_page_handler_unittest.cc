// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/debug/ttc_debug_page_handler.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/test/task_environment.h"
#include "chrome/browser/ttc/debug/ttc_debug.mojom.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ttc {
namespace {

// Records what the handler sends to the page.
class FakePage : public ttc_debug::mojom::Page {
 public:
  mojo::PendingRemote<ttc_debug::mojom::Page> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  // Delivers the messages sent so far.
  void Flush() { receiver_.FlushForTesting(); }

  // ttc_debug::mojom::Page:
  void OnState(ttc_debug::mojom::StatePtr state) override {
    states.push_back(std::move(state));
  }

  std::vector<ttc_debug::mojom::StatePtr> states;

 private:
  mojo::Receiver<ttc_debug::mojom::Page> receiver_{this};
};

class TtcDebugPageHandlerTest : public testing::Test {
 protected:
  TtcDebugPageHandlerTest() {
    service_.SetTickClockForTesting(task_environment_.GetMockTickClock());
  }

  ~TtcDebugPageHandlerTest() override {
    handler_.reset();
    service_.Shutdown();
  }

  void CreateHandler() {
    handler_ = std::make_unique<TtcDebugPageHandler>(
        service_, page_.BindNewPipeAndPassRemote(),
        handler_remote_.BindNewPipeAndPassReceiver());
  }

  // Requests the state over the PageHandler pipe and returns what the handler
  // sends back to the page.
  ttc_debug::mojom::StatePtr RequestState() {
    page_.states.clear();
    handler_remote_->RequestState();
    handler_remote_.FlushForTesting();
    page_.Flush();
    EXPECT_EQ(page_.states.size(), 1u);
    return page_.states.empty() ? nullptr : std::move(page_.states.back());
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  TtcDebugToolsService service_;
  FakePage page_;
  mojo::Remote<ttc_debug::mojom::PageHandler> handler_remote_;
  std::unique_ptr<TtcDebugPageHandler> handler_;
};

TEST_F(TtcDebugPageHandlerTest, RequestStateWithoutSession) {
  CreateHandler();
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_FALSE(state->snapshot->has_session);
}

TEST_F(TtcDebugPageHandlerTest, RequestStateWithSession) {
  CreateHandler();
  service_.BeginSession(/*journal=*/nullptr);
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_TRUE(state->snapshot->has_session);
}

TEST_F(TtcDebugPageHandlerTest, RequestStateAfterShutdown) {
  CreateHandler();
  service_.BeginSession(/*journal=*/nullptr);
  service_.Shutdown();
  ttc_debug::mojom::StatePtr state = RequestState();
  ASSERT_TRUE(state);
  ASSERT_TRUE(state->snapshot);
  EXPECT_FALSE(state->snapshot->has_session);
}

}  // namespace
}  // namespace ttc
