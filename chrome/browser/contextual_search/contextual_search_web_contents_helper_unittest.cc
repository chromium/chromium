// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"

#include <memory>
#include <optional>

#include "base/uuid.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/contextual_search/input_state_model.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "content/public/browser/web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/searchbox_config.pb.h"
#include "url/gurl.h"

namespace {

class ContextualSearchWebContentsHelperTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    ContextualSearchWebContentsHelper::CreateForWebContents(web_contents());
  }

  ContextualSearchWebContentsHelper* helper() {
    return ContextualSearchWebContentsHelper::FromWebContents(web_contents());
  }
};

TEST_F(ContextualSearchWebContentsHelperTest,
       TakeInputStateModelForTask_LazyInitialization) {
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  contextual_search::MockContextualSearchSessionHandle mock_session_handle;
  omnibox::SearchboxConfig config;
  auto model = std::make_unique<contextual_search::InputStateModel>(
      mock_session_handle, config, GURL(), /*is_off_the_record=*/false,
      /*is_signed_in=*/false, /*browser_identity_matches_aim_identity=*/false);
  contextual_search::InputStateModel* model_ptr = model.get();

  helper()->SetTaskSession(std::nullopt, nullptr, std::move(model));

  auto taken_model = helper()->TakeInputStateModelForTask(task_id);

  EXPECT_EQ(taken_model.get(), model_ptr);
  EXPECT_EQ(helper()->GetSessionForTask(task_id), nullptr);
}

TEST_F(ContextualSearchWebContentsHelperTest,
       TakeInputStateModelForTask_MatchingTaskId) {
  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  contextual_search::MockContextualSearchSessionHandle mock_session_handle;
  omnibox::SearchboxConfig config;
  auto model = std::make_unique<contextual_search::InputStateModel>(
      mock_session_handle, config, GURL(), /*is_off_the_record=*/false,
      /*is_signed_in=*/false, /*browser_identity_matches_aim_identity=*/false);
  contextual_search::InputStateModel* model_ptr = model.get();

  helper()->SetTaskSession(task_id, nullptr, std::move(model));

  auto taken_model = helper()->TakeInputStateModelForTask(task_id);

  EXPECT_EQ(taken_model.get(), model_ptr);
}

TEST_F(ContextualSearchWebContentsHelperTest,
       TakeInputStateModelForTask_MismatchedTaskId) {
  base::Uuid task_id_a = base::Uuid::GenerateRandomV4();
  base::Uuid task_id_b = base::Uuid::GenerateRandomV4();
  contextual_search::MockContextualSearchSessionHandle mock_session_handle;
  omnibox::SearchboxConfig config;
  auto model = std::make_unique<contextual_search::InputStateModel>(
      mock_session_handle, config, GURL(), /*is_off_the_record=*/false,
      /*is_signed_in=*/false, /*browser_identity_matches_aim_identity=*/false);

  helper()->SetTaskSession(task_id_a, nullptr, std::move(model));

  auto taken_model = helper()->TakeInputStateModelForTask(task_id_b);

  EXPECT_EQ(taken_model.get(), nullptr);
}

}  // namespace
