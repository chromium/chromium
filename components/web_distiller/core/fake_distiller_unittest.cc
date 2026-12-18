// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/web_distiller/core/fake_distiller.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/test/task_environment.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/proto/distilled_article.pb.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace web_distiller::test {
namespace {

TEST(FakeDistillerTest,
     DestroyedBeforePostedCallbackRunsDoesNotInvokeCallback) {
  base::test::SingleThreadTaskEnvironment task_environment;

  auto distiller = std::make_unique<FakeDistiller>(/*execute_callback=*/true);
  bool callback_invoked = false;
  distiller->DistillPage(
      GURL("https://example.com/article"),
      /*distiller_page=*/nullptr,
      base::BindOnce(
          [](bool* invoked, std::unique_ptr<DistilledArticleProto> proto,
             DistillationParseResult result) { *invoked = true; },
          &callback_invoked));

  // Destroy the FakeDistiller while the posted callback task is still pending.
  distiller.reset();

  // Draining the task queue must not dereference the destroyed FakeDistiller
  // or invoke the article callback.
  task_environment.RunUntilIdle();
  EXPECT_FALSE(callback_invoked);
}

}  // namespace
}  // namespace web_distiller::test
