// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/android/backend_model_impl_android.h"

#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/optimization_guide/proto/model_execution.pb.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/on_device_model/android/backend_session_impl_android.h"
#include "services/on_device_model/android/on_device_model_bridge_native_unittest_helper.h"
#include "services/on_device_model/public/cpp/test_support/test_response_holder.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

namespace on_device_model {
namespace {

using ::testing::ElementsAre;

constexpr optimization_guide::proto::ModelExecutionFeature kFeature =
    optimization_guide::proto::ModelExecutionFeature::
        MODEL_EXECUTION_FEATURE_SCAM_DETECTION;

mojom::InputPiecePtr MakeMojomInputPiece(ml::InputPiece piece) {
  return std::visit(
      absl::Overload{
          [](ml::Token token) { return mojom::InputPiece::NewToken(token); },
          [](std::string text) {
            return mojom::InputPiece::NewText(std::move(text));
          },
          [](auto&&) -> mojom::InputPiecePtr {
            NOTREACHED();
            return nullptr;
          },
      },
      std::move(piece));
}

mojom::InputPtr MakeMojomInput(std::vector<ml::InputPiece> input) {
  auto mojom_input = mojom::Input::New();
  mojom_input->pieces.reserve(input.size());
  for (auto& piece : input) {
    mojom_input->pieces.push_back(MakeMojomInputPiece(std::move(piece)));
  }
  return mojom_input;
}

class TestContextClient : public mojom::ContextClient {
 public:
  mojo::PendingRemote<mojom::ContextClient> BindRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  void Disconnect() { receiver_.reset(); }

  void OnComplete(uint32_t tokens_processed,
                  std::optional<base::TimeDelta> execution_duration) override {
    tokens_processed_ = tokens_processed;
  }

  uint32_t tokens_processed() const { return tokens_processed_; }

 private:
  uint32_t tokens_processed_ = std::numeric_limits<uint32_t>::max();
  mojo::Receiver<mojom::ContextClient> receiver_{this};
};

class BackendModelImplAndroidTest : public testing::Test {
 public:
  BackendModelImplAndroidTest() = default;
  ~BackendModelImplAndroidTest() override = default;

  void SetUp() override {
    model_ = std::make_unique<BackendModelImplAndroid>(kFeature);
  }

  mojom::SessionParamsPtr MakeSessionParams(int top_k, float temperature) {
    auto params = mojom::SessionParams::New();
    params->top_k = top_k;
    params->temperature = temperature;
    return params;
  }

  mojom::GenerateOptionsPtr MakeGenerateOptions(int max_output_tokens) {
    auto options = mojom::GenerateOptions::New();
    options->max_output_tokens = max_output_tokens;
    return options;
  }

  mojom::AppendOptionsPtr MakeInput(std::vector<ml::InputPiece> input) {
    auto options = mojom::AppendOptions::New();
    options->input = MakeMojomInput(std::move(input));
    return options;
  }

 protected:
  base::test::TaskEnvironment task_environment_;
  base::HistogramTester histogram_tester_;
  OnDeviceModelBridgeNativeUnitTestHelper java_helper_;
  std::unique_ptr<BackendModel> model_;
};

TEST_F(BackendModelImplAndroidTest, GenerateWithDefaultFactory) {
  java_helper_.SetDefaultAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_TRUE(response_holder.responses().empty());
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult",
      BackendSessionImplAndroid::GenerateResult::kApiNotAvailable, 1);
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult.ScamDetection",
      BackendSessionImplAndroid::GenerateResult::kApiNotAvailable, 1);
}

TEST_F(BackendModelImplAndroidTest, AppendAndGenerate) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));
  java_helper_.VerifySessionParams(/*index=*/0, kFeature, /*top_k=*/3,
                                   /*temperature=*/1.0f);

  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kSystem);
    pieces.push_back("mock system input");
    pieces.push_back(ml::Token::kEnd);
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kUser);
    pieces.push_back("mock user input");
    pieces.push_back(ml::Token::kEnd);
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kModel);
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_THAT(
      response_holder.responses(),
      ElementsAre(
          "<system>mock system input<end><user>mock user input<end><model>"));
  java_helper_.VerifyGenerateOptions(/*index=*/0, /*max_output_tokens=*/100);
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult",
      BackendSessionImplAndroid::GenerateResult::kSuccess, 1);
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult.ScamDetection",
      BackendSessionImplAndroid::GenerateResult::kSuccess, 1);
}

