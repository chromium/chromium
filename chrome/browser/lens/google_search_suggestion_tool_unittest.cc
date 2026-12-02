// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lens/google_search_suggestion_tool.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "chrome/browser/selection/mojom/action.mojom.h"
#include "chrome/browser/selection/page_context.h"
#include "chrome/browser/selection/suggestion.h"
#include "chrome/browser/selection/suggestion_service.h"
#include "components/optimization_guide/proto/features/smart_selection_suggestions.pb.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/generic_pending_associated_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"

namespace lens {
namespace {

using ::testing::IsEmpty;
using ::testing::ReturnRef;

class GoogleSearchSuggestionToolTest : public testing::Test {
 public:
  GoogleSearchSuggestionToolTest() {
    ON_CALL(mock_tab_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(user_data_host_));
    service_.emplace(&mock_tab_, /*remote_model_executor=*/nullptr,
                     /*google_groups_manager=*/nullptr);
    tool_.emplace(mock_tab_, invoke_callback_.Get());
  }
  ~GoogleSearchSuggestionToolTest() override = default;

 protected:
  base::MockCallback<GoogleSearchSuggestionTool::InvokeCallback>&
  invoke_callback() {
    return invoke_callback_;
  }
  GoogleSearchSuggestionTool& tool() { return *tool_; }

 private:
  content::BrowserTaskEnvironment task_environment_;
  ui::UnownedUserDataHost user_data_host_;
  tabs::MockTabInterface mock_tab_;
  base::MockCallback<GoogleSearchSuggestionTool::InvokeCallback>
      invoke_callback_;
  std::optional<::selection::SuggestionService> service_;
  std::optional<GoogleSearchSuggestionTool> tool_;
};

TEST_F(GoogleSearchSuggestionToolTest, GetToolId) {
  EXPECT_EQ(tool().GetToolId(),
            optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH);
}

TEST_F(GoogleSearchSuggestionToolTest, IsAllowedForEndpoint) {
  EXPECT_TRUE(tool().IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId::kGoogleSearch));
  EXPECT_FALSE(tool().IsAllowedForEndpoint(
      ::selection::mojom::PromptEndpointId::kGemini));
}

TEST_F(GoogleSearchSuggestionToolTest, GetCapabilitiesDefaultEmpty) {
  EXPECT_THAT(tool().GetCapabilities(), IsEmpty());
}

TEST_F(GoogleSearchSuggestionToolTest, RegistersAndUnregistersWithService) {
  ui::UnownedUserDataHost other_host;
  tabs::MockTabInterface other_tab;
  ON_CALL(other_tab, GetUnownedUserDataHost())
      .WillByDefault(ReturnRef(other_host));
  ::selection::SuggestionService other_service{
      &other_tab, /*remote_model_executor=*/nullptr,
      /*google_groups_manager=*/nullptr};

  {
    const GoogleSearchSuggestionTool scoped_tool{other_tab, base::DoNothing()};
  }

  // Re-registering with the same ToolId succeeds because `scoped_tool`
  // unregistered itself on destruction.
  const GoogleSearchSuggestionTool second_tool{other_tab, base::DoNothing()};
}

TEST_F(GoogleSearchSuggestionToolTest,
       CreateSuggestionWithEmptyLabelReturnsNullptr) {
  const ::selection::PageContextWithSelection context;
  optimization_guide::proto::SmartSelectionSuggestion server_suggestion;
  server_suggestion.set_label("");

  EXPECT_EQ(tool().CreateSuggestion(context, server_suggestion), nullptr);
}

TEST_F(GoogleSearchSuggestionToolTest, CreateSuggestionWithValidLabel) {
  const ::selection::PageContextWithSelection context;
  optimization_guide::proto::SmartSelectionSuggestion server_suggestion;
  server_suggestion.set_label("Search this equation");

  std::unique_ptr<::selection::Suggestion> suggestion =
      tool().CreateSuggestion(context, server_suggestion);
  ASSERT_NE(suggestion, nullptr);
  EXPECT_EQ(suggestion->GetLabel(), u"Search this equation");
  EXPECT_EQ(suggestion->GetToolId(),
            optimization_guide::proto::SMART_SELECTION_TOOL_GOOGLE_SEARCH);
  ASSERT_TRUE(suggestion->GetAction()->is_handoff());
}

TEST_F(GoogleSearchSuggestionToolTest,
       ExecuteSuggestionInvokesGoogleSearchPromptEndpoint) {
  const ::selection::PageContextWithSelection context;
  optimization_guide::proto::SmartSelectionSuggestion server_suggestion;
  server_suggestion.set_label("Search this equation");

  std::unique_ptr<::selection::Suggestion> suggestion =
      tool().CreateSuggestion(context, server_suggestion);
  ASSERT_NE(suggestion, nullptr);

  EXPECT_CALL(invoke_callback(),
              Run("Search this equation",
                  ::selection::mojom::PromptEndpointId::kGoogleSearch))
      .Times(1);

  suggestion->Execute(mojo::GenericPendingAssociatedReceiver());
}

TEST_F(GoogleSearchSuggestionToolTest,
       ExecuteSuggestionSafeWhenCallbackDestroysSuggestion) {
  const ::selection::PageContextWithSelection context;
  optimization_guide::proto::SmartSelectionSuggestion server_suggestion;
  server_suggestion.set_label("What is this building?");

  std::unique_ptr<::selection::Suggestion> suggestion =
      tool().CreateSuggestion(context, server_suggestion);
  ASSERT_NE(suggestion, nullptr);

  std::string invoked_prompt;
  std::optional<::selection::mojom::PromptEndpointId> invoked_endpoint;
  EXPECT_CALL(invoke_callback(),
              Run("What is this building?",
                  ::selection::mojom::PromptEndpointId::kGoogleSearch))
      .WillOnce([&](std::string prompt,
                    ::selection::mojom::PromptEndpointId endpoint_id) {
        suggestion.reset();
        invoked_prompt = std::move(prompt);
        invoked_endpoint = endpoint_id;
      });

  suggestion->Execute(mojo::GenericPendingAssociatedReceiver());
  EXPECT_EQ(invoked_prompt, "What is this building?");
  EXPECT_EQ(invoked_endpoint,
            ::selection::mojom::PromptEndpointId::kGoogleSearch);
}

}  // namespace
}  // namespace lens
