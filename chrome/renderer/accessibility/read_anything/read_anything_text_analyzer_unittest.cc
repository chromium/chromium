// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/accessibility/read_anything/read_anything_text_analyzer.h"

#include <string>
#include <utility>
#include <vector>

#include "base/files/file.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/sequence_bound.h"
#include "chrome/renderer/accessibility/phrase_segmentation/dependency_parser_model.h"
#include "chrome/renderer/accessibility/read_anything/read_anything_test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/accessibility_features.h"

class ReadAnythingTextAnalyzerTest : public testing::Test {
 public:
  ReadAnythingTextAnalyzerTest()
      : feature_list_(features::kReadAnythingReadAloudPhraseHighlighting) {}

 protected:
  ReadAnythingTextAnalyzerTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_list_(enabled_features, disabled_features) {}

  // Calls Initialize(), waits for the model request, and replies with
  // `model_file`.
  void InitializeAndReplyWithModelFile(base::File model_file) {
    base::test::TestFuture<
        ReadAnythingTextAnalyzer::DependencyParserModelCallback>
        request;
    EXPECT_CALL(request_dependency_parser_model_callback_, Run)
        .WillOnce([&request](
                      ReadAnythingTextAnalyzer::DependencyParserModelCallback
                          callback) { request.SetValue(std::move(callback)); });

    analyzer_.Initialize();
    request.Take().Run(std::move(model_file));
    FlushPendingWork();
  }

  // Waits for pending ThreadPool work and any main-thread replies it posted.
  void FlushPendingWork() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  bool IsDependencyParserModelAvailable() {
    base::test::TestFuture<bool> future;
    dependency_parser_model_.AsyncCall(&DependencyParserModel::IsAvailable)
        .Then(future.GetCallback());
    return future.Get();
  }

  // Declared before `task_environment_` so the feature list is set before
  // ThreadPool threads start and torn down after they stop.
  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_;
  testing::StrictMock<base::MockCallback<
      ReadAnythingTextAnalyzer::RequestDependencyParserModelCallback>>
      request_dependency_parser_model_callback_;
  base::SequenceBound<DependencyParserModel> dependency_parser_model_{
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()})};
  ReadAnythingTextAnalyzer analyzer_{
      request_dependency_parser_model_callback_.Get(),
      &dependency_parser_model_};
};

class ReadAnythingTextAnalyzerFeatureDisabledTest
    : public ReadAnythingTextAnalyzerTest {
 public:
  ReadAnythingTextAnalyzerFeatureDisabledTest()
      : ReadAnythingTextAnalyzerTest(
            /*enabled_features=*/{},
            /*disabled_features=*/{
                features::kReadAnythingReadAloudPhraseHighlighting}) {}
};

TEST_F(ReadAnythingTextAnalyzerTest, Initialize_ValidModelFile_ModelAvailable) {
  InitializeAndReplyWithModelFile(test::GetValidModelFile());

  EXPECT_TRUE(IsDependencyParserModelAvailable());
}

TEST_F(ReadAnythingTextAnalyzerTest,
       Initialize_InvalidModelFile_ModelUnavailable) {
  InitializeAndReplyWithModelFile(test::GetInvalidModelFile());

  EXPECT_FALSE(IsDependencyParserModelAvailable());
}

TEST_F(ReadAnythingTextAnalyzerTest,
       Initialize_EmptyModelFile_ModelUnavailable) {
  InitializeAndReplyWithModelFile(base::File());

  EXPECT_FALSE(IsDependencyParserModelAvailable());
}

TEST_F(ReadAnythingTextAnalyzerTest,
       Initialize_ModelAlreadyAvailable_DoesNotRequestModel) {
  InitializeAndReplyWithModelFile(test::GetValidModelFile());
  ASSERT_TRUE(IsDependencyParserModelAvailable());

  EXPECT_CALL(request_dependency_parser_model_callback_, Run).Times(0);

  analyzer_.Initialize();
  FlushPendingWork();
}

TEST_F(ReadAnythingTextAnalyzerFeatureDisabledTest,
       Initialize_FeatureDisabled_DoesNothing) {
  EXPECT_CALL(request_dependency_parser_model_callback_, Run).Times(0);

  analyzer_.Initialize();
  FlushPendingWork();
}

TEST_F(ReadAnythingTextAnalyzerFeatureDisabledTest,
       Initialize_NullCallbackWhenFeatureDisabled_DoesNothing) {
  ReadAnythingTextAnalyzer analyzer(base::NullCallback());

  analyzer.Initialize();
  FlushPendingWork();
}

TEST_F(ReadAnythingTextAnalyzerTest,
       RequestPhraseBoundaries_ModelUnavailable_ReturnsEmptyLists) {
  base::test::TestFuture<std::vector<std::vector<int>>> future;

  analyzer_.RequestPhraseBoundaries({u"Hello world.", u"Goodbye world."},
                                    future.GetCallback());

  EXPECT_THAT(future.Get(),
              testing::ElementsAre(testing::IsEmpty(), testing::IsEmpty()));
}

TEST_F(ReadAnythingTextAnalyzerTest,
       RequestPhraseBoundaries_ValidModelFile_ReturnsBoundaries) {
  InitializeAndReplyWithModelFile(test::GetValidModelFile());
  base::test::TestFuture<std::vector<std::vector<int>>> future;

  analyzer_.RequestPhraseBoundaries({u"Hello"}, future.GetCallback());

  EXPECT_THAT(future.Get(), testing::ElementsAre(testing::ElementsAre(0)));
}

TEST_F(ReadAnythingTextAnalyzerTest,
       RequestPhraseBoundaries_EmptySentences_DoesNotRunCallback) {
  base::test::TestFuture<std::vector<std::vector<int>>> future;

  analyzer_.RequestPhraseBoundaries({}, future.GetCallback());
  FlushPendingWork();

  EXPECT_FALSE(future.IsReady());
}

TEST_F(ReadAnythingTextAnalyzerFeatureDisabledTest,
       RequestPhraseBoundaries_FeatureDisabled_DoesNotRunCallback) {
  base::test::TestFuture<std::vector<std::vector<int>>> future;

  analyzer_.RequestPhraseBoundaries({u"Hello"}, future.GetCallback());
  FlushPendingWork();

  EXPECT_FALSE(future.IsReady());
}