TEST_F(BackendModelImplAndroidTest, GenerateWithUnknownError) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));
  java_helper_.settings().SetGenerateResult(
      BackendSessionImplAndroid::GenerateResult::kUnknownError);

  base::test::TestFuture<bool> generate_complete;
  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    generate_complete.GetCallback());
  response_holder.WaitForCompletion();
  ASSERT_TRUE(generate_complete.Wait());
  EXPECT_FALSE(generate_complete.Get());
  EXPECT_THAT(response_holder.responses(), ElementsAre(""));
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult",
      BackendSessionImplAndroid::GenerateResult::kUnknownError, 1);
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult.ScamDetection",
      BackendSessionImplAndroid::GenerateResult::kUnknownError, 1);
}

TEST_F(BackendModelImplAndroidTest, GenerateReportsOutputTokenCount) {
  java_helper_.SetMockAiCoreFactory();
  java_helper_.settings().SetExecuteResult({"mock ", "response"});

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();

  EXPECT_THAT(response_holder.responses(), ElementsAre("mock ", "response"));
  // The mock tokenizer counts characters in the complete response.
  EXPECT_EQ(response_holder.output_token_count(), 13u);
}

TEST_F(BackendModelImplAndroidTest, GenerateAddsOutputToContext) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  std::vector<ml::InputPiece> pieces;
  pieces.push_back("mock input");
  session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                  /*bad_message_callback=*/base::DoNothing(),
                  /*on_complete=*/base::DoNothing());

  {
    TestResponseHolder response_holder;
    session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                      response_holder.BindRemote(),
                      /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(), ElementsAre("mock input"));
  }

  {
    TestResponseHolder response_holder;
    session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                      response_holder.BindRemote(),
                      /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(),
                ElementsAre("mock inputmock input<end>"));
  }
}

TEST_F(BackendModelImplAndroidTest, GenerateCompletionIsDeferred) {
  java_helper_.SetMockAiCoreFactory();
  java_helper_.settings().SetCompleteAsync(true);
  java_helper_.settings().SetDelayTokenCount(true);
  java_helper_.settings().SetExecuteResult({"mock response"});

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  base::test::TestFuture<bool> generate_complete;
  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    generate_complete.GetCallback());
  EXPECT_FALSE(generate_complete.IsReady());

  java_helper_.ResumeOnCompleteCallback();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return java_helper_.HasPendingTokenCount(); }));
  EXPECT_FALSE(generate_complete.IsReady());
  EXPECT_FALSE(response_holder.terminated());

  java_helper_.ResumeTokenCount();
  ASSERT_TRUE(generate_complete.Wait());
  EXPECT_FALSE(generate_complete.Get());
  response_holder.WaitForCompletion();
  EXPECT_EQ(response_holder.output_token_count(), 13u);
}

TEST_F(BackendModelImplAndroidTest, ContextIsNotClearedOnNewGenerate) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back("mock input");
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }

  {
    TestResponseHolder response_holder;
    session->Generate(mojom::GenerateOptions::New(),
                      response_holder.BindRemote(),
                      /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(), ElementsAre("mock input"));
  }

  {
    TestResponseHolder response_holder;
    session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                      response_holder.BindRemote(),
                      /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(),
                ElementsAre("mock inputmock input<end>"));
  }
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult",
      BackendSessionImplAndroid::GenerateResult::kSuccess, 2);
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult.ScamDetection",
      BackendSessionImplAndroid::GenerateResult::kSuccess, 2);
}

TEST_F(BackendModelImplAndroidTest, GenerateCallbacksOnDifferentThread) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back("mock input");
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }

  java_helper_.settings().SetSessionCallbackOnDifferentThread(true);

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_THAT(response_holder.responses(), ElementsAre("mock input"));
  histogram_tester_.ExpectUniqueSample(
      "OnDeviceModel.Android.GenerateResult",
      BackendSessionImplAndroid::GenerateResult::kSuccess, 1);
}

TEST_F(BackendModelImplAndroidTest, NativeSessionDeletionIsSafe) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  java_helper_.settings().SetCompleteAsync(true);

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());

  // Delete the native session manually and ensure async completion doesn't
  // cause a crash.
  session.reset();
  java_helper_.ResumeOnCompleteCallback();
}

TEST_F(BackendModelImplAndroidTest, CloneSession) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));
  java_helper_.VerifySessionParams(/*index=*/0, kFeature, /*top_k=*/3,
                                   /*temperature=*/1.0f);

  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back("mock input");
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }

  std::unique_ptr<BackendSession> cloned_session = session->Clone();
  // A new Java session should be created for the cloned session.
  java_helper_.VerifySessionParams(/*index=*/1, kFeature, /*top_k=*/3,
                                   /*temperature=*/1.0f);

  // Generate with the cloned session. The context should be cloned too.
  {
    TestResponseHolder response_holder;
    cloned_session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                             response_holder.BindRemote(),
                             /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(), ElementsAre("mock input"));
    java_helper_.VerifyGenerateOptions(/*index=*/1, /*max_output_tokens=*/100);
  }

  // Add more context to the original session and generate.
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(" more context");
    session->Append(MakeInput(std::move(pieces)), /*client=*/{},
                    /*bad_message_callback=*/base::DoNothing(),
                    /*on_complete=*/base::DoNothing());
  }
  {
    TestResponseHolder response_holder;
    session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                      response_holder.BindRemote(),
                      /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(),
                ElementsAre("mock input more context"));
  }

  // Generate with the cloned session again to ensure the original session's
  // appended context did not leak into it (only its own prior output was
  // appended).
  {
    TestResponseHolder response_holder;
    cloned_session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                             response_holder.BindRemote(),
                             /*on_complete=*/base::DoNothing());
    response_holder.WaitForCompletion();
    EXPECT_THAT(response_holder.responses(),
                ElementsAre("mock inputmock input<end>"));
  }
}

TEST_F(BackendModelImplAndroidTest, SizeInTokensWithTextInput) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  std::vector<ml::InputPiece> pieces;
  pieces.push_back("test input string");

  base::test::TestFuture<uint32_t> future;
  session->SizeInTokens(MakeMojomInput(std::move(pieces)),
                        /*bad_message_callback=*/base::DoNothing(),
                        future.GetCallback());

  // The mock counts characters in text, so "test input string" = 17 chars.
  EXPECT_EQ(future.Get(), 17u);
}

TEST_F(BackendModelImplAndroidTest, SizeInTokensWithTokenInput) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  std::vector<ml::InputPiece> pieces;
  pieces.push_back(ml::Token::kSystem);
  pieces.push_back("system message");
  pieces.push_back(ml::Token::kEnd);

  base::test::TestFuture<uint32_t> future;
  session->SizeInTokens(MakeMojomInput(std::move(pieces)),
                        /*bad_message_callback=*/base::DoNothing(),
                        future.GetCallback());

  // The output is "<system>system message<end>" total characters is 27.
  EXPECT_EQ(future.Get(), 27u);
}

TEST_F(BackendModelImplAndroidTest, SizeInTokensCallbackOnDifferentThread) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  java_helper_.settings().SetSessionCallbackOnDifferentThread(true);

  std::vector<ml::InputPiece> pieces;
  pieces.push_back("test input on different thread");

  base::test::TestFuture<uint32_t> future;
  session->SizeInTokens(MakeMojomInput(std::move(pieces)),
                        /*bad_message_callback=*/base::DoNothing(),
                        future.GetCallback());

  // The mock counts characters in text,
  // so "test input on different thread" = 30 chars.
  EXPECT_EQ(future.Get(), 30u);
}

TEST_F(BackendModelImplAndroidTest, AppendBindsContextClient) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  TestContextClient context_client;
  std::vector<ml::InputPiece> pieces;
  pieces.push_back("mock input");
  session->Append(MakeInput(std::move(pieces)), context_client.BindRemote(),
                  /*bad_message_callback=*/base::DoNothing(),
                  /*on_complete=*/base::DoNothing());
  // The mock counts characters in text, so "mock input" = 10 chars.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return context_client.tokens_processed() == 10u; }));
}

TEST_F(BackendModelImplAndroidTest, AppendLeavesTokenLimitToCaller) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  TestContextClient context_client;
  auto oversized_input = MakeInput({"mock input"});
  oversized_input->max_tokens = 5;
  base::test::TestFuture<void> append_complete;
  session->Append(std::move(oversized_input), context_client.BindRemote(),
                  /*bad_message_callback=*/base::DoNothing(),
                  append_complete.GetCallback());

  ASSERT_TRUE(append_complete.Wait());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return context_client.tokens_processed() == 10u; }));

  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_THAT(response_holder.responses(), ElementsAre("mock input"));
}

TEST_F(BackendModelImplAndroidTest, CancelledAppendDoesNotModifyContext) {
  java_helper_.SetMockAiCoreFactory();
  java_helper_.settings().SetDelayTokenCount(true);

  auto session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  TestContextClient context_client;
  base::test::TestFuture<void> append_complete;
  session->Append(MakeInput({"cancelled input"}), context_client.BindRemote(),
                  /*bad_message_callback=*/base::DoNothing(),
                  append_complete.GetCallback());
  ASSERT_TRUE(java_helper_.HasPendingTokenCount());
  context_client.Disconnect();
  base::RunLoop().RunUntilIdle();
  java_helper_.ResumeTokenCount();
  ASSERT_TRUE(append_complete.Wait());
  java_helper_.settings().SetDelayTokenCount(false);

  session->Append(MakeInput({"ok"}), /*client=*/{},
                  /*bad_message_callback=*/base::DoNothing(),
                  /*on_complete=*/base::DoNothing());
  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_THAT(response_holder.responses(), ElementsAre("ok"));
}

TEST_F(BackendModelImplAndroidTest, CancelledGenerateDoesNotBufferLateChunks) {
  java_helper_.SetMockAiCoreFactory();
  java_helper_.settings().SetExecuteResult({"first chunk"});
  java_helper_.settings().SetCompleteAsync(true);

  BackendSessionImplAndroid session(
      kFeature, MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));
  base::test::TestFuture<bool> generate_complete;
  TestResponseHolder response_holder;
  session.Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                   response_holder.BindRemote(),
                   generate_complete.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !response_holder.responses().empty(); }));
  EXPECT_EQ(session.GetBufferedResponseForTesting(), "first chunk");

  response_holder.Disconnect();
  base::RunLoop().RunUntilIdle();
  session.OnResponse("late chunk");
  base::RunLoop().RunUntilIdle();
  EXPECT_EQ(session.GetBufferedResponseForTesting(), "first chunk");

  java_helper_.ResumeOnCompleteCallback();
  ASSERT_TRUE(generate_complete.Wait());
  EXPECT_TRUE(generate_complete.Get());
}

TEST_F(BackendModelImplAndroidTest, CancelledGenerateDoesNotModifyContext) {
  java_helper_.SetMockAiCoreFactory();
  java_helper_.settings().SetExecuteResult({"cancelled output"});
  java_helper_.settings().SetDelayTokenCount(true);

  auto session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  base::test::TestFuture<bool> generate_complete;
  TestResponseHolder cancelled_response;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    cancelled_response.BindRemote(),
                    generate_complete.GetCallback());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return java_helper_.HasPendingTokenCount(); }));
  cancelled_response.Disconnect();
  base::RunLoop().RunUntilIdle();
  java_helper_.ResumeTokenCount();
  ASSERT_TRUE(generate_complete.Wait());
  EXPECT_TRUE(generate_complete.Get());

  java_helper_.settings().SetDelayTokenCount(false);
  java_helper_.settings().SetExecuteResult({});
  session->Append(MakeInput({"ok"}), /*client=*/{},
                  /*bad_message_callback=*/base::DoNothing(),
                  /*on_complete=*/base::DoNothing());
  TestResponseHolder response_holder;
  session->Generate(MakeGenerateOptions(/*max_output_tokens=*/100),
                    response_holder.BindRemote(),
                    /*on_complete=*/base::DoNothing());
  response_holder.WaitForCompletion();
  EXPECT_THAT(response_holder.responses(), ElementsAre("ok"));
}

TEST_F(BackendModelImplAndroidTest, ScoreTokensReturnsNullopt) {
  java_helper_.SetMockAiCoreFactory();

  std::unique_ptr<BackendSession> session = model_->CreateSession(
      /*adaptation=*/nullptr, /*has_post_processor=*/false,
      MakeSessionParams(/*top_k=*/3, /*temperature=*/1.0f));

  base::test::TestFuture<const std::optional<std::vector<float>>&> future;
  session->ScoreTokens({"a", "b"}, future.GetCallback());
  EXPECT_EQ(future.Get(), std::nullopt);
}

}  // namespace
}  // namespace on_device_model
