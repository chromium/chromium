// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/on_device_model/on_device_model_service.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/files/scoped_temp_file.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/repeating_test_future.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/threading/thread_restrictions.h"
#include "base/timer/elapsed_timer.h"
#include "base/values.h"
#include "build/blink_buildflags.h"
#include "build/build_config.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "services/on_device_model/fake/fake_chrome_ml_api.h"
#include "services/on_device_model/fake/on_device_model_fake.h"
#include "services/on_device_model/ml/chrome_ml.h"
#include "services/on_device_model/ml/chrome_ml_api.h"
#include "services/on_device_model/ml/chrome_ml_types.h"
#include "services/on_device_model/ml/gpu_blocklist.h"
#include "services/on_device_model/ml/on_device_model_executor.h"
#include "services/on_device_model/ml/performance_class.h"
#include "services/on_device_model/on_device_model_mojom_impl.h"
#include "services/on_device_model/public/cpp/features.h"
#include "services/on_device_model/public/cpp/model_assets.h"
#include "services/on_device_model/public/cpp/service_client.h"
#include "services/on_device_model/public/cpp/test_support/test_response_holder.h"
#include "services/on_device_model/public/cpp/text_safety_assets.h"
#include "services/on_device_model/public/cpp/tool_validation.h"
#include "services/on_device_model/public/mojom/on_device_model.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"

#if BUILDFLAG(USE_BLINK)
#include "gpu/config/gpu_info.h"
#include "ui/gl/buildflags.h"
#endif

namespace on_device_model {
namespace {

using ::testing::ElementsAre;
using ::testing::IsEmpty;

// Standard sample rate (in Hz) used for ASR stream and audio chunk inputs in
// tests.
constexpr uint32_t kDefaultAsrSampleRateHz = 16000;

// Creates a test tool declaration matching the fake's tool call name.
ml::ToolDeclaration MakeToolDeclaration(
    std::string name = fake_ml::kFakeToolName) {
  ml::ToolDeclaration decl;
  decl.name = std::move(name);
  decl.description = "A test tool";
  decl.input_schema_json =
      R"({"type":"object","properties":{"input":{"type":"string"}}})";
  return decl;
}

ml::ToolCall MakeToolCall(
    std::string arguments_json = R"({"location":{"city":"Paris"}})") {
  ml::ToolCall call;
  call.call_id = fake_ml::kFakeToolCallId;
  call.name = fake_ml::kFakeToolName;
  call.arguments_json = std::move(arguments_json);
  return call;
}

mojom::InputPiecePtr MakeMojomInputPiece(ml::InputPiece piece) {
  return std::visit(
      absl::Overload{
          [](ml::Token token) { return mojom::InputPiece::NewToken(token); },
          [](std::string text) {
            return mojom::InputPiece::NewText(std::move(text));
          },
          [](SkBitmap bitmap) {
            return mojom::InputPiece::NewBitmap(std::move(bitmap));
          },
          [](ml::AudioBuffer audio) {
            return mojom::InputPiece::NewAudio(
                mojom::AudioData::New(audio.sample_rate_hz, audio.num_channels,
                                      audio.num_frames, std::move(audio.data)));
          },
          [](ml::ToolDeclaration decl) {
            auto parsed_schema = base::JSONReader::ReadDict(
                decl.input_schema_json, base::JSON_PARSE_RFC);
            CHECK(parsed_schema.has_value());
            return mojom::InputPiece::NewToolDeclaration(
                mojom::ToolDeclaration::New(std::move(decl.name),
                                            std::move(decl.description),
                                            std::move(*parsed_schema)));
          },
          [](ml::ToolCall call) {
            auto parsed_arguments = base::JSONReader::ReadDict(
                call.arguments_json, base::JSON_PARSE_RFC);
            CHECK(parsed_arguments.has_value());
            return mojom::InputPiece::NewToolCall(mojom::ToolCall::New(
                std::move(call.call_id), std::move(call.name),
                std::move(*parsed_arguments)));
          },
          [](ml::ToolResponse response) {
            std::optional<base::Value> result;
            if (!response.result_json.empty()) {
              result = base::JSONReader::Read(response.result_json,
                                              base::JSON_PARSE_RFC);
              CHECK(result.has_value());
            }
            std::optional<std::string> error_message;
            if (!response.error_message.empty()) {
              error_message = std::move(response.error_message);
            }
            return mojom::InputPiece::NewToolResponse(mojom::ToolResponse::New(
                std::move(response.call_id), std::move(response.name),
                std::move(result), std::move(error_message)));
          },
          [](bool unknown_type) {
            return mojom::InputPiece::NewUnknownType(unknown_type);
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

mojom::InputPtr MakeMojomInput(mojom::InputPiecePtr piece) {
  auto mojom_input = mojom::Input::New();
  mojom_input->pieces.push_back(std::move(piece));
  return mojom_input;
}

mojom::AppendOptionsPtr MakeAppendOptions(mojom::InputPiecePtr piece) {
  auto options = mojom::AppendOptions::New();
  options->input = MakeMojomInput(std::move(piece));
  return options;
}

mojom::InputPiecePtr MakeMojomToolDeclarationPiece(
    std::string name,
    std::string description = "A test tool",
    base::DictValue input_schema = base::DictValue()) {
  return mojom::InputPiece::NewToolDeclaration(mojom::ToolDeclaration::New(
      std::move(name), std::move(description), std::move(input_schema)));
}

ml::ToolResponse MakeToolResponse(
    std::string call_id,
    std::string name,
    std::string result_json = R"({"output":"42"})") {
  ml::ToolResponse response;
  response.call_id = std::move(call_id);
  response.name = std::move(name);
  response.result_json = std::move(result_json);
  return response;
}

mojom::InputPiecePtr MakeInvalidToolResponseInputPiece() {
  base::DictValue result_dict;
  result_dict.Set("output", "42");
  std::optional<base::Value> result;
  result.emplace(std::move(result_dict));
  return mojom::InputPiece::NewToolResponse(mojom::ToolResponse::New(
      fake_ml::kFakeToolCallId, fake_ml::kFakeToolName, std::move(result),
      std::make_optional<std::string>("tool failed")));
}

class ContextClientWaiter : public mojom::ContextClient {
 public:
  mojo::PendingRemote<mojom::ContextClient> BindRemote() {
    auto remote = receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(disconnect_future_.GetCallback());
    return remote;
  }

  void OnComplete(uint32_t tokens_processed,
                  std::optional<base::TimeDelta> execution_duration) override {
    tokens_processed_ = tokens_processed;
    run_loop_.Quit();
  }

  int WaitForCompletion() {
    run_loop_.Run();
    return *tokens_processed_;
  }

  // Waits for the pipe to be closed, which also happens after completion.
  bool WaitForDisconnect() { return disconnect_future_.Wait(); }

  bool IsComplete() const { return tokens_processed_.has_value(); }

 private:
  base::RunLoop run_loop_;
  mojo::Receiver<mojom::ContextClient> receiver_{this};
  std::optional<int> tokens_processed_;
  base::test::TestFuture<void> disconnect_future_;
};

class TestAsrResponder : public mojom::AsrStreamResponder {
 public:
  TestAsrResponder() = default;
  ~TestAsrResponder() override = default;

  mojo::PendingRemote<mojom::AsrStreamResponder> BindRemote() {
    auto remote = receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(disconnect_future_.GetCallback());
    return remote;
  }

  void OnResponse(
      std::vector<mojom::SpeechRecognitionResultPtr> result) override {
    EXPECT_FALSE(complete_) << "OnResponse() called after OnComplete()";
    for (const auto& r : result) {
      transcripts_.push_back(r->transcript);
    }
    if (!response_future_.IsReady()) {
      response_future_.SetValue(std::move(result));
    }
  }

  void OnComplete() override {
    EXPECT_FALSE(complete_) << "OnComplete() called twice";
    complete_ = true;
  }

  // The first response received since the future was last taken.
  base::test::TestFuture<std::vector<mojom::SpeechRecognitionResultPtr>>&
  response_future() {
    return response_future_;
  }

  // The transcripts of all the results received so far, in order.
  const std::vector<std::string>& transcripts() const { return transcripts_; }

  // Whether OnComplete() was called.
  bool complete() const { return complete_; }

  base::test::TestFuture<void>& disconnect_future() {
    return disconnect_future_;
  }

 private:
  mojo::Receiver<mojom::AsrStreamResponder> receiver_{this};
  base::test::TestFuture<std::vector<mojom::SpeechRecognitionResultPtr>>
      response_future_;
  std::vector<std::string> transcripts_;
  bool complete_ = false;
  base::test::TestFuture<void> disconnect_future_;
};

class FakeFile {
 public:
  explicit FakeFile(const std::string& content) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    CHECK(temp_file_.Create());
    base::File file(temp_file_.path(), base::File::FLAG_OPEN |
                                           base::File::FLAG_WRITE |
                                           base::File::FLAG_READ);
    CHECK(file.IsValid());
    file.WriteAtCurrentPos(base::as_byte_span(content));
  }
  ~FakeFile() = default;

  base::File Open() {
    base::ScopedAllowBlockingForTesting allow_blocking;
    return base::File(temp_file_.path(),
                      base::File::FLAG_OPEN | base::File::FLAG_READ);
  }

  base::FilePath Path() { return temp_file_.path(); }

 private:
  base::ScopedTempFile temp_file_;
};

class OnDeviceModelServiceTest : public testing::Test {
 public:
  OnDeviceModelServiceTest()
      : service_impl_(service_.BindNewPipeAndPassReceiver(),
                      *fake_ml::GetFakeChromeML()) {}

  mojo::Remote<mojom::OnDeviceModelService>& service() { return service_; }

  mojo::Remote<mojom::OnDeviceModel> LoadModel(
      ml::ModelBackendType backend_type = ml::ModelBackendType::kGpuBackend,
      ml::ModelPerformanceHint performance_hint =
          ml::ModelPerformanceHint::kHighestQuality) {
    mojo::Remote<mojom::OnDeviceModel> remote;
    auto params = mojom::LoadModelParams::New();
    params->backend_type = backend_type;
    params->performance_hint = performance_hint;
    params->max_tokens = 8000;
    params->assets = ModelAssets::FromPath(base::FilePath());
    base::test::TestFuture<mojom::LoadModelResult> future;
    service()->LoadModel(std::move(params), remote.BindNewPipeAndPassReceiver(),
                         future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);
    return remote;
  }

  mojo::Remote<mojom::OnDeviceModel> LoadAdaptationWithParams(
      mojom::OnDeviceModel& model,
      mojom::LoadAdaptationParamsPtr adaptation_params) {
    mojo::Remote<mojom::OnDeviceModel> remote;
    base::test::TestFuture<mojom::LoadModelResult> future;
    model.LoadAdaptation(std::move(adaptation_params),
                         remote.BindNewPipeAndPassReceiver(),
                         future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);
    return remote;
  }

  mojo::Remote<mojom::OnDeviceModel> LoadAdaptation(
      mojom::OnDeviceModel& model,
      base::File adaptation_data) {
    auto params = mojom::LoadAdaptationParams::New();
    params->assets.weights = std::move(adaptation_data);
    return LoadAdaptationWithParams(model, std::move(params));
  }

  mojo::Remote<mojom::OnDeviceModel> LoadAdaptation(
      mojom::OnDeviceModel& model,
      base::FilePath adaptation_path) {
    auto params = mojom::LoadAdaptationParams::New();
    params->assets.weights_path = std::move(adaptation_path);
    return LoadAdaptationWithParams(model, std::move(params));
  }

  mojo::Remote<mojom::OnDeviceModel> LoadPostProcessorWithParams(
      mojom::OnDeviceModel& model,
      mojom::LoadPostProcessorParamsPtr params) {
    mojo::Remote<mojom::OnDeviceModel> remote;
    base::test::TestFuture<mojom::LoadModelResult> future;
    model.LoadPostProcessor(std::move(params),
                            remote.BindNewPipeAndPassReceiver(),
                            future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);
    return remote;
  }

  mojo::Remote<mojom::OnDeviceModel> LoadPostProcessor(
      mojom::OnDeviceModel& model,
      base::File postprocessor_data) {
    auto params = mojom::LoadPostProcessorParams::New();
    params->weights = std::move(postprocessor_data);
    return LoadPostProcessorWithParams(model, std::move(params));
  }

  std::string GetAsrTranscript(mojom::OnDeviceModel& model) {
    mojo::Remote<mojom::Session> session;
    model.StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    TestAsrResponder responder;
    auto options = mojom::AsrStreamOptions::New();
    options->sample_rate_hz = kDefaultAsrSampleRateHz;
    mojo::Remote<mojom::AsrStreamInput> asr_input;
    session->AsrStream(std::move(options),
                       asr_input.BindNewPipeAndPassReceiver(),
                       responder.BindRemote());

    auto audio_data = mojom::AudioData::New();
    audio_data->sample_rate = kDefaultAsrSampleRateHz;
    audio_data->channel_count = 1;
    audio_data->frame_count = 1;
    audio_data->data = {0};
    asr_input->AddAudioChunk(std::move(audio_data));

    auto results = responder.response_future().Take();
    CHECK_EQ(results.size(), 1u);
    return results[0]->transcript;
  }

  mojom::AppendOptionsPtr MakeInput(const std::string& input) {
    return MakeInput({ml::InputPiece(input)});
  }

  mojom::AppendOptionsPtr MakeInput(std::vector<ml::InputPiece> input) {
    auto options = mojom::AppendOptions::New();
    options->input = MakeMojomInput(std::move(input));
    return options;
  }

  std::vector<std::string> GetResponses(mojom::OnDeviceModel& model,
                                        const std::string& input) {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model.StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    auto options = mojom::AppendOptions::New();
    options->input =
        MakeMojomInput(std::vector<ml::InputPiece>{ml::InputPiece(input)});
    session->Append(std::move(options), {});
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    return response.responses();
  }

  std::unique_ptr<ContextClientWaiter> AppendAndFlush(
      mojo::Remote<mojom::Session>& session,
      const std::string& input) {
    auto client = std::make_unique<ContextClientWaiter>();
    session->Append(MakeInput(input), client->BindRemote());
    session.FlushForTesting();
    return client;
  }

  // Creates a session with tool declarations in the system prompt.
  void SetupToolSession(mojom::OnDeviceModel& model,
                        mojo::Remote<mojom::Session>& session) {
    model.StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeInput({ml::Token::kSystem, MakeToolDeclaration(),
                               "Tools could be used.", ml::Token::kEnd}),
                    {});
  }

  size_t GetNumModels() { return service_impl_.NumModelsForTesting(); }

  void ForceQueueing(bool force) {
    service_impl_.SetForceQueueingForTesting(force);
  }

  void FlushService() { service_.FlushForTesting(); }

 protected:
  base::test::ScopedFeatureList feature_list_{
      ml::kOnDeviceModelAllowGpuForTesting};
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};

 private:
  mojo::Remote<mojom::OnDeviceModelService> service_;
  OnDeviceModelService service_impl_;
};

TEST_F(OnDeviceModelServiceTest, IdleTimeout) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  base::test::TestFuture<uint32_t, const std::string&> model_future;
  base::test::TestFuture<uint32_t, const std::string&> session_future;
  model.set_disconnect_with_reason_handler(model_future.GetCallback());
  session.set_disconnect_with_reason_handler(session_future.GetCallback());

  session->Append(MakeInput("foo"), {});
  task_environment_.FastForwardBy(kDefaultModelIdleTimeout - base::Seconds(1));
  EXPECT_FALSE(model_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  // Another call to the session should reset timeout.
  session->Append(MakeInput("bar"), {});
  task_environment_.FastForwardBy(kDefaultModelIdleTimeout - base::Seconds(1));
  EXPECT_FALSE(model_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  // A new session should reset timeout.
  mojo::Remote<mojom::Session> session2;
  model->StartSession(session2.BindNewPipeAndPassReceiver(), nullptr);
  task_environment_.FastForwardBy(kDefaultModelIdleTimeout - base::Seconds(1));
  EXPECT_FALSE(model_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(std::get<0>(model_future.Get()),
            static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown));
  EXPECT_EQ(std::get<0>(session_future.Get()),
            static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown));
}

TEST_F(OnDeviceModelServiceTest, AsrStreamIdleTimeout) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  base::test::TestFuture<uint32_t, const std::string&> model_future;
  base::test::TestFuture<uint32_t, const std::string&> session_future;
  model.set_disconnect_with_reason_handler(model_future.GetCallback());
  session.set_disconnect_with_reason_handler(session_future.GetCallback());

  class DummyResponder : public mojom::AsrStreamResponder {
   public:
    void OnResponse(
        std::vector<mojom::SpeechRecognitionResultPtr> result) override {}
    void OnComplete() override {}
  };
  DummyResponder responder_impl;
  mojo::PendingRemote<mojom::AsrStreamResponder> responder_remote;
  mojo::Receiver<mojom::AsrStreamResponder> receiver(
      &responder_impl, responder_remote.InitWithNewPipeAndPassReceiver());

  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options), asr_input.BindNewPipeAndPassReceiver(),
                     std::move(responder_remote));

  task_environment_.FastForwardBy(kDefaultModelIdleTimeout - base::Seconds(1));
  EXPECT_FALSE(model_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  // An ASR chunk should reset timeout.
  auto audio_data = mojom::AudioData::New();
  audio_data->sample_rate = kDefaultAsrSampleRateHz;
  audio_data->channel_count = 1;
  audio_data->frame_count = 1;
  audio_data->data = {0};
  asr_input->AddAudioChunk(std::move(audio_data));
  asr_input.FlushForTesting();

  task_environment_.FastForwardBy(kDefaultModelIdleTimeout - base::Seconds(1));
  EXPECT_FALSE(model_future.IsReady());
  EXPECT_FALSE(session_future.IsReady());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(std::get<0>(model_future.Get()),
            static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown));
  EXPECT_EQ(std::get<0>(session_future.Get()),
            static_cast<uint32_t>(ModelDisconnectReason::kIdleShutdown));
}

TEST_F(OnDeviceModelServiceTest, AsrStreamDisconnectDoesNotDisconnectSession) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  class DummyResponder : public mojom::AsrStreamResponder {
   public:
    void OnResponse(
        std::vector<mojom::SpeechRecognitionResultPtr> result) override {}
    void OnComplete() override {}
  };
  DummyResponder responder_impl;
  mojo::PendingRemote<mojom::AsrStreamResponder> responder_remote;
  mojo::Receiver<mojom::AsrStreamResponder> receiver(
      &responder_impl, responder_remote.InitWithNewPipeAndPassReceiver());

  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options), asr_input.BindNewPipeAndPassReceiver(),
                     std::move(responder_remote));
  asr_input.FlushForTesting();

  // Disconnect the ASR stream.
  asr_input.reset();
  session.FlushForTesting();

  // The session remote should remain connected and functional.
  EXPECT_TRUE(session.is_connected());

  TestResponseHolder response;
  session->Append(MakeInput("test"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();
  EXPECT_THAT(response.responses(), ElementsAre("test"));
}

TEST_F(OnDeviceModelServiceTest, AsrStreamInputCloseDeliversFinalResult) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  TestAsrResponder responder;
  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options), asr_input.BindNewPipeAndPassReceiver(),
                     responder.BindRemote());

  auto audio_data = mojom::AudioData::New();
  audio_data->sample_rate = kDefaultAsrSampleRateHz;
  audio_data->channel_count = 1;
  audio_data->frame_count = 1;
  audio_data->data = {0};
  asr_input->AddAudioChunk(std::move(audio_data));
  EXPECT_TRUE(responder.response_future().Wait());
  EXPECT_FALSE(responder.complete());
  EXPECT_FALSE(responder.disconnect_future().IsReady());

  asr_input.reset();
  EXPECT_TRUE(responder.disconnect_future().Wait());
  EXPECT_THAT(responder.transcripts(),
              ElementsAre(fake_ml::kFakeAsrTranscript,
                          fake_ml::kFakeAsrEndOfStreamTranscript));
  EXPECT_TRUE(responder.complete());
  EXPECT_TRUE(session.is_connected());
}

TEST_F(OnDeviceModelServiceTest, AsrStreamInputCloseWithoutAudio) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  TestAsrResponder responder;
  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options), asr_input.BindNewPipeAndPassReceiver(),
                     responder.BindRemote());

  asr_input.reset();
  EXPECT_TRUE(responder.disconnect_future().Wait());
  EXPECT_THAT(responder.transcripts(), IsEmpty());
  EXPECT_TRUE(responder.complete());
}

TEST_F(OnDeviceModelServiceTest, AsrStreamReuseOnExistingSession) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  // First ASR stream on session.
  TestAsrResponder responder1;
  auto options1 = mojom::AsrStreamOptions::New();
  options1->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input1;
  session->AsrStream(std::move(options1),
                     asr_input1.BindNewPipeAndPassReceiver(),
                     responder1.BindRemote());
  base::test::TestFuture<void> asr_input1_disconnect;
  asr_input1.set_disconnect_handler(asr_input1_disconnect.GetCallback());

  auto audio_data1 = mojom::AudioData::New();
  audio_data1->sample_rate = kDefaultAsrSampleRateHz;
  audio_data1->channel_count = 1;
  audio_data1->frame_count = 1;
  audio_data1->data = {0};
  asr_input1->AddAudioChunk(std::move(audio_data1));
  EXPECT_TRUE(responder1.response_future().Wait());

  // Second ASR stream on the same session replacing the previous stream while
  // the first stream is still open (hot replacement).
  TestAsrResponder responder2;
  auto options2 = mojom::AsrStreamOptions::New();
  options2->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input2;
  session->AsrStream(std::move(options2),
                     asr_input2.BindNewPipeAndPassReceiver(),
                     responder2.BindRemote());

  EXPECT_TRUE(asr_input1_disconnect.Wait());
  EXPECT_TRUE(responder1.disconnect_future().Wait());
  EXPECT_TRUE(session.is_connected());
  EXPECT_TRUE(asr_input2.is_connected());
  EXPECT_FALSE(asr_input1.is_connected());

  auto audio_data2 = mojom::AudioData::New();
  audio_data2->sample_rate = kDefaultAsrSampleRateHz;
  audio_data2->channel_count = 1;
  audio_data2->frame_count = 1;
  audio_data2->data = {0};
  asr_input2->AddAudioChunk(std::move(audio_data2));
  EXPECT_TRUE(responder2.response_future().Wait());
  EXPECT_TRUE(session.is_connected());
}

TEST_F(OnDeviceModelServiceTest, AsrStreamTimestamps) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  TestAsrResponder responder;
  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = kDefaultAsrSampleRateHz;
  mojo::Remote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options), asr_input.BindNewPipeAndPassReceiver(),
                     responder.BindRemote());

  auto audio_data = mojom::AudioData::New();
  audio_data->sample_rate = kDefaultAsrSampleRateHz;
  audio_data->channel_count = 1;
  audio_data->frame_count = 1;
  audio_data->data = {0};
  asr_input->AddAudioChunk(std::move(audio_data));

  auto results = responder.response_future().Take();
  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(results[0]->transcript, fake_ml::kFakeAsrTranscript);
  EXPECT_TRUE(results[0]->is_final);
  // Expected audio start and end timestamps matching the fake ASR engine output
  // (1.0s and 2.5s).
  constexpr base::TimeDelta kExpectedStartTime =
      base::Microseconds(fake_ml::kFakeAsrStartTimeMicros);
  constexpr base::TimeDelta kExpectedEndTime =
      base::Microseconds(fake_ml::kFakeAsrEndTimeMicros);
  EXPECT_EQ(results[0]->audio_start_time, kExpectedStartTime);
  EXPECT_EQ(results[0]->audio_end_time, kExpectedEndTime);
}

TEST_F(OnDeviceModelServiceTest, Responds) {
  base::HistogramTester histogram_tester;
  auto model = LoadModel();
  histogram_tester.ExpectUniqueSample("OnDeviceModel.LoadModelResult",
                                      OnDeviceModelLoadModelResult::kSuccess,
                                      1);
  EXPECT_THAT(GetResponses(*model, "bar"), ElementsAre("bar"));
  // Try another input on  the same model.
  EXPECT_THAT(GetResponses(*model, "cat"), ElementsAre("cat"));
}

TEST_F(OnDeviceModelServiceTest, Append) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("cheese"), {});
  session->Append(MakeInput("more"), {});
  session->Append(MakeInput("cheddar"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("cheese", "more", "cheddar"));
}

TEST_F(OnDeviceModelServiceTest, PerSessionSamplingParams) {
  auto model = LoadModel();

  // Sampling params passed at session creation are used during Generate().
  auto session_params = mojom::SessionParams::New();
  session_params->top_k = 2;
  session_params->temperature = 0.5;

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(),
                      std::move(session_params));

  session->Append(MakeInput("cheese"), {});
  session->Append(MakeInput("more"), {});
  session->Append(MakeInput("cheddar"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(),
              ElementsAre("TopK: 2, Temp: 0.5", "cheese", "more", "cheddar"));
}

TEST_F(OnDeviceModelServiceTest, ClampedSamplingParams) {
  auto model = LoadModel();

  // top_k = 0 should be clamped to kMinTopK (1). We use temperature = 0.5 to
  // ensure the params block is printed by the fake engine.
  {
    auto session_params = mojom::SessionParams::New();
    session_params->top_k = 0;
    session_params->temperature = 0.5;

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(),
                        std::move(session_params));

    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre("TopK: 1, Temp: 0.5"));
  }

  // temperature = -1 should be clamped to kMinTemperature (0.0f). We use
  // top_k = 2 to ensure the params block is printed by the fake engine.
  {
    auto session_params = mojom::SessionParams::New();
    session_params->top_k = 2;
    session_params->temperature = -1;

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(),
                        std::move(session_params));

    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre("TopK: 2, Temp: 0"));
  }

  // top_k = 1000 should be clamped to MaxTopK (128).
  {
    auto session_params = mojom::SessionParams::New();
    session_params->top_k = 1000;
    session_params->temperature = 0.5;

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(),
                        std::move(session_params));

    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre("TopK: 128, Temp: 0.5"));
  }
}

TEST_F(OnDeviceModelServiceTest, SpeculativeDecodingDisabledByDefault) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre());
}

TEST_F(OnDeviceModelServiceTest, SpeculativeDecodingEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(
      features::kOnDeviceModelSpeculativeDecoding);

  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("SpeculativeDecodingAllowed"));
}

TEST_F(OnDeviceModelServiceTest, SpeculativeDecodingMtpDrafterCaches) {
  FakeFile weights("base_weights");
  FakeFile mtp_cache("drafter_weights");
  FakeFile mtp_program_cache("drafter_shaders");

  {
    // When speculative decoding is disabled, MTP drafter caches are ignored.
    mojo::Remote<mojom::OnDeviceModel> model;
    auto params = mojom::LoadModelParams::New();
    params->backend_type = ml::ModelBackendType::kGpuBackend;
    params->max_tokens = 8000;
    params->assets = ModelAssets::FromFile(weights.Open());
    params->assets.mtp_drafter_cache = mtp_cache.Open();
    params->assets.mtp_drafter_program_cache = mtp_program_cache.Open();
    base::test::TestFuture<mojom::LoadModelResult> future;
    service()->LoadModel(std::move(params), model.BindNewPipeAndPassReceiver(),
                         future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre());
  }

  {
    // When speculative decoding is enabled, MTP drafter caches are forwarded.
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatures({features::kOnDeviceModelSpeculativeDecoding,
                                   features::kOnDeviceModelGpuWeightCache,
                                   features::kOnDeviceModelGpuProgramCache},
                                  {});

    mojo::Remote<mojom::OnDeviceModel> model;
    auto params = mojom::LoadModelParams::New();
    params->backend_type = ml::ModelBackendType::kGpuBackend;
    params->max_tokens = 8000;
    params->assets = ModelAssets::FromFile(weights.Open());
    params->assets.mtp_drafter_cache = mtp_cache.Open();
    params->assets.mtp_drafter_program_cache = mtp_program_cache.Open();
    base::test::TestFuture<mojom::LoadModelResult> future;
    service()->LoadModel(std::move(params), model.BindNewPipeAndPassReceiver(),
                         future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(),
                ElementsAre("SpeculativeDecodingAllowed",
                            "MTP drafter cache: drafter_weights",
                            "MTP drafter program cache: drafter_shaders"));
  }
}

TEST_F(OnDeviceModelServiceTest, CloneContextAndContinue) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("cheese"), {});
  session->Append(MakeInput("more"), {});

  mojo::Remote<mojom::Session> cloned;
  session->Clone(cloned.BindNewPipeAndPassReceiver());

  {
    TestResponseHolder response;
    cloned->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre("cheese", "more"));
  }
  {
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre("cheese", "more"));
  }

  session->Append(MakeInput("foo"), {});
  cloned->Append(MakeInput("bar"), {});
  {
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre("cheese", "more", "foo"));
  }
  {
    TestResponseHolder response;
    cloned->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre("cheese", "more", "bar"));
  }
}

TEST_F(OnDeviceModelServiceTest, MultipleSessionsAppend) {
  auto model = LoadModel();

  TestResponseHolder response1, response2, response3, response4, response5;
  mojo::Remote<mojom::Session> session1, session2, session3, session4, session5;

  model->StartSession(session1.BindNewPipeAndPassReceiver(), nullptr);
  model->StartSession(session2.BindNewPipeAndPassReceiver(), nullptr);

  session1->Append(MakeInput("cheese"), {});
  session1->Append(MakeInput("more"), {});
  session2->Append(MakeInput("apple"), {});

  session1->Clone(session3.BindNewPipeAndPassReceiver());
  session1->Append(MakeInput("cheddar"), {});
  session1->Generate(mojom::GenerateOptions::New(), response1.BindRemote());

  session2->Append(MakeInput("banana"), {});

  session2->Clone(session4.BindNewPipeAndPassReceiver());
  session2->Append(MakeInput("candy"), {});
  session2->Generate(mojom::GenerateOptions::New(), response2.BindRemote());

  session4->Clone(session5.BindNewPipeAndPassReceiver());
  session4->Append(MakeInput("chip"), {});
  session4->Generate(mojom::GenerateOptions::New(), response3.BindRemote());

  session3->Append(MakeInput("choco"), {});
  session3->Generate(mojom::GenerateOptions::New(), response4.BindRemote());

  session5->Append(MakeInput("orange"), {});
  session5->Generate(mojom::GenerateOptions::New(), response5.BindRemote());

  response1.WaitForCompletion();
  response2.WaitForCompletion();
  response3.WaitForCompletion();
  response4.WaitForCompletion();
  response5.WaitForCompletion();

  EXPECT_THAT(response1.responses(), ElementsAre("cheese", "more", "cheddar"));
  EXPECT_THAT(response2.responses(), ElementsAre("apple", "banana", "candy"));
  EXPECT_THAT(response3.responses(), ElementsAre("apple", "banana", "chip"));
  EXPECT_THAT(response4.responses(), ElementsAre("cheese", "more", "choco"));
  EXPECT_THAT(response5.responses(), ElementsAre("apple", "banana", "orange"));
}

TEST_F(OnDeviceModelServiceTest, CountTokens) {
  auto model = LoadModel();

  std::vector<std::string> inputs = {"cheese", "more", "cheddar"};

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput(inputs.at(0)), {});
  session->Append(MakeInput(inputs.at(1)), {});

  session->Append(MakeInput(inputs.at(2)), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  constexpr int kEosTokenCount = 1;
  EXPECT_THAT(response.output_token_count(), inputs.size() + kEosTokenCount);
}

// TODO(crbug.com/540118700): Remove once the legacy engine has been removed and
// all of these unittests use context_usage by default.
TEST_F(OnDeviceModelServiceTest, CountTokensWithTokenDecodedSet) {
  base::AutoReset<bool> calculate_tokens_decoded =
      fake_ml::EnableCalculateTokensDecodedForTesting();
  auto model = LoadModel();

  std::vector<std::string> inputs = {"cheese", "more", "cheddar"};

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput(inputs.at(0)), {});
  session->Append(MakeInput(inputs.at(1)), {});

  session->Append(MakeInput(inputs.at(2)), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  constexpr int kEosTokenCount = 1;
  EXPECT_THAT(response.output_token_count(), inputs.size() + kEosTokenCount);
}

TEST_F(OnDeviceModelServiceTest, AppendWithTokenLimits) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  ContextClientWaiter client1;
  auto max_input = MakeInput("big cheese");
  max_input->max_tokens = 4;
  session->Append(std::move(max_input), client1.BindRemote());
  EXPECT_EQ(client1.WaitForCompletion(), 4);

  ContextClientWaiter client2;
  auto offset_input = MakeInput("big cheese");
  session->Append(std::move(offset_input), client2.BindRemote());
  EXPECT_EQ(client2.WaitForCompletion(), 10);

  session->Append(MakeInput("cheddar"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(),
              ElementsAre("big ", "big cheese", "cheddar"));
}

TEST_F(OnDeviceModelServiceTest, MultipleSessionsWaitPreviousSession) {
  auto model = LoadModel();

  TestResponseHolder response1;
  mojo::Remote<mojom::Session> session1;
  model->StartSession(session1.BindNewPipeAndPassReceiver(), nullptr);
  session1->Append(MakeInput("1"), {});
  session1->Generate(mojom::GenerateOptions::New(), response1.BindRemote());

  mojo::Remote<mojom::Session> session2;
  model->StartSession(session2.BindNewPipeAndPassReceiver(), nullptr);

  // First session should not get canceled.
  session1.reset_on_disconnect();
  FlushService();
  EXPECT_TRUE(session1);

  // Response from first session should still work.
  response1.WaitForCompletion();
  EXPECT_THAT(response1.responses(), ElementsAre("1"));

  // Second session still works.
  TestResponseHolder response2;
  session2->Append(MakeInput("2"), {});
  session2->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_THAT(response2.responses(), ElementsAre("2"));
}

TEST_F(OnDeviceModelServiceTest, LoadsAdaptation) {
  FakeFile weights1("Adapt1");
  FakeFile weights2("Adapt2");
  auto model = LoadModel();
  auto adaptation1 = LoadAdaptation(*model, weights1.Open());
  EXPECT_THAT(GetResponses(*model, "foo"), ElementsAre("foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));

  auto adaptation2 = LoadAdaptation(*model, weights2.Open());
  EXPECT_THAT(GetResponses(*model, "foo"), ElementsAre("foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));
  EXPECT_THAT(GetResponses(*adaptation2, "foo"),
              ElementsAre("Adaptation: Adapt2 (1)", "foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));
}

TEST_F(OnDeviceModelServiceTest, LoadsAdaptationWithPath) {
  FakeFile weights1("Adapt1");
  FakeFile weights2("Adapt2");
  auto model = LoadModel(ml::ModelBackendType::kApuBackend);
  auto adaptation1 = LoadAdaptation(*model, weights1.Path());
  EXPECT_THAT(GetResponses(*model, "foo"), ElementsAre("foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));

  auto adaptation2 = LoadAdaptation(*model, weights2.Path());
  EXPECT_THAT(GetResponses(*model, "foo"), ElementsAre("foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));
  EXPECT_THAT(GetResponses(*adaptation2, "foo"),
              ElementsAre("Adaptation: Adapt2 (1)", "foo"));
  EXPECT_THAT(GetResponses(*adaptation1, "foo"),
              ElementsAre("Adaptation: Adapt1 (0)", "foo"));
}

TEST_F(OnDeviceModelServiceTest, LoadingAdaptationDoesNotCancelSession) {
  FakeFile weights1("Adapt1");
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session.reset_on_disconnect();

  LoadAdaptation(*model, weights1.Open());
  FlushService();
  EXPECT_TRUE(session);
}

TEST_F(OnDeviceModelServiceTest, LoadsPostProcessor) {
  FakeFile polisher_weights("Polisher1");
  auto model = LoadModel();
  auto postprocessor = LoadPostProcessor(*model, polisher_weights.Open());

  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);
  EXPECT_EQ(
      GetAsrTranscript(*postprocessor),
      base::StrCat({fake_ml::kFakeAsrTranscript, " (Polisher: Polisher1)"}));
}

TEST_F(OnDeviceModelServiceTest, LoadsPostProcessorWithInvalidWeightsFails) {
  auto model = LoadModel();
  mojo::Remote<mojom::OnDeviceModel> postprocessor;
  base::test::TestFuture<mojom::LoadModelResult> future;
  model->LoadPostProcessor(mojom::LoadPostProcessorParams::New(),
                           postprocessor.BindNewPipeAndPassReceiver(),
                           future.GetCallback());
  EXPECT_EQ(future.Get(), mojom::LoadModelResult::kFailedToLoadLibrary);
}

TEST_F(OnDeviceModelServiceTest, LoadingPostProcessorDoesNotCancelSession) {
  FakeFile polisher_weights("Polisher1");
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session.reset_on_disconnect();

  LoadPostProcessor(*model, polisher_weights.Open());
  FlushService();
  EXPECT_TRUE(session);
}

TEST_F(OnDeviceModelServiceTest, DeletesModel) {
  FakeFile weights1("Adapt1");
  FakeFile weights2("Adapt2");
  FakeFile weights3("Adapt3");
  auto model1 = LoadModel();
  auto adaptation1 = LoadAdaptation(*model1, weights1.Open());
  auto adaptation2 = LoadAdaptation(*model1, weights2.Open());
  EXPECT_EQ(GetNumModels(), 1u);

  auto model2 = LoadModel();
  auto adaptation3 = LoadAdaptation(*model2, weights3.Open());
  EXPECT_EQ(GetNumModels(), 2u);

  adaptation1.reset();
  adaptation2.reset();
  FlushService();
  EXPECT_EQ(GetNumModels(), 2u);

  model1.reset();
  FlushService();
  EXPECT_EQ(GetNumModels(), 1u);

  model2.reset();
  FlushService();
  EXPECT_EQ(GetNumModels(), 1u);

  adaptation3.reset();
  FlushService();
  EXPECT_EQ(GetNumModels(), 0u);
}

TEST_F(OnDeviceModelServiceTest, Score) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("hi"), {});

  {
    base::test::TestFuture<float> future;
    session->Score("x", future.GetCallback());
    EXPECT_EQ(future.Get(), float('x'));
  }
  {
    base::test::TestFuture<float> future;
    session->Score("y", future.GetCallback());
    EXPECT_EQ(future.Get(), float('y'));
  }
}

TEST_F(OnDeviceModelServiceTest, ScoreTokens) {
  auto model = LoadModel();

  const std::vector<std::vector<std::string>> valid_batches = {
      {"z"},
      {"x", "y", "z"},
      std::vector<std::string>(mojom::kMaxScoreTokensBatchSize, "x"),
      {std::string(mojom::kMaxScoreTokensTotalBytes - 1, 'x'), "y"},
  };

  for (const auto& batch : valid_batches) {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeInput("hi"), {});

    base::test::TestFuture<const std::optional<std::vector<float>>&> future;
    session->ScoreTokens(batch, future.GetCallback());
    std::optional<std::vector<float>> scores = future.Take();
    ASSERT_TRUE(scores.has_value());
    ASSERT_EQ(scores->size(), batch.size());
    for (size_t i = 0; i < batch.size(); ++i) {
      EXPECT_EQ((*scores)[i], static_cast<float>(batch[i][0]));
    }

    // `ScoreTokens()` must leave `session`'s context unchanged.
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_THAT(response.responses(), ElementsAre("hi"));
  }
}

TEST_F(OnDeviceModelServiceTest, ScoreTokensRejectsInvalidBatches) {
  auto model = LoadModel();

  auto expect_bad_batch = [&](std::vector<std::string> batch,
                              std::string_view expected_error) {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeInput("hi"), {});

    mojo::test::BadMessageObserver bad_message_observer;
    session->ScoreTokens(std::move(batch), base::DoNothing());
    EXPECT_EQ(bad_message_observer.WaitForBadMessage(), expected_error);
  };

  expect_bad_batch({}, "ScoreTokens() batch size out of range");
  expect_bad_batch(
      std::vector<std::string>(mojom::kMaxScoreTokensBatchSize + 1, "x"),
      "ScoreTokens() batch size out of range");
  expect_bad_batch({"x", ""}, "ScoreTokens() text must not be empty");
  expect_bad_batch({std::string(mojom::kMaxScoreTokensTotalBytes, 'x'), "y"},
                   "ScoreTokens() total byte size exceeded");
}

// Exercises `ml::SessionImpl::ScoreTokens()` through `OnDeviceModelService`
// with a custom `ChromeMLAPI` whose `SessionScore` records and mutates session
// context, optionally holds `ChromeMLScoreFn` callbacks, and verifies all
// sessions and temporary clones are destroyed before `DestroyModel`.
class StatefulScoreChromeML {
 public:
  explicit StatefulScoreChromeML(bool hold_scores = false,
                                 bool hold_generate = false)
      : hold_scores_(hold_scores),
        hold_generate_(hold_generate),
        on_score_held_(base::BindPostTaskToCurrentDefault(
            held_scores_future_.GetCallback())),
        on_generate_held_(base::BindPostTaskToCurrentDefault(
            held_generate_future_.GetCallback())),
        on_model_destroyed_(base::BindPostTaskToCurrentDefault(
            model_destroyed_future_.GetCallback())) {
    CHECK_EQ(g_instance_, nullptr);
    g_instance_ = this;

    service_impl_ = std::make_unique<OnDeviceModelService>(
        service_.BindNewPipeAndPassReceiver(), GetChromeML());
  }

  StatefulScoreChromeML(const StatefulScoreChromeML&) = delete;
  StatefulScoreChromeML& operator=(const StatefulScoreChromeML&) = delete;

  ~StatefulScoreChromeML() {
    // Drop `service_` and `service_impl_` first so `OnDeviceModelExecutor`
    // posts `DestroySession` and `DestroyModel` to its background task runner,
    // then wait for `DestroyModel` before clearing `g_instance_`.
    service_.reset();
    service_impl_.reset();
    if (has_created_model() && !model_destroyed_future_.IsReady()) {
      EXPECT_TRUE(model_destroyed_future_.Wait());
    }
    g_instance_ = nullptr;
  }

  mojo::Remote<mojom::OnDeviceModel> LoadModel() {
    mojo::Remote<mojom::OnDeviceModel> remote;
    auto params = mojom::LoadModelParams::New();
    params->backend_type = ml::ModelBackendType::kGpuBackend;
    params->performance_hint = ml::ModelPerformanceHint::kHighestQuality;
    params->max_tokens = 8000;
    params->assets = ModelAssets::FromPath(base::FilePath());
    base::test::TestFuture<mojom::LoadModelResult> future;
    service_->LoadModel(std::move(params), remote.BindNewPipeAndPassReceiver(),
                        future.GetCallback());
    EXPECT_EQ(future.Get(), mojom::LoadModelResult::kSuccess);
    return remote;
  }

  size_t NumModels() const { return service_impl_->NumModelsForTesting(); }

  ChromeMLScoreFn TakeHeldScoreCallback() { return held_scores_future_.Take(); }

  ChromeMLExecutionOutputFn TakeHeldGenerateCallback() {
    return held_generate_future_.Take();
  }

  void PrepareZeroSessionsWaiter() {
    zero_sessions_future_.emplace();
    base::AutoLock auto_lock(lock_);
    on_zero_sessions_ = base::BindPostTaskToCurrentDefault(
        zero_sessions_future_->GetCallback());
  }

  bool WaitForZeroSessions() { return zero_sessions_future_->Wait(); }

  bool WaitForModelDestroyed() { return model_destroyed_future_.Wait(); }

  std::vector<std::string> scored_contexts() const {
    base::AutoLock auto_lock(lock_);
    return scored_contexts_;
  }

  size_t live_sessions() const {
    base::AutoLock auto_lock(lock_);
    return live_sessions_;
  }

  size_t max_live_sessions() const {
    base::AutoLock auto_lock(lock_);
    return max_live_sessions_;
  }

  bool model_destroyed() const {
    base::AutoLock auto_lock(lock_);
    return model_destroyed_;
  }

 private:
  static const ml::ChromeML& GetChromeML() {
    // `SessionAccessor::Canceler` requires `ChromeML` to have process-global
    // lifetime because `DestroyChromeMLCancel` may run on the background model
    // sequence after `DestroyModel`.
    static const ChromeMLAPI kApi = [] {
      ChromeMLAPI api = *fake_ml::GetFakeMlApi();
      api.SessionCreateModel = &SessionCreateModel;
      api.DestroyModel = &DestroyModel;
      api.CreateSession = &CreateSession;
      api.CloneSession = &CloneSession;
      api.DestroySession = &DestroySession;
      api.SessionScore = &SessionScore;
      api.SessionGenerate = &SessionGenerate;
      return api;
    }();
    static const base::NoDestructor<std::unique_ptr<ml::ChromeML>> kChromeML(
        ml::ChromeML::CreateForTesting(&kApi));
    return **kChromeML;
  }

  bool has_created_model() const {
    base::AutoLock auto_lock(lock_);
    return model_created_;
  }

  static ChromeMLModel SessionCreateModel(
      const ChromeMLModelDescriptor* descriptor,
      uintptr_t context,
      ChromeMLScheduleFn schedule) {
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      g_instance_->model_created_ = true;
    }
    return fake_ml::GetFakeMlApi()->SessionCreateModel(descriptor, context,
                                                       schedule);
  }

  static void DestroyModel(ChromeMLModel model) {
    base::OnceClosure on_destroyed;
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_EQ(g_instance_->live_sessions_, 0u);
      g_instance_->model_destroyed_ = true;
      on_destroyed = std::move(g_instance_->on_model_destroyed_);
    }
    fake_ml::GetFakeMlApi()->DestroyModel(model);
    if (on_destroyed) {
      std::move(on_destroyed).Run();
    }
  }

  static ChromeMLSession CreateSession(
      ChromeMLModel model,
      const ChromeMLAdaptationDescriptor* descriptor) {
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_FALSE(g_instance_->model_destroyed_);
      ++g_instance_->live_sessions_;
      g_instance_->max_live_sessions_ = std::max(
          g_instance_->max_live_sessions_, g_instance_->live_sessions_);
    }
    return fake_ml::GetFakeMlApi()->CreateSession(model, descriptor);
  }

  static ChromeMLSession CloneSession(ChromeMLSession session) {
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_FALSE(g_instance_->model_destroyed_);
      ++g_instance_->live_sessions_;
      g_instance_->max_live_sessions_ = std::max(
          g_instance_->max_live_sessions_, g_instance_->live_sessions_);
    }
    return fake_ml::GetFakeMlApi()->CloneSession(session);
  }

  static void DestroySession(ChromeMLSession session) {
    base::OnceClosure on_zero;
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_FALSE(g_instance_->model_destroyed_);
      --g_instance_->live_sessions_;
      if (g_instance_->live_sessions_ == 0u) {
        on_zero = std::move(g_instance_->on_zero_sessions_);
      }
    }
    fake_ml::GetFakeMlApi()->DestroySession(session);
    if (on_zero) {
      std::move(on_zero).Run();
    }
  }

  static void SessionScore(ChromeMLSession session,
                           const std::string& text,
                           const ChromeMLScoreFn& fn) {
    const ChromeMLAPI* base_api = fake_ml::GetFakeMlApi();
    std::string current_context;
    ChromeMLExecutionOutputFn output_fn =
        [&](const ChromeMLExecutionOutput* output) {
          if (output->text) {
            current_context += output->text;
          }
        };
    ChromeMLGenerateOptions gen_options{.output_fn = &output_fn};
    base_api->SessionGenerate(session, &gen_options, /*cancel=*/0);

    // Mutate `session`'s context in place to match real `ChromeML` scoring.
    ml::InputPiece piece(text);
    ChromeMLAppendOptions append_options{
        .input = &piece,
        .input_size = 1,
        .max_tokens = 8000,
    };
    base_api->SessionAppend(session, &append_options, /*cancel=*/0);

    bool hold = false;
    base::RepeatingCallback<void(ChromeMLScoreFn)> on_held;
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_FALSE(g_instance_->model_destroyed_);
      g_instance_->scored_contexts_.push_back(std::move(current_context));
      hold = g_instance_->hold_scores_;
      on_held = g_instance_->on_score_held_;
    }
    if (hold) {
      on_held.Run(fn);
      return;
    }
    base_api->SessionScore(session, text, fn);
  }

  static bool SessionGenerate(ChromeMLSession session,
                              const ChromeMLGenerateOptions* options,
                              ChromeMLCancel cancel) {
    bool hold = false;
    base::RepeatingCallback<void(ChromeMLExecutionOutputFn)> on_held;
    {
      base::AutoLock auto_lock(g_instance_->lock_);
      EXPECT_FALSE(g_instance_->model_destroyed_);
      hold = g_instance_->hold_generate_;
      on_held = g_instance_->on_generate_held_;
    }
    if (hold) {
      on_held.Run(*options->output_fn);
      return true;
    }
    return fake_ml::GetFakeMlApi()->SessionGenerate(session, options, cancel);
  }

  static inline StatefulScoreChromeML* g_instance_ = nullptr;

  const bool hold_scores_;
  const bool hold_generate_;
  base::test::RepeatingTestFuture<ChromeMLScoreFn> held_scores_future_;
  base::RepeatingCallback<void(ChromeMLScoreFn)> on_score_held_;
  base::test::RepeatingTestFuture<ChromeMLExecutionOutputFn>
      held_generate_future_;
  base::RepeatingCallback<void(ChromeMLExecutionOutputFn)> on_generate_held_;
  std::optional<base::test::TestFuture<void>> zero_sessions_future_;
  base::test::TestFuture<void> model_destroyed_future_;

  mutable base::Lock lock_;
  std::vector<std::string> scored_contexts_ GUARDED_BY(lock_);
  size_t live_sessions_ GUARDED_BY(lock_) = 0;
  size_t max_live_sessions_ GUARDED_BY(lock_) = 0;
  bool model_created_ GUARDED_BY(lock_) = false;
  bool model_destroyed_ GUARDED_BY(lock_) = false;
  base::OnceClosure on_zero_sessions_ GUARDED_BY(lock_);
  base::OnceClosure on_model_destroyed_ GUARDED_BY(lock_);

  mojo::Remote<mojom::OnDeviceModelService> service_;
  std::unique_ptr<OnDeviceModelService> service_impl_;
};

TEST_F(OnDeviceModelServiceTest, ScoreTokensIsolatesMutatingScoreCalls) {
  StatefulScoreChromeML helper;
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("init"), {});

  base::test::TestFuture<const std::optional<std::vector<float>>&> future;
  session->ScoreTokens({"A", "B", "C"}, future.GetCallback());
  std::optional<std::vector<float>> scores = future.Take();
  ASSERT_TRUE(scores.has_value());
  EXPECT_THAT(*scores,
              ElementsAre(static_cast<float>('A'), static_cast<float>('B'),
                          static_cast<float>('C')));

  // Every candidate saw the unmodified `"init"` context despite `SessionScore`
  // mutating its session, and at most 2 sessions (`session` + 1 active
  // candidate clone) were ever live simultaneously.
  EXPECT_THAT(helper.scored_contexts(), ElementsAre("init", "init", "init"));
  EXPECT_EQ(helper.max_live_sessions(), 2u);

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();
  EXPECT_THAT(response.responses(), ElementsAre("init"));
  EXPECT_EQ(helper.NumModels(), 1u);
}

TEST_F(OnDeviceModelServiceTest,
       ScoreTokensSessionDisconnectUnblocksModelQueue) {
  StatefulScoreChromeML helper(/*hold_scores=*/true);
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> scoring_session;
  model->StartSession(scoring_session.BindNewPipeAndPassReceiver(), nullptr);
  scoring_session->Append(MakeInput("first"), {});

  mojo::Remote<mojom::Session> queued_session;
  model->StartSession(queued_session.BindNewPipeAndPassReceiver(), nullptr);
  queued_session->Append(MakeInput("second"), {});

  scoring_session->ScoreTokens({"A", "B", "C"}, base::DoNothing());
  ChromeMLScoreFn held_fn = helper.TakeHeldScoreCallback();

  // Queue work on `queued_session` while `scoring_session` holds the running
  // task slot, then disconnect only `scoring_session`. Destroying `BatchScorer`
  // must release the completion closure so `queued_session` runs immediately,
  // and delivering the late `"A"` callback must not score `"B"` or `"C"`.
  TestResponseHolder queued_response;
  queued_session->Generate(mojom::GenerateOptions::New(),
                           queued_response.BindRemote());
  scoring_session.reset();
  queued_response.WaitForCompletion();
  EXPECT_THAT(queued_response.responses(), ElementsAre("second"));

  held_fn(static_cast<float>('A'));
  TestResponseHolder drain_response;
  queued_session->Generate(mojom::GenerateOptions::New(),
                           drain_response.BindRemote());
  drain_response.WaitForCompletion();
  EXPECT_THAT(helper.scored_contexts(), ElementsAre("first"));
}

TEST_F(OnDeviceModelServiceTest,
       ScoreTokensDroppedScoreCallbackReturnsNullAndUnblocksQueue) {
  StatefulScoreChromeML helper(/*hold_scores=*/true);
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> scoring_session;
  model->StartSession(scoring_session.BindNewPipeAndPassReceiver(), nullptr);
  scoring_session->Append(MakeInput("first"), {});

  mojo::Remote<mojom::Session> queued_session;
  model->StartSession(queued_session.BindNewPipeAndPassReceiver(), nullptr);
  queued_session->Append(MakeInput("second"), {});

  base::test::TestFuture<const std::optional<std::vector<float>>&> score_future;
  scoring_session->ScoreTokens({"A", "B"}, score_future.GetCallback());
  ChromeMLScoreFn held_fn = helper.TakeHeldScoreCallback();

  TestResponseHolder queued_response;
  queued_session->Generate(mojom::GenerateOptions::New(),
                           queued_response.BindRemote());

  // Dropping the backend's `Score()` callback without running it must resolve
  // `ScoreTokens()` with `std::nullopt` and unblock `queued_session`.
  held_fn = nullptr;
  EXPECT_EQ(score_future.Take(), std::nullopt);
  queued_response.WaitForCompletion();
  EXPECT_THAT(queued_response.responses(), ElementsAre("second"));
  EXPECT_THAT(helper.scored_contexts(), ElementsAre("first"));
}

TEST_F(OnDeviceModelServiceTest,
       ScoreTokensBadMessageImmediatelyReleasesBackendSession) {
  StatefulScoreChromeML helper;
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  AppendAndFlush(session, "init")->WaitForCompletion();
  ASSERT_EQ(helper.live_sessions(), 1u);
  helper.PrepareZeroSessionsWaiter();

  mojo::test::BadMessageObserver bad_message_observer;
  session->ScoreTokens({}, base::DoNothing());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "ScoreTokens() batch size out of range");
  ASSERT_TRUE(helper.WaitForZeroSessions());
  EXPECT_EQ(helper.live_sessions(), 0u);
  EXPECT_FALSE(helper.model_destroyed());
}

TEST_F(OnDeviceModelServiceTest,
       ScoreTokensReleasesClonesBeforeModelDestruction) {
  StatefulScoreChromeML helper(/*hold_scores=*/true);
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("init"), {});

  bool in_flight_called = false;
  bool queued_called = false;
  session->ScoreTokens(
      {"A", "B", "C"},
      base::BindLambdaForTesting([&](const std::optional<std::vector<float>>&) {
        in_flight_called = true;
      }));
  // Also queue a second batch so `pending_tasks_` holds an unstarted Mojo
  // response callback during model-driven teardown.
  session->ScoreTokens(
      {"D", "E"},
      base::BindLambdaForTesting([&](const std::optional<std::vector<float>>&) {
        queued_called = true;
      }));
  ChromeMLScoreFn held_fn = helper.TakeHeldScoreCallback();
  ASSERT_EQ(helper.live_sessions(), 2u);

  base::RunLoop session_disconnected_loop;
  session.set_disconnect_handler(session_disconnected_loop.QuitClosure());

  // Disconnect only `model` while `session` stays bound with both an in-flight
  // and a queued `ScoreTokens()` call. Tearing down `OnDeviceModelMojomImpl`
  // must close `session`, drop both callbacks without tripping Mojo's
  // uninvoked-callback check, and destroy `session` and all temporary
  // `BatchScorer` clones before `DestroyModel()` runs.
  model.reset();
  ASSERT_TRUE(helper.WaitForModelDestroyed());
  session_disconnected_loop.Run();
  EXPECT_TRUE(helper.model_destroyed());
  EXPECT_EQ(helper.live_sessions(), 0u);
  EXPECT_FALSE(in_flight_called);
  EXPECT_FALSE(queued_called);

  held_fn(static_cast<float>('A'));
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  EXPECT_THAT(helper.scored_contexts(), ElementsAre("init"));
  EXPECT_FALSE(in_flight_called);
  EXPECT_FALSE(queued_called);
}

TEST_F(OnDeviceModelServiceTest, GenerateDoesNotCloneBackendSession) {
  StatefulScoreChromeML helper;
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  AppendAndFlush(session, "hi")->WaitForCompletion();
  ASSERT_EQ(helper.live_sessions(), 1u);

  {
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
    EXPECT_TRUE(response.complete());
    EXPECT_THAT(response.responses(), ElementsAre("hi"));
  }

  // Closing the responder after completion must not close the session, and
  // neither Generate() call should clone the backend session.
  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.complete());
  EXPECT_EQ(helper.max_live_sessions(), 1u);
  EXPECT_EQ(helper.live_sessions(), 1u);
}

TEST_F(OnDeviceModelServiceTest, CancelledGenerateClosesSession) {
  StatefulScoreChromeML helper(/*hold_scores=*/false, /*hold_generate=*/true);
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  base::RunLoop session_disconnected_loop;
  session.set_disconnect_handler(session_disconnected_loop.QuitClosure());

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  ChromeMLExecutionOutputFn held_fn = helper.TakeHeldGenerateCallback();
  ASSERT_EQ(helper.live_sessions(), 1u);

  helper.PrepareZeroSessionsWaiter();
  response.Disconnect();
  session_disconnected_loop.Run();
  ASSERT_TRUE(helper.WaitForZeroSessions());
  EXPECT_EQ(helper.max_live_sessions(), 1u);
  EXPECT_FALSE(helper.model_destroyed());

  // Late model-thread output after cancellation must be safely ignored.
  ChromeMLExecutionOutput output{.status = ChromeMLExecutionStatus::kComplete};
  held_fn(&output);
  base::RunLoop flush_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
}

TEST_F(OnDeviceModelServiceTest, AppendWithTokens) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kSystem);
    pieces.push_back("hi");
    pieces.push_back(ml::Token::kEnd);
    session->Append(MakeInput(std::move(pieces)), {});
  }
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kModel);
    pieces.push_back("hello");
    pieces.push_back(ml::Token::kEnd);
    session->Append(MakeInput(std::move(pieces)), {});
  }
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back(ml::Token::kUser);
    pieces.push_back("bye");
    session->Append(MakeInput(std::move(pieces)), {});
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  }
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(),
              ElementsAre("System: hi End.", "Model: hello End.", "User: bye"));
}

TEST_F(OnDeviceModelServiceTest, AppendWithImages) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  auto params = mojom::SessionParams::New();
  params->capabilities.Put(CapabilityFlags::kImageInput);
  model->StartSession(session.BindNewPipeAndPassReceiver(), std::move(params));

  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back("cheddar");

    SkBitmap cheesy_bitmap;
    cheesy_bitmap.allocPixels(
        SkImageInfo::Make(7, 21, kRGBA_8888_SkColorType, kOpaque_SkAlphaType),
        0);
    cheesy_bitmap.eraseColor(SK_ColorYELLOW);
    pieces.push_back(cheesy_bitmap);

    pieces.push_back("cheese");

    session->Append(MakeInput(std::move(pieces)), {});
  }

  TestResponseHolder response;
  {
    std::vector<ml::InputPiece> pieces;
    pieces.push_back("bleu");

    SkBitmap moldy_cheese;
    moldy_cheese.allocPixels(
        SkImageInfo::Make(63, 42, kRGBA_8888_SkColorType, kOpaque_SkAlphaType),
        0);
    moldy_cheese.eraseColor(SK_ColorBLUE);
    pieces.push_back(moldy_cheese);

    pieces.push_back("cheese");

    session->Append(MakeInput(std::move(pieces)), {});
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();
  }

  EXPECT_THAT(response.responses(),
              ElementsAre("cheddar[Bitmap of size 7x21]cheese",
                          "bleu[Bitmap of size 63x42]cheese"));
}

TEST_F(OnDeviceModelServiceTest, GpuBlocked) {
  // The fake implementation of ChromeML always blocks GPU by default.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(ml::kOnDeviceModelAllowGpuForTesting);

  base::HistogramTester histogram_tester;
  mojo::Remote<mojom::OnDeviceModel> remote;
  auto params = mojom::LoadModelParams::New();
  params->backend_type = ml::ModelBackendType::kGpuBackend;
  params->max_tokens = 8000;
  params->assets = ModelAssets::FromPath(base::FilePath());
  base::test::TestFuture<mojom::LoadModelResult> future;
  service()->LoadModel(std::move(params), remote.BindNewPipeAndPassReceiver(),
                       future.GetCallback());
  EXPECT_EQ(future.Get(), mojom::LoadModelResult::kGpuBlocked);
  histogram_tester.ExpectUniqueSample("OnDeviceModel.LoadModelResult",
                                      OnDeviceModelLoadModelResult::kGpuBlocked,
                                      1);
  histogram_tester.ExpectTotalCount("OnDeviceModel.LoadModelDuration", 0);
}

TEST_F(OnDeviceModelServiceTest, CpuModel) {
  // The fake implementation of ChromeML always blocks GPU by default.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(ml::kOnDeviceModelAllowGpuForTesting);

  auto model = LoadModel(ml::ModelBackendType::kCpuBackend);
  EXPECT_THAT(GetResponses(*model, "foo"), ElementsAre("CPU backend", "foo"));
}

TEST_F(OnDeviceModelServiceTest, PerformanceHint) {
  auto model = LoadModel(ml::ModelBackendType::kGpuBackend,
                         ml::ModelPerformanceHint::kFastestInference);
  EXPECT_THAT(GetResponses(*model, "foo"),
              ElementsAre("Fastest inference", "foo"));
}

TEST_F(OnDeviceModelServiceTest, Capabilities) {
  auto expect_capabilities = [&](const std::string& data,
                                 const Capabilities& expected) {
    FakeFile file(data);
    ModelFile model_file(file.Open());
    base::test::TestFuture<const Capabilities&> future;
    service()->GetCapabilities(std::move(model_file), future.GetCallback());
    EXPECT_EQ(expected, future.Take());
  };
  expect_capabilities("none", {});
  expect_capabilities("image", {CapabilityFlags::kImageInput});
  expect_capabilities("audio", {CapabilityFlags::kAudioInput});
  expect_capabilities("image audio", {CapabilityFlags::kImageInput,
                                      CapabilityFlags::kAudioInput});
}

TEST_F(OnDeviceModelServiceTest, CapabilitiesFromFilePath) {
  auto expect_capabilities = [&](const std::string& data,
                                 const Capabilities& expected) {
    FakeFile file(data);
    ModelFile model_file(file.Path());
    base::test::TestFuture<const Capabilities&> future;
    service()->GetCapabilities(std::move(model_file), future.GetCallback());
    EXPECT_EQ(expected, future.Take());
  };
  expect_capabilities("none", {});
  expect_capabilities("image", {CapabilityFlags::kImageInput});
  expect_capabilities("audio", {CapabilityFlags::kAudioInput});
  expect_capabilities("image audio", {CapabilityFlags::kImageInput,
                                      CapabilityFlags::kAudioInput});
}

TEST_F(OnDeviceModelServiceTest, SetPriority) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> background;
  model->StartSession(background.BindNewPipeAndPassReceiver(), nullptr);
  background->SetPriority(mojom::Priority::kBackground);

  mojo::Remote<mojom::Session> foreground;
  model->StartSession(foreground.BindNewPipeAndPassReceiver(), nullptr);

  base::HistogramTester histogram_tester;

  ForceQueueing(true);
  auto bg_waiter = AppendAndFlush(background, "bg");
  auto fg_waiter = AppendAndFlush(foreground, "fg");

  constexpr char kForegroundHistogram[] = "OnDeviceModel.QueueTime.Foreground";
  constexpr char kBackgroundHistogram[] = "OnDeviceModel.QueueTime.Background";
  histogram_tester.ExpectTotalCount(kForegroundHistogram, 0);
  histogram_tester.ExpectTotalCount(kBackgroundHistogram, 0);
  ForceQueueing(false);

  fg_waiter->WaitForCompletion();
  EXPECT_FALSE(bg_waiter->IsComplete());
  histogram_tester.ExpectTotalCount(kForegroundHistogram, 1);
  histogram_tester.ExpectTotalCount(kBackgroundHistogram, 0);

  ForceQueueing(true);

  // Add another call to fg client, should jump ahead of bg again.
  fg_waiter = AppendAndFlush(foreground, "fg");
  ForceQueueing(false);

  fg_waiter->WaitForCompletion();
  EXPECT_FALSE(bg_waiter->IsComplete());
  histogram_tester.ExpectTotalCount(kForegroundHistogram, 2);
  histogram_tester.ExpectTotalCount(kBackgroundHistogram, 0);

  bg_waiter->WaitForCompletion();
  histogram_tester.ExpectTotalCount(kForegroundHistogram, 2);
  histogram_tester.ExpectTotalCount(kBackgroundHistogram, 1);
}

TEST_F(OnDeviceModelServiceTest, SetPriorityAfterQueue) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> background;
  model->StartSession(background.BindNewPipeAndPassReceiver(), nullptr);

  mojo::Remote<mojom::Session> foreground;
  model->StartSession(foreground.BindNewPipeAndPassReceiver(), nullptr);

  ForceQueueing(true);
  auto bg_waiter = AppendAndFlush(background, "bg");
  auto fg_waiter = AppendAndFlush(foreground, "fg");

  background->SetPriority(mojom::Priority::kBackground);
  background.FlushForTesting();
  ForceQueueing(false);

  fg_waiter->WaitForCompletion();
  EXPECT_FALSE(bg_waiter->IsComplete());
  bg_waiter->WaitForCompletion();
}

TEST_F(OnDeviceModelServiceTest, SetPriorityBackToForeground) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> background;
  model->StartSession(background.BindNewPipeAndPassReceiver(), nullptr);
  background->SetPriority(mojom::Priority::kBackground);

  mojo::Remote<mojom::Session> foreground;
  model->StartSession(foreground.BindNewPipeAndPassReceiver(), nullptr);

  ForceQueueing(true);

  auto bg_waiter = AppendAndFlush(background, "bg");
  auto fg_waiter = AppendAndFlush(foreground, "fg");

  ForceQueueing(false);
  fg_waiter->WaitForCompletion();
  EXPECT_FALSE(bg_waiter->IsComplete());

  ForceQueueing(true);

  fg_waiter = AppendAndFlush(foreground, "fg");

  background->SetPriority(mojom::Priority::kForeground);
  background.FlushForTesting();

  ForceQueueing(false);
  bg_waiter->WaitForCompletion();

  EXPECT_FALSE(fg_waiter->IsComplete());
  fg_waiter->WaitForCompletion();
}

TEST_F(OnDeviceModelServiceTest, SetPriorityMultipleSessions) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> background1;
  model->StartSession(background1.BindNewPipeAndPassReceiver(), nullptr);
  background1->SetPriority(mojom::Priority::kBackground);

  mojo::Remote<mojom::Session> background2;
  model->StartSession(background2.BindNewPipeAndPassReceiver(), nullptr);
  background2->SetPriority(mojom::Priority::kBackground);

  mojo::Remote<mojom::Session> foreground1;
  model->StartSession(foreground1.BindNewPipeAndPassReceiver(), nullptr);

  mojo::Remote<mojom::Session> foreground2;
  model->StartSession(foreground2.BindNewPipeAndPassReceiver(), nullptr);

  std::set<ContextClientWaiter*> all;
  auto append = [&](mojo::Remote<mojom::Session>& session) {
    std::unique_ptr<ContextClientWaiter> waiter = AppendAndFlush(session, "in");
    all.insert(waiter.get());
    return waiter;
  };
  ForceQueueing(true);
  auto bg1_waiter1 = append(background1);
  auto bg2_waiter1 = append(background2);
  auto fg1_waiter1 = append(foreground1);
  auto fg2_waiter1 = append(foreground2);
  auto fg1_waiter2 = append(foreground1);
  auto bg2_waiter2 = append(background2);
  auto fg2_waiter2 = append(foreground2);
  auto bg1_waiter2 = append(background1);
  ForceQueueing(false);

  auto wait_for_next = [&](ContextClientWaiter* next) {
    next->WaitForCompletion();
    all.erase(next);
    for (auto* waiter : all) {
      EXPECT_FALSE(waiter->IsComplete());
    }
  };
  wait_for_next(fg1_waiter1.get());

  // Add another item, should be added at the end of fg items.
  ForceQueueing(true);
  fg1_waiter1 = append(foreground1);
  ForceQueueing(false);

  wait_for_next(fg2_waiter1.get());
  wait_for_next(fg1_waiter2.get());
  wait_for_next(fg2_waiter2.get());
  wait_for_next(fg1_waiter1.get());
  wait_for_next(bg1_waiter1.get());

  // Add a few fg and bg items, fg should run immediately, bg should run last.
  ForceQueueing(true);
  bg1_waiter1 = append(background1);
  fg1_waiter1 = append(foreground1);
  fg2_waiter1 = append(foreground2);
  ForceQueueing(false);

  wait_for_next(fg1_waiter1.get());
  wait_for_next(fg2_waiter1.get());
  wait_for_next(bg2_waiter1.get());
  wait_for_next(bg2_waiter2.get());
  wait_for_next(bg1_waiter2.get());

  // Add another bg item, but bump priority to fg, should run immediately.
  ForceQueueing(true);
  bg2_waiter1 = append(background2);
  background2->SetPriority(mojom::Priority::kForeground);
  background2.FlushForTesting();
  ForceQueueing(false);

  wait_for_next(bg2_waiter1.get());
  wait_for_next(bg1_waiter1.get());
}

TEST_F(OnDeviceModelServiceTest, SetPriorityCloneInherits) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> background;
  model->StartSession(background.BindNewPipeAndPassReceiver(), nullptr);
  background->SetPriority(mojom::Priority::kBackground);

  mojo::Remote<mojom::Session> foreground;
  model->StartSession(foreground.BindNewPipeAndPassReceiver(), nullptr);

  mojo::Remote<mojom::Session> clone;
  background->Clone(clone.BindNewPipeAndPassReceiver());
  background.FlushForTesting();

  ForceQueueing(true);
  auto bg_waiter = AppendAndFlush(background, "bg");
  auto clone_waiter = AppendAndFlush(clone, "clone");
  auto fg_waiter = AppendAndFlush(foreground, "fg");
  ForceQueueing(false);

  fg_waiter->WaitForCompletion();
  EXPECT_FALSE(bg_waiter->IsComplete());
  EXPECT_FALSE(clone_waiter->IsComplete());

  bg_waiter->WaitForCompletion();
  EXPECT_FALSE(clone_waiter->IsComplete());

  clone_waiter->WaitForCompletion();
}

TEST_F(OnDeviceModelServiceTest, ToolCallsNotGeneratedWithoutDeclarations) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  // Append without tool declarations hint.
  session->Append(MakeInput("some input"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  // Should complete normally without tool calls.
  EXPECT_FALSE(response.has_tool_calls());
  EXPECT_TRUE(response.complete());
}

TEST_F(OnDeviceModelServiceTest, ToolDeclarationAndCallGeneration) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);
  session->Append(MakeInput({ml::Token::kUser, "What is the weather?"}), {});

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  // Verify the fake echoed back tool declarations from the system prompt.
  EXPECT_THAT(response.responses(),
              testing::Contains(testing::HasSubstr(base::StrCat(
                  {fake_ml::kToolDeclPrefix, fake_ml::kFakeToolName, "]"}))));
  ASSERT_TRUE(response.has_tool_calls());
  ASSERT_EQ(response.tool_calls().size(), 1u);
  EXPECT_EQ(response.tool_calls()[0]->call_id, fake_ml::kFakeToolCallId);
  EXPECT_EQ(response.tool_calls()[0]->name, fake_ml::kFakeToolName);
}

TEST_F(OnDeviceModelServiceTest, ToolResponseProcessing) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);
  session->Append(MakeInput({ml::Token::kUser, "Please use the test tool"}),
                  {});

  // First generation triggers tool calls and completes.
  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  ASSERT_TRUE(response.has_tool_calls());

  // Send tool responses back via Append.
  ml::ToolResponse tool_resp;
  tool_resp.call_id = fake_ml::kFakeToolCallId;
  tool_resp.name = fake_ml::kFakeToolName;
  tool_resp.result_json = R"({"output":"42"})";
  session->Append(MakeInput({ml::Token::kToolResponse, std::move(tool_resp),
                             ml::Token::kEnd}),
                  {});

  // Second generation incorporates tool response context.
  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();

  EXPECT_TRUE(response2.complete());
  EXPECT_THAT(response2.responses(),
              testing::Contains(testing::HasSubstr(base::StrCat(
                  {fake_ml::kToolRespPrefix, fake_ml::kFakeToolName, "="}))));
}

TEST_F(OnDeviceModelServiceTest, ToolCallInputProcessing) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(
      MakeInput({ml::Token::kModel, MakeToolCall(), ml::Token::kEnd}), {});

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  EXPECT_THAT(
      response.responses(),
      testing::Contains(testing::HasSubstr(base::StrCat(
          {fake_ml::kToolCallPrefix, fake_ml::kFakeToolCallId, ":",
           fake_ml::kFakeToolName, R"(={"location":{"city":"Paris"}}])"}))));
}

TEST_F(OnDeviceModelServiceTest, ToolCallInputSizeInTokens) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  base::test::TestFuture<uint32_t> future;
  session->GetSizeInTokens(
      MakeMojomInput(std::vector<ml::InputPiece>{MakeToolCall("{}")}),
      future.GetCallback());

  EXPECT_EQ(future.Get(),
            base::StrCat({fake_ml::kToolCallPrefix, fake_ml::kFakeToolCallId,
                          ":", fake_ml::kFakeToolName, "={}]"})
                .size());
}

TEST_F(OnDeviceModelServiceTest, ToolDeclarationInputSizeInTokens) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  base::test::TestFuture<uint32_t> future;
  session->GetSizeInTokens(
      MakeMojomInput(std::vector<ml::InputPiece>{MakeToolDeclaration()}),
      future.GetCallback());

  EXPECT_EQ(future.Get(), base::StrCat({fake_ml::kToolDeclPrefix,
                                        fake_ml::kFakeToolName, "]"})
                              .size());
}

TEST_F(OnDeviceModelServiceTest, ToolResponseInputSizeInTokens) {
  auto model = LoadModel();

  constexpr std::string_view kResultJson = R"({"output":"42"})";
  ml::ToolResponse tool_response;
  tool_response.call_id = fake_ml::kFakeToolCallId;
  tool_response.name = fake_ml::kFakeToolName;
  tool_response.result_json = kResultJson;

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  base::test::TestFuture<uint32_t> future;
  session->GetSizeInTokens(
      MakeMojomInput(std::vector<ml::InputPiece>{std::move(tool_response)}),
      future.GetCallback());

  EXPECT_EQ(future.Get(),
            base::StrCat({fake_ml::kToolRespPrefix, fake_ml::kFakeToolName, "=",
                          kResultJson, "]"})
                .size());
}

TEST_F(OnDeviceModelServiceTest, ToolCallInputPreservedInClone) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  auto append_waiter = std::make_unique<ContextClientWaiter>();
  session->Append(
      MakeInput({ml::Token::kModel, MakeToolCall(), ml::Token::kEnd}),
      append_waiter->BindRemote());
  append_waiter->WaitForCompletion();

  mojo::Remote<mojom::Session> cloned;
  session->Clone(cloned.BindNewPipeAndPassReceiver());
  TestResponseHolder response;
  cloned->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  EXPECT_THAT(
      response.responses(),
      testing::Contains(testing::HasSubstr(base::StrCat(
          {fake_ml::kToolCallPrefix, fake_ml::kFakeToolCallId, ":",
           fake_ml::kFakeToolName, R"(={"location":{"city":"Paris"}}])"}))));
}

TEST_F(OnDeviceModelServiceTest, InvalidToolResponseReportsBadMessageOnAppend) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  mojo::test::BadMessageObserver observer;
  session->Append(MakeAppendOptions(MakeInvalidToolResponseInputPiece()), {});

  EXPECT_EQ(observer.WaitForBadMessage(),
            "SessionAccessor::AppendInternal: failed to convert input");
}

TEST_F(OnDeviceModelServiceTest,
       InvalidToolResponseReportsBadMessageOnSizeInTokens) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  mojo::test::BadMessageObserver observer;
  session->GetSizeInTokens(MakeMojomInput(MakeInvalidToolResponseInputPiece()),
                           base::DoNothing());

  EXPECT_EQ(observer.WaitForBadMessage(),
            "SessionAccessor::SizeInTokensInternal: failed to convert input");
}

TEST_F(OnDeviceModelServiceTest, AppendRejectsInvalidToolDeclarations) {
  auto model = LoadModel();

  auto expect_bad_append = [&](mojom::InputPtr input,
                               std::string_view expected_substr) {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    mojo::test::BadMessageObserver observer;
    ContextClientWaiter client;
    auto options = mojom::AppendOptions::New();
    options->input = std::move(input);
    session->Append(std::move(options), client.BindRemote());

    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::AllOf(testing::StartsWith("Append(): "),
                               testing::HasSubstr(expected_substr)));
    EXPECT_TRUE(client.WaitForDisconnect());
    EXPECT_FALSE(client.IsComplete());
  };

  // Invalid tool names (disallowed characters, control token, empty, length).
  expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece("bad tool")),
                    "Tool name must match");
  expect_bad_append(
      MakeMojomInput(MakeMojomToolDeclarationPiece("<|tool_call|>")),
      "Tool name must match");
  expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece("")),
                    "Tool name must not be empty");
  expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece(
                        std::string(kMaxToolNameLength + 1, 'a'))),
                    "Tool name exceeds maximum length");

  // Duplicate tool names within one Append().
  {
    auto input = mojom::Input::New();
    input->pieces.push_back(MakeMojomToolDeclarationPiece("dup_tool"));
    input->pieces.push_back(MakeMojomToolDeclarationPiece("dup_tool"));
    expect_bad_append(std::move(input), "Duplicate tool name: 'dup_tool'");
  }

  // Oversized description.
  expect_bad_append(
      MakeMojomInput(MakeMojomToolDeclarationPiece(
          "valid_tool", std::string(kMaxToolDescriptionLength + 1, 'd'))),
      "Tool description exceeds maximum length");

  // Too many tools in one Append().
  {
    auto input = mojom::Input::New();
    for (size_t i = 0; i <= kMaxToolCount; ++i) {
      input->pieces.push_back(MakeMojomToolDeclarationPiece(
          base::StrCat({"tool_", base::NumberToString(i)})));
    }
    expect_bad_append(std::move(input), "Tool count exceeds maximum");
  }

  // Excessive schema nesting depth.
  {
    base::DictValue deep_schema;
    for (size_t i = 0; i < kMaxToolSchemaDepth + 1; ++i) {
      base::DictValue wrapper;
      wrapper.Set("nested", std::move(deep_schema));
      deep_schema = std::move(wrapper);
    }
    expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece(
                          "deep_tool", "desc", std::move(deep_schema))),
                      "exceeds maximum nesting depth");
  }

  // Invalid property name in `properties`.
  {
    base::DictValue props;
    props.Set("bad prop", base::DictValue());
    base::DictValue schema;
    schema.Set("properties", std::move(props));
    expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece(
                          "prop_tool", "desc", std::move(schema))),
                      "Tool property name must match");
  }

  // Cumulative property budget exceeded across multiple tools in one Append().
  {
    auto input = mojom::Input::New();
    const size_t tools_needed =
        (kMaxToolSchemaTotalProperties / kMaxToolSchemaPropertiesPerObject) + 1;
    for (size_t t = 0; t < tools_needed; ++t) {
      base::DictValue props;
      for (size_t p = 0; p < kMaxToolSchemaPropertiesPerObject; ++p) {
        props.Set(base::StrCat({"p", base::NumberToString(p)}),
                  base::DictValue());
      }
      base::DictValue schema;
      schema.Set("properties", std::move(props));
      input->pieces.push_back(MakeMojomToolDeclarationPiece(
          base::StrCat({"tool_", base::NumberToString(t)}), "desc",
          std::move(schema)));
    }
    expect_bad_append(std::move(input),
                      "Total tool input schema properties across session");
  }

  // Enum array exceeding maximum length.
  {
    base::ListValue enum_values;
    for (size_t i = 0; i <= kMaxToolSchemaEnumValues; ++i) {
      enum_values.Append("a");
    }
    base::DictValue schema;
    schema.Set("enum", std::move(enum_values));
    expect_bad_append(MakeMojomInput(MakeMojomToolDeclarationPiece(
                          "enum_tool", "desc", std::move(schema))),
                      "'enum' array exceeds maximum length");
  }

  // Rejecting bad sessions must leave the model usable for other sessions.
  EXPECT_THAT(GetResponses(*model, "still_alive"), ElementsAre("still_alive"));
}

TEST_F(OnDeviceModelServiceTest,
       GetSizeInTokensRejectsInvalidToolDeclarations) {
  auto model = LoadModel();

  auto expect_bad_size_in_tokens = [&](mojom::InputPtr input,
                                       std::string_view expected_substr) {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    mojo::test::BadMessageObserver observer;
    session->GetSizeInTokens(std::move(input), base::DoNothing());

    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::AllOf(testing::StartsWith("GetSizeInTokens(): "),
                               testing::HasSubstr(expected_substr)));
  };

  expect_bad_size_in_tokens(
      MakeMojomInput(MakeMojomToolDeclarationPiece("bad tool")),
      "Tool name must match");

  {
    auto input = mojom::Input::New();
    input->pieces.push_back(MakeMojomToolDeclarationPiece("dup_tool"));
    input->pieces.push_back(MakeMojomToolDeclarationPiece("dup_tool"));
    expect_bad_size_in_tokens(std::move(input),
                              "Duplicate tool name: 'dup_tool'");
  }

  {
    base::DictValue deep_schema;
    for (size_t i = 0; i < kMaxToolSchemaDepth + 1; ++i) {
      base::DictValue wrapper;
      wrapper.Set("nested", std::move(deep_schema));
      deep_schema = std::move(wrapper);
    }
    expect_bad_size_in_tokens(MakeMojomInput(MakeMojomToolDeclarationPiece(
                                  "deep_tool", "desc", std::move(deep_schema))),
                              "exceeds maximum nesting depth");
  }

  EXPECT_THAT(GetResponses(*model, "still_alive"), ElementsAre("still_alive"));
}

TEST_F(OnDeviceModelServiceTest,
       GetSizeInTokensThenAppendWithSameToolDeclarationSucceeds) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  // Measuring token size with a tool declaration and then appending the same
  // tool declaration on the same session must succeed because
  // `GetSizeInTokens()` uses a throwaway per-call validator.
  base::test::TestFuture<uint32_t> size_future;
  session->GetSizeInTokens(
      MakeMojomInput(std::vector<ml::InputPiece>{MakeToolDeclaration()}),
      size_future.GetCallback());
  EXPECT_EQ(size_future.Get(), base::StrCat({fake_ml::kToolDeclPrefix,
                                             fake_ml::kFakeToolName, "]"})
                                   .size());

  session->Append(MakeInput({ml::Token::kSystem, MakeToolDeclaration(),
                             "Tools could be used.", ml::Token::kEnd}),
                  {});
  session->Append(MakeInput({ml::Token::kUser, "Use tool"}), {});

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();
  EXPECT_TRUE(response.complete());
  ASSERT_TRUE(response.has_tool_calls());
  EXPECT_EQ(response.tool_calls()[0]->name, fake_ml::kFakeToolName);
}

TEST_F(OnDeviceModelServiceTest, AppendEnforcesToolLimitsAcrossCalls) {
  auto model = LoadModel();

  // Re-declaring the same tool name in a later Append() is rejected.
  {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("dup")),
                    {});

    mojo::test::BadMessageObserver observer;
    session->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("dup")),
                    {});
    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::AllOf(testing::StartsWith("Append(): "),
                               testing::HasSubstr("Duplicate tool name")));
  }

  // Splitting more than `kMaxToolCount` tools across Append() calls fails.
  {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    auto first_input = mojom::Input::New();
    for (size_t i = 0; i < kMaxToolCount; ++i) {
      first_input->pieces.push_back(MakeMojomToolDeclarationPiece(
          base::StrCat({"tool_", base::NumberToString(i)})));
    }
    auto first_options = mojom::AppendOptions::New();
    first_options->input = std::move(first_input);
    session->Append(std::move(first_options), {});

    mojo::test::BadMessageObserver observer;
    session->Append(
        MakeAppendOptions(MakeMojomToolDeclarationPiece("one_too_many")), {});
    EXPECT_THAT(
        observer.WaitForBadMessage(),
        testing::AllOf(testing::StartsWith("Append(): "),
                       testing::HasSubstr("Tool count exceeds maximum")));
  }

  // Cumulative property budget is tracked across Append() calls.
  {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    const size_t full_tools =
        kMaxToolSchemaTotalProperties / kMaxToolSchemaPropertiesPerObject;
    auto make_tool_with_props = [](size_t index, size_t count) {
      base::DictValue props;
      for (size_t p = 0; p < count; ++p) {
        props.Set(base::StrCat({"p", base::NumberToString(p)}),
                  base::DictValue());
      }
      base::DictValue schema;
      schema.Set("properties", std::move(props));
      return MakeAppendOptions(MakeMojomToolDeclarationPiece(
          base::StrCat({"tool_", base::NumberToString(index)}), "desc",
          std::move(schema)));
    };
    for (size_t t = 0; t < full_tools; ++t) {
      session->Append(
          make_tool_with_props(t, kMaxToolSchemaPropertiesPerObject), {});
    }

    mojo::test::BadMessageObserver observer;
    session->Append(
        make_tool_with_props(full_tools, kMaxToolSchemaPropertiesPerObject),
        {});
    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::AllOf(
                    testing::StartsWith("Append(): "),
                    testing::HasSubstr(
                        "Total tool input schema properties across session")));
  }
}

TEST_F(OnDeviceModelServiceTest, CloneInheritsToolDeclarationValidatorState) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  ForceQueueing(true);
  session->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("tool_a")),
                  {});

  mojo::Remote<mojom::Session> cloned;
  session->Clone(cloned.BindNewPipeAndPassReceiver());

  // Appending `tool_b` after `Clone()` must not leak into `cloned`'s snapshot.
  session->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("tool_b")),
                  {});
  session.FlushForTesting();
  ForceQueueing(false);

  auto ok_client = std::make_unique<ContextClientWaiter>();
  cloned->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("tool_b")),
                 ok_client->BindRemote());
  ok_client->WaitForCompletion();

  // `tool_a` was appended before `Clone()`, so re-declaring it on `cloned`
  // must be rejected.
  mojo::test::BadMessageObserver observer;
  cloned->Append(MakeAppendOptions(MakeMojomToolDeclarationPiece("tool_a")),
                 {});
  EXPECT_THAT(observer.WaitForBadMessage(),
              testing::AllOf(testing::StartsWith("Append(): "),
                             testing::HasSubstr("Duplicate tool name")));
}

TEST_F(OnDeviceModelServiceTest,
       InvalidToolDeclarationBadMessageImmediatelyReleasesBackendSession) {
  StatefulScoreChromeML helper;
  mojo::Remote<mojom::OnDeviceModel> model = helper.LoadModel();

  // Verify Append() releases the backend session immediately on bad message.
  {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    AppendAndFlush(session, "init")->WaitForCompletion();
    ASSERT_EQ(helper.live_sessions(), 1u);
    helper.PrepareZeroSessionsWaiter();

    mojo::test::BadMessageObserver observer;
    session->Append(
        MakeAppendOptions(MakeMojomToolDeclarationPiece("bad tool")), {});
    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::StartsWith("Append(): "));
    ASSERT_TRUE(helper.WaitForZeroSessions());
    EXPECT_EQ(helper.live_sessions(), 0u);
    EXPECT_FALSE(helper.model_destroyed());
  }

  // Verify GetSizeInTokens() releases the backend session immediately too.
  {
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    AppendAndFlush(session, "init")->WaitForCompletion();
    ASSERT_EQ(helper.live_sessions(), 1u);
    helper.PrepareZeroSessionsWaiter();

    mojo::test::BadMessageObserver observer;
    session->GetSizeInTokens(
        MakeMojomInput(MakeMojomToolDeclarationPiece("bad tool")),
        base::DoNothing());
    EXPECT_THAT(observer.WaitForBadMessage(),
                testing::StartsWith("GetSizeInTokens(): "));
    ASSERT_TRUE(helper.WaitForZeroSessions());
    EXPECT_EQ(helper.live_sessions(), 0u);
    EXPECT_FALSE(helper.model_destroyed());
  }
}

TEST_F(OnDeviceModelServiceTest, AppendFailureClosesContextClient) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  ml::ToolDeclaration invalid_tool = MakeToolDeclaration();
  invalid_tool.name = fake_ml::kFakeInvalidToolName;
  ContextClientWaiter client;
  session->Append(
      MakeInput({ml::Token::kSystem, invalid_tool, ml::Token::kEnd}),
      client.BindRemote());

  // The client isn't told that the input was processed.
  EXPECT_TRUE(client.WaitForDisconnect());
  EXPECT_FALSE(client.IsComplete());

  // The failed request doesn't block the ones after it.
  EXPECT_THAT(GetResponses(*model, "bar"), ElementsAre("bar"));
}

TEST_F(OnDeviceModelServiceTest,
       AppendFailureDoesNotClearAwaitingToolResponses) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);
  session->Append(MakeInput({ml::Token::kUser, "Please use the test tool"}),
                  {});

  TestResponseHolder response1;
  session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
  response1.WaitForCompletion();
  EXPECT_TRUE(response1.complete());
  ASSERT_TRUE(response1.has_tool_calls());

  // Append a tool response in a request that fails; awaiting_tool_responses_
  // must remain set so the next Generate() is still rejected.
  ml::ToolResponse tool_resp;
  tool_resp.call_id = fake_ml::kFakeToolCallId;
  tool_resp.name = fake_ml::kFakeToolName;
  tool_resp.result_json = R"({"output":"42"})";
  ml::ToolDeclaration invalid_tool = MakeToolDeclaration();
  invalid_tool.name = fake_ml::kFakeInvalidToolName;
  ContextClientWaiter client;
  session->Append(MakeInput({ml::Token::kToolResponse, std::move(tool_resp),
                             invalid_tool, ml::Token::kEnd}),
                  client.BindRemote());
  EXPECT_TRUE(client.WaitForDisconnect());
  EXPECT_FALSE(client.IsComplete());

  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.disconnected());
  EXPECT_FALSE(response2.complete());
}

TEST_F(OnDeviceModelServiceTest, ToolDeclarationsIgnoredOutsideSystemPrompt) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  // Tool declarations outside the system prompt.
  session->Append(MakeInput({ml::Token::kUser, "Please help me. ",
                             MakeToolDeclaration(), ml::Token::kEnd}),
                  {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_FALSE(response.has_tool_calls());
  EXPECT_TRUE(response.complete());
}

TEST_F(OnDeviceModelServiceTest, ToolCallsWithClonedSession) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  // Clone the session.
  mojo::Remote<mojom::Session> cloned;
  session->Clone(cloned.BindNewPipeAndPassReceiver());

  // Generate on the cloned session.
  TestResponseHolder response;
  cloned->Append(MakeInput({ml::Token::kUser, "Calculate 2+2"}), {});
  cloned->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  // Cloned session should still generate tool calls.
  EXPECT_TRUE(response.complete());
  ASSERT_TRUE(response.has_tool_calls());
  ASSERT_EQ(response.tool_calls().size(), 1u);
  EXPECT_EQ(response.tool_calls()[0]->call_id, fake_ml::kFakeToolCallId);
  EXPECT_EQ(response.tool_calls()[0]->name, fake_ml::kFakeToolName);
}

TEST_F(OnDeviceModelServiceTest, GenerateRejectedWhileAwaitingToolResponses) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);
  session->Append(MakeInput({ml::Token::kUser, "Please use the test tool"}),
                  {});

  // First generation triggers tool calls.
  TestResponseHolder response1;
  session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
  response1.WaitForCompletion();
  EXPECT_TRUE(response1.complete());
  ASSERT_TRUE(response1.has_tool_calls());

  // Second generation without tool response should be rejected by closing
  // the responder pipe.
  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.disconnected());
  EXPECT_FALSE(response2.complete());

  // After providing tool responses, generation should succeed again.
  ml::ToolResponse tool_resp;
  tool_resp.call_id = fake_ml::kFakeToolCallId;
  tool_resp.name = fake_ml::kFakeToolName;
  tool_resp.result_json = R"({"output":"42"})";
  session->Append(MakeInput({ml::Token::kToolResponse, std::move(tool_resp),
                             ml::Token::kEnd}),
                  {});

  TestResponseHolder response3;
  session->Generate(mojom::GenerateOptions::New(), response3.BindRemote());
  response3.WaitForCompletion();
  EXPECT_TRUE(response3.complete());
  EXPECT_THAT(response3.responses(),
              testing::Contains(testing::HasSubstr(base::StrCat(
                  {fake_ml::kToolRespPrefix, fake_ml::kFakeToolName, "="}))));
}

TEST_F(OnDeviceModelServiceTest, RejectMalformedToolCallFields) {
  auto model = LoadModel();

  const fake_ml::FakeToolCall kInvalidCalls[] = {
      fake_ml::FakeToolCall("call_bad_json", fake_ml::kFakeToolName,
                            "not json"),
      fake_ml::FakeToolCall("call_non_dict_json", fake_ml::kFakeToolName,
                            "[1, 2]"),
  };

  for (const auto& invalid_call : kInvalidCalls) {
    SCOPED_TRACE(invalid_call.call_id + ":" + invalid_call.name + ":" +
                 invalid_call.arguments_json);
    mojo::Remote<mojom::Session> session;
    SetupToolSession(*model, session);
    fake_ml::ScopedFakeToolCalls override({{invalid_call}});
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_TRUE(response.disconnected());
    EXPECT_EQ(response.error(), mojom::GenerateError::kUnknown);
    EXPECT_FALSE(response.complete());
    EXPECT_FALSE(response.has_tool_calls());
  }
}

TEST_F(OnDeviceModelServiceTest, RejectDuplicateToolCallIdInBatch) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  fake_ml::ScopedFakeToolCalls override({{
      fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName),
      fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName),
  }});
  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.disconnected());
  EXPECT_EQ(response.error(), mojom::GenerateError::kUnknown);
  EXPECT_FALSE(response.complete());
  EXPECT_FALSE(response.has_tool_calls());
}

TEST_F(OnDeviceModelServiceTest, RejectDuplicateToolCallIdAcrossCallbacks) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);
  mojo::Remote<mojom::Session> retry_session;
  session->Clone(retry_session.BindNewPipeAndPassReceiver());

  base::RunLoop session_disconnected_loop;
  session.set_disconnect_handler(session_disconnected_loop.QuitClosure());

  {
    fake_ml::ScopedFakeToolCalls override({
        {fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName)},
        {fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName)},
    });
    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_TRUE(response.disconnected());
    EXPECT_EQ(response.error(), mojom::GenerateError::kUnknown);
    EXPECT_FALSE(response.complete());
    ASSERT_EQ(response.tool_calls().size(), 1u);
    EXPECT_EQ(response.tool_calls()[0]->call_id, "dup_id");
  }

  // A failed in-flight Generate() closes the session pipe; retrying on a
  // previously cloned session succeeds unaffected.
  session_disconnected_loop.Run();
  fake_ml::ScopedFakeToolCalls retry_override(
      {{fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName)}});
  TestResponseHolder retry_response;
  retry_session->Generate(mojom::GenerateOptions::New(),
                          retry_response.BindRemote());
  retry_response.WaitForCompletion();
  EXPECT_TRUE(retry_response.complete());
  ASSERT_EQ(retry_response.tool_calls().size(), 1u);
  EXPECT_EQ(retry_response.tool_calls()[0]->call_id, "dup_id");
}

TEST_F(OnDeviceModelServiceTest, MultipleDeclaredToolsAndMultipleValidBatches) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({ml::Token::kSystem, MakeToolDeclaration("tool_a"),
                             MakeToolDeclaration("tool_b"), ml::Token::kEnd}),
                  {});

  fake_ml::ScopedFakeToolCalls override({
      {fake_ml::FakeToolCall("call_a", "tool_a")},
      {fake_ml::FakeToolCall("call_b", "tool_b")},
  });
  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  ASSERT_EQ(response.tool_calls().size(), 2u);
  EXPECT_EQ(response.tool_calls()[0]->call_id, "call_a");
  EXPECT_EQ(response.tool_calls()[0]->name, "tool_a");
  EXPECT_EQ(response.tool_calls()[1]->call_id, "call_b");
  EXPECT_EQ(response.tool_calls()[1]->name, "tool_b");
}

TEST_F(OnDeviceModelServiceTest, MixedTextThoughtAndToolCallChunks) {
  class OrderedResponseRecorder
      : public BaseTestResponseHolder<mojom::StreamingResponder> {
   public:
    const std::vector<std::string>& events() const { return events_; }
    bool complete() const { return complete_; }

    void OnResponse(mojom::ResponseChunkPtr chunk) override {
      if (chunk->thought.has_value()) {
        events_.push_back("thought:" + *chunk->thought);
      }
      if (!chunk->text.empty()) {
        events_.push_back("text:" + chunk->text);
      }
    }
    void OnToolCalls(std::vector<mojom::ToolCallPtr> tool_calls) override {
      for (const auto& tc : tool_calls) {
        events_.push_back("tool:" + tc->call_id);
      }
    }
    void OnComplete(mojom::ResponseSummaryPtr summary) override {
      complete_ = true;
      events_.push_back("complete");
      OnCompleted();
    }

   private:
    std::vector<std::string> events_;
    bool complete_ = false;
  };

  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  std::vector<fake_ml::FakeToolCallBatch> batches;
  batches.emplace_back(std::vector<fake_ml::FakeToolCall>{fake_ml::FakeToolCall(
                           "call_1", fake_ml::kFakeToolName)},
                       /*text=*/std::nullopt, /*thought=*/"thinking first");
  batches.emplace_back(std::vector<fake_ml::FakeToolCall>{fake_ml::FakeToolCall(
                           "call_2", fake_ml::kFakeToolName)},
                       /*text=*/"calling tool", /*thought=*/"thinking second");
  fake_ml::ScopedFakeToolCalls override(std::move(batches));

  OrderedResponseRecorder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  // Each mixed chunk delivers its thought/text via OnResponse() before its
  // tool calls via OnToolCalls().
  const auto& events = response.events();
  ASSERT_GE(events.size(), 6u);
  EXPECT_THAT(std::vector<std::string>(events.end() - 6, events.end()),
              ElementsAre("thought:thinking first", "tool:call_1",
                          "thought:thinking second", "text:calling tool",
                          "tool:call_2", "complete"));
}

TEST_F(OnDeviceModelServiceTest, InvalidMixedToolCallChunkDropsTextAndThought) {
  auto model = LoadModel();

  // Invalid JSON on the model thread must fail without emitting accompanying
  // text or thought from the same chunk.
  {
    mojo::Remote<mojom::Session> session;
    SetupToolSession(*model, session);
    std::vector<fake_ml::FakeToolCallBatch> batches;
    batches.emplace_back(
        std::vector<fake_ml::FakeToolCall>{fake_ml::FakeToolCall(
            "call_bad_json", fake_ml::kFakeToolName, "not json")},
        /*text=*/"dropped text", /*thought=*/"dropped thought");
    fake_ml::ScopedFakeToolCalls override(std::move(batches));

    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_TRUE(response.disconnected());
    EXPECT_EQ(response.error(), mojom::GenerateError::kUnknown);
    EXPECT_FALSE(response.complete());
    EXPECT_FALSE(response.has_tool_calls());
    EXPECT_THAT(response.thoughts(), IsEmpty());
    EXPECT_THAT(response.responses(),
                testing::Not(testing::Contains("dropped text")));
  }

  // Duplicate call_id on the owning sequence must likewise fail without
  // emitting accompanying text or thought from the same chunk.
  {
    mojo::Remote<mojom::Session> session;
    SetupToolSession(*model, session);
    std::vector<fake_ml::FakeToolCallBatch> batches;
    batches.emplace_back(
        std::vector<fake_ml::FakeToolCall>{
            fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName),
            fake_ml::FakeToolCall("dup_id", fake_ml::kFakeToolName),
        },
        /*text=*/"dropped dup text", /*thought=*/"dropped dup thought");
    fake_ml::ScopedFakeToolCalls override(std::move(batches));

    TestResponseHolder response;
    session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_TRUE(response.disconnected());
    EXPECT_EQ(response.error(), mojom::GenerateError::kUnknown);
    EXPECT_FALSE(response.complete());
    EXPECT_FALSE(response.has_tool_calls());
    EXPECT_THAT(response.thoughts(), IsEmpty());
    EXPECT_THAT(response.responses(),
                testing::Not(testing::Contains("dropped dup text")));
  }
}

TEST_F(OnDeviceModelServiceTest, RejectUnmatchedToolResponseCallId) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  TestResponseHolder response1;
  session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
  response1.WaitForCompletion();
  ASSERT_TRUE(response1.complete());
  ASSERT_TRUE(response1.has_tool_calls());

  ContextClientWaiter bad_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse,
                 MakeToolResponse("wrong_call_id", fake_ml::kFakeToolName,
                                  R"({"output":"spoofed"})"),
                 ml::Token::kEnd}),
      bad_client.BindRemote());
  EXPECT_TRUE(bad_client.WaitForDisconnect());
  EXPECT_FALSE(bad_client.IsComplete());

  TestResponseHolder blocked;
  session->Generate(mojom::GenerateOptions::New(), blocked.BindRemote());
  blocked.WaitForCompletion();
  EXPECT_TRUE(blocked.disconnected());
  EXPECT_FALSE(blocked.complete());

  ContextClientWaiter good_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse,
                 MakeToolResponse(fake_ml::kFakeToolCallId,
                                  fake_ml::kFakeToolName, R"({"output":"42"})"),
                 ml::Token::kEnd}),
      good_client.BindRemote());
  good_client.WaitForCompletion();
  EXPECT_TRUE(good_client.IsComplete());

  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.complete());
  EXPECT_THAT(response2.responses(),
              testing::Not(testing::Contains(testing::HasSubstr("spoofed"))));
  EXPECT_THAT(response2.responses(),
              testing::Contains(testing::HasSubstr("42")));
}

TEST_F(OnDeviceModelServiceTest, RejectToolResponseWithMismatchedName) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  TestResponseHolder response1;
  session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
  response1.WaitForCompletion();
  ASSERT_TRUE(response1.complete());
  ASSERT_TRUE(response1.has_tool_calls());

  ContextClientWaiter bad_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse,
                 MakeToolResponse(fake_ml::kFakeToolCallId, "other_tool",
                                  R"({"output":"spoofed"})"),
                 ml::Token::kEnd}),
      bad_client.BindRemote());
  EXPECT_TRUE(bad_client.WaitForDisconnect());
  EXPECT_FALSE(bad_client.IsComplete());

  TestResponseHolder blocked;
  session->Generate(mojom::GenerateOptions::New(), blocked.BindRemote());
  blocked.WaitForCompletion();
  EXPECT_TRUE(blocked.disconnected());
  EXPECT_FALSE(blocked.complete());

  ContextClientWaiter good_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse,
                 MakeToolResponse(fake_ml::kFakeToolCallId,
                                  fake_ml::kFakeToolName, R"({"output":"42"})"),
                 ml::Token::kEnd}),
      good_client.BindRemote());
  good_client.WaitForCompletion();
  EXPECT_TRUE(good_client.IsComplete());

  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.complete());
  EXPECT_THAT(response2.responses(),
              testing::Not(testing::Contains(testing::HasSubstr("spoofed"))));
}

TEST_F(OnDeviceModelServiceTest, RequireAllPendingToolResponsesAcrossAppends) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({ml::Token::kSystem, MakeToolDeclaration("tool_a"),
                             MakeToolDeclaration("tool_b"), ml::Token::kEnd}),
                  {});

  {
    fake_ml::ScopedFakeToolCalls override({{
        fake_ml::FakeToolCall("call_a", "tool_a"),
        fake_ml::FakeToolCall("call_b", "tool_b"),
    }});
    TestResponseHolder response1;
    session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
    response1.WaitForCompletion();
    ASSERT_TRUE(response1.complete());
    ASSERT_EQ(response1.tool_calls().size(), 2u);
  }

  // Answering only one of two pending calls succeeds, but Generate() stays
  // blocked until the second call is also answered.
  ContextClientWaiter first_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_a", "tool_a"),
                 ml::Token::kEnd}),
      first_client.BindRemote());
  first_client.WaitForCompletion();
  EXPECT_TRUE(first_client.IsComplete());

  TestResponseHolder blocked1;
  session->Generate(mojom::GenerateOptions::New(), blocked1.BindRemote());
  blocked1.WaitForCompletion();
  EXPECT_TRUE(blocked1.disconnected());
  EXPECT_FALSE(blocked1.complete());

  // Re-sending the already-answered call_id is rejected and does not unblock.
  ContextClientWaiter dup_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_a", "tool_a"),
                 ml::Token::kEnd}),
      dup_client.BindRemote());
  EXPECT_TRUE(dup_client.WaitForDisconnect());
  EXPECT_FALSE(dup_client.IsComplete());

  TestResponseHolder blocked2;
  session->Generate(mojom::GenerateOptions::New(), blocked2.BindRemote());
  blocked2.WaitForCompletion();
  EXPECT_TRUE(blocked2.disconnected());
  EXPECT_FALSE(blocked2.complete());

  ContextClientWaiter second_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_b", "tool_b"),
                 ml::Token::kEnd}),
      second_client.BindRemote());
  second_client.WaitForCompletion();
  EXPECT_TRUE(second_client.IsComplete());

  fake_ml::ScopedFakeToolCalls next_override(
      {{fake_ml::FakeToolCall("call_c", "tool_a")}});
  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.complete());
}

TEST_F(OnDeviceModelServiceTest,
       RejectDuplicateAndMixedInvalidToolResponsesAtomically) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({ml::Token::kSystem, MakeToolDeclaration("tool_a"),
                             MakeToolDeclaration("tool_b"), ml::Token::kEnd}),
                  {});

  {
    fake_ml::ScopedFakeToolCalls override({
        {fake_ml::FakeToolCall("call_a", "tool_a")},
        {fake_ml::FakeToolCall("call_b", "tool_b")},
    });
    TestResponseHolder response1;
    session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
    response1.WaitForCompletion();
    ASSERT_TRUE(response1.complete());
    ASSERT_EQ(response1.tool_calls().size(), 2u);
  }

  // Duplicate call_id within a single Append() is rejected atomically.
  ContextClientWaiter dup_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_a", "tool_a"),
                 MakeToolResponse("call_a", "tool_a"), ml::Token::kEnd}),
      dup_client.BindRemote());
  EXPECT_TRUE(dup_client.WaitForDisconnect());
  EXPECT_FALSE(dup_client.IsComplete());

  // Mixed valid + unknown call_id within a single Append() is also rejected
  // atomically without consuming `call_a`.
  ContextClientWaiter mixed_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_a", "tool_a"),
                 MakeToolResponse("unknown_id", "tool_b"), ml::Token::kEnd}),
      mixed_client.BindRemote());
  EXPECT_TRUE(mixed_client.WaitForDisconnect());
  EXPECT_FALSE(mixed_client.IsComplete());

  // Supplying both remaining responses out of order in one Append() succeeds.
  ContextClientWaiter good_client;
  session->Append(
      MakeInput({ml::Token::kToolResponse, MakeToolResponse("call_b", "tool_b"),
                 MakeToolResponse("call_a", "tool_a"), ml::Token::kEnd}),
      good_client.BindRemote());
  good_client.WaitForCompletion();
  EXPECT_TRUE(good_client.IsComplete());

  fake_ml::ScopedFakeToolCalls next_override(
      {{fake_ml::FakeToolCall("call_c", "tool_a")}});
  TestResponseHolder response2;
  session->Generate(mojom::GenerateOptions::New(), response2.BindRemote());
  response2.WaitForCompletion();
  EXPECT_TRUE(response2.complete());
}

TEST_F(OnDeviceModelServiceTest, PendingToolCallsIsolatedAcrossClone) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  TestResponseHolder response1;
  session->Generate(mojom::GenerateOptions::New(), response1.BindRemote());
  response1.WaitForCompletion();
  ASSERT_TRUE(response1.complete());
  ASSERT_TRUE(response1.has_tool_calls());

  mojo::Remote<mojom::Session> cloned;
  session->Clone(cloned.BindNewPipeAndPassReceiver());

  // Satisfying the pending call on the original session does not unblock clone.
  ContextClientWaiter orig_client;
  session->Append(MakeInput({ml::Token::kToolResponse,
                             MakeToolResponse(fake_ml::kFakeToolCallId,
                                              fake_ml::kFakeToolName),
                             ml::Token::kEnd}),
                  orig_client.BindRemote());
  orig_client.WaitForCompletion();

  TestResponseHolder orig_response;
  session->Generate(mojom::GenerateOptions::New(), orig_response.BindRemote());
  orig_response.WaitForCompletion();
  EXPECT_TRUE(orig_response.complete());

  TestResponseHolder cloned_blocked;
  cloned->Generate(mojom::GenerateOptions::New(), cloned_blocked.BindRemote());
  cloned_blocked.WaitForCompletion();
  EXPECT_TRUE(cloned_blocked.disconnected());
  EXPECT_FALSE(cloned_blocked.complete());

  ContextClientWaiter cloned_bad_client;
  cloned->Append(
      MakeInput({ml::Token::kToolResponse,
                 MakeToolResponse("wrong_id", fake_ml::kFakeToolName),
                 ml::Token::kEnd}),
      cloned_bad_client.BindRemote());
  EXPECT_TRUE(cloned_bad_client.WaitForDisconnect());
  EXPECT_FALSE(cloned_bad_client.IsComplete());

  ContextClientWaiter cloned_good_client;
  cloned->Append(MakeInput({ml::Token::kToolResponse,
                            MakeToolResponse(fake_ml::kFakeToolCallId,
                                             fake_ml::kFakeToolName),
                            ml::Token::kEnd}),
                 cloned_good_client.BindRemote());
  cloned_good_client.WaitForCompletion();

  TestResponseHolder cloned_response;
  cloned->Generate(mojom::GenerateOptions::New(), cloned_response.BindRemote());
  cloned_response.WaitForCompletion();
  EXPECT_TRUE(cloned_response.complete());
}

TEST_F(OnDeviceModelServiceTest,
       AllowToolResponseHistoryReplayWhenNoCallsPending) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  SetupToolSession(*model, session);

  ContextClientWaiter client;
  session->Append(
      MakeInput({ml::Token::kModel, MakeToolCall(), ml::Token::kEnd,
                 ml::Token::kToolResponse,
                 MakeToolResponse("historical_call", fake_ml::kFakeToolName),
                 ml::Token::kEnd}),
      client.BindRemote());
  client.WaitForCompletion();
  EXPECT_TRUE(client.IsComplete());

  TestResponseHolder response;
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();
  EXPECT_TRUE(response.complete());
}

#if defined(ENABLE_ON_DEVICE_CONSTRAINTS)
TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraint) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewJsonSchema(R"({
    "type": "object",
    "required": ["Rating"],
    "additionalProperties": false,
    "properties": {
      "Rating": {
        "type": "number",
        "minimum": 1,
        "maximum": 5
      }
    }
  })");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre(R"({"Rating":1})"));
}

TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraintWithPrefix) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({"a", ml::Token::kModel, "{\"Rating\""}), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewJsonSchema(R"({
    "type": "object",
    "required": ["Rating"],
    "additionalProperties": false,
    "properties": {
      "Rating": {
        "type": "number",
        "minimum": 1,
        "maximum": 5
      }
    }
  })");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("aModel: {\"Rating\"", ":1}"));
}

TEST_F(OnDeviceModelServiceTest,
       AppendFailureDoesNotUpdateModelResponsePrefix) {
  auto model = LoadModel();

  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({"a", ml::Token::kModel, "{\"Rating\""}), {});

  // A failed append with an invalid prefix must not overwrite the saved prefix.
  ml::ToolDeclaration invalid_tool = MakeToolDeclaration();
  invalid_tool.name = fake_ml::kFakeInvalidToolName;
  ContextClientWaiter client;
  session->Append(MakeInput({invalid_tool, ml::Token::kModel, "{\"bad\""}),
                  client.BindRemote());
  EXPECT_TRUE(client.WaitForDisconnect());
  EXPECT_FALSE(client.IsComplete());

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewJsonSchema(R"({
    "type": "object",
    "required": ["Rating"],
    "additionalProperties": false,
    "properties": {
      "Rating": {
        "type": "number",
        "minimum": 1,
        "maximum": 5
      }
    }
  })");
  TestResponseHolder response;
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("aModel: {\"Rating\"", ":1}"));
}

TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraintWithInvalidPrefix) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({"a", ml::Token::kModel, "{\"bad\""}), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewJsonSchema(R"({
    "type": "object",
    "required": ["Rating"],
    "additionalProperties": false,
    "properties": {
      "Rating": {
        "type": "number",
        "minimum": 1,
        "maximum": 5
      }
    }
  })");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  // For now invalid prefix will cause a disconnect.
  // TODO:crbug.com/434766400 - Add better error messages.
  EXPECT_THAT(response.responses(), ElementsAre());
  EXPECT_TRUE(response.disconnected());
}

TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraintInvalid) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput("hi"), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewJsonSchema("blah");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  // For now invalid schema will cause a disconnect.
  EXPECT_THAT(response.responses(), ElementsAre());
  EXPECT_TRUE(response.disconnected());
}

TEST_F(OnDeviceModelServiceTest,
       JSONSchemaConstraintAllowsFormattedWhitespace) {
  auto model = LoadModel();

  constexpr char kOrderedSchema[] = R"({
    "type": "object",
    "required": ["Verdict", "Confidence"],
    "additionalProperties": false,
    "properties": {
      "Verdict": { "const": "ok" },
      "Confidence": { "const": 1 }
    }
  })";

  // Verify non-alphabetical `properties` key order ("Verdict" before
  // "Confidence") is preserved, and multi-line indented prefixes succeed.
  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    auto options = mojom::GenerateOptions::New();
    options->constraint =
        mojom::ResponseConstraint::NewJsonSchema(kOrderedSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(),
                ElementsAre(R"({"Verdict":"ok","Confidence":1})"));
  }

  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(
        MakeInput({"a", ml::Token::kModel, "{\n  \"Verdict\": \"ok\",\n  "}),
        {});

    auto options = mojom::GenerateOptions::New();
    options->constraint =
        mojom::ResponseConstraint::NewJsonSchema(kOrderedSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_FALSE(response.disconnected());
    EXPECT_THAT(response.responses(),
                ElementsAre("aModel: {\n  \"Verdict\": \"ok\",\n  ",
                            "\"Confidence\":1}"));
  }
}

TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraintRejectsRunawayWhitespace) {
  auto model = LoadModel();

  constexpr char kSchema[] = R"({
    "type": "object",
    "required": ["Rating"],
    "additionalProperties": false,
    "properties": {
      "Rating": {
        "type": "number",
        "minimum": 1,
        "maximum": 5
      }
    }
  })";

  // Multiple newlines in a single inter-token gap should be rejected.
  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeInput({"a", ml::Token::kModel, "{\"Rating\"\n  \n  "}),
                    {});

    auto options = mojom::GenerateOptions::New();
    options->constraint = mojom::ResponseConstraint::NewJsonSchema(kSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre());
    EXPECT_TRUE(response.disconnected());
  }

  // Excessive horizontal spaces (>16) in a single gap should be rejected.
  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(
        MakeInput({"a", ml::Token::kModel,
                   base::StrCat({"{", std::string(17, ' '), "\"Rating\":"})}),
        {});

    auto options = mojom::GenerateOptions::New();
    options->constraint = mojom::ResponseConstraint::NewJsonSchema(kSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre());
    EXPECT_TRUE(response.disconnected());
  }

  // Excessive post-newline indentation (>32 spaces) should be rejected.
  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(
        MakeInput({"a", ml::Token::kModel,
                   base::StrCat({"{\n", std::string(33, ' '), "\"Rating\":"})}),
        {});

    auto options = mojom::GenerateOptions::New();
    options->constraint = mojom::ResponseConstraint::NewJsonSchema(kSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre());
    EXPECT_TRUE(response.disconnected());
  }

  // Empty object `{}` schemas should also bound whitespace.
  {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
    session->Append(MakeInput({"a", ml::Token::kModel, "{\n  \n  "}), {});

    auto options = mojom::GenerateOptions::New();
    options->constraint = mojom::ResponseConstraint::NewJsonSchema("{}\n");
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre());
    EXPECT_TRUE(response.disconnected());
  }
}

TEST_F(OnDeviceModelServiceTest, JSONSchemaConstraintRejectsDisallowedSchemas) {
  auto model = LoadModel();

  // Caller-supplied root `x-guidance`, non-object schemas, and embedded NUL
  // bytes must be rejected.
  for (std::string schema : {
           std::string(R"({
             "type": "object",
             "required": ["Rating"],
             "additionalProperties": false,
             "properties": { "Rating": { "const": 1 } },
             "x-guidance": { "whitespace_flexible": true }
           })"),
           std::string("true"),
           std::string("false"),
           std::string("[]"),
           std::string("{\"type\":\"object\"}\0", 18),
       }) {
    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    auto options = mojom::GenerateOptions::New();
    options->constraint =
        mojom::ResponseConstraint::NewJsonSchema(std::move(schema));
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_THAT(response.responses(), ElementsAre());
    EXPECT_TRUE(response.disconnected());
  }

  // A user property named `"x-guidance"` inside `"properties"` is still
  // allowed.
  {
    constexpr char kPropNamedXGuidanceSchema[] = R"({
      "type": "object",
      "required": ["x-guidance"],
      "additionalProperties": false,
      "properties": {
        "x-guidance": { "const": 1 }
      }
    })";

    TestResponseHolder response;
    mojo::Remote<mojom::Session> session;
    model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

    auto options = mojom::GenerateOptions::New();
    options->constraint =
        mojom::ResponseConstraint::NewJsonSchema(kPropNamedXGuidanceSchema);
    session->Generate(std::move(options), response.BindRemote());
    response.WaitForCompletion();

    EXPECT_FALSE(response.disconnected());
    EXPECT_THAT(response.responses(), ElementsAre(R"({"x-guidance":1})"));
  }
}

TEST_F(OnDeviceModelServiceTest, RegexConstraint) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewRegex("hello");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("hello"));
}

TEST_F(OnDeviceModelServiceTest, RegexConstraintIgnoresUserPrefix) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({ml::Token::kUser, "hel"}), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewRegex("hello");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("User: hel", "hello"));
}

TEST_F(OnDeviceModelServiceTest, RegexConstraintWithPrefix) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({"a", ml::Token::kModel, "hel"}), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewRegex("hello");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_THAT(response.responses(), ElementsAre("aModel: hel", "lo"));
}

TEST_F(OnDeviceModelServiceTest, RegexConstraintWithInvalidPrefix) {
  auto model = LoadModel();

  TestResponseHolder response;
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);
  session->Append(MakeInput({ml::Token::kModel, "boo"}), {});

  auto options = mojom::GenerateOptions::New();
  options->constraint = mojom::ResponseConstraint::NewRegex("^hello$");
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  // For now invalid prefix will cause a disconnect.
  // TODO:crbug.com/434766400 - Add better error messages.
  EXPECT_THAT(response.responses(), ElementsAre());
  EXPECT_TRUE(response.disconnected());
}

#endif

TEST_F(OnDeviceModelServiceTest, AsrStreamInitializationFailure) {
  auto model = LoadModel();
  mojo::Remote<mojom::Session> session;
  model->StartSession(session.BindNewPipeAndPassReceiver(), nullptr);

  class DummyResponder : public mojom::AsrStreamResponder {
   public:
    void OnResponse(
        std::vector<mojom::SpeechRecognitionResultPtr> result) override {}
    void OnComplete() override {}
  };
  DummyResponder responder_impl;
  mojo::PendingRemote<mojom::AsrStreamResponder> responder_remote;
  mojo::Receiver<mojom::AsrStreamResponder> receiver(
      &responder_impl, responder_remote.InitWithNewPipeAndPassReceiver());

  base::test::TestFuture<uint32_t, const std::string&> received_reason_future;
  receiver.set_disconnect_with_reason_handler(
      received_reason_future.GetCallback());

  auto options = mojom::AsrStreamOptions::New();
  options->sample_rate_hz = 0;
  mojo::PendingRemote<mojom::AsrStreamInput> asr_input;
  session->AsrStream(std::move(options),
                     asr_input.InitWithNewPipeAndPassReceiver(),
                     std::move(responder_remote));

  EXPECT_TRUE(received_reason_future.Wait());
  EXPECT_EQ(std::get<0>(received_reason_future.Take()),
            static_cast<uint32_t>(mojom::AsrError::kInitializationFailed));

  // The session remote should remain connected and functional after failure.
  EXPECT_TRUE(session.is_connected());

  TestResponseHolder response;
  session->Append(MakeInput("test"), {});
  session->Generate(mojom::GenerateOptions::New(), response.BindRemote());
  response.WaitForCompletion();
  EXPECT_THAT(response.responses(), ElementsAre("test"));
}

mojo::Remote<mojom::Session> StartSessionForThinkingTest(
    mojom::OnDeviceModel& model,
    mojom::SessionParamsPtr params,
    mojom::AppendOptionsPtr input) {
  mojo::Remote<mojom::Session> session;
  model.StartSession(session.BindNewPipeAndPassReceiver(), std::move(params));
  session->Append(std::move(input), {});
  return session;
}

uint32_t GenerateWithThinkingAndVerify(
    mojo::Remote<mojom::Session>& session,
    bool request_enable_thinking,
    uint32_t request_budget,
    fake_ml::CapturedGenerateOptions expected_captured,
    const std::vector<std::string>& expected_thoughts) {
  fake_ml::ResetLastGenerateOptionsForTesting();
  TestResponseHolder response;
  auto options = mojom::GenerateOptions::New();
  options->enable_thinking = request_enable_thinking;
  options->thinking_token_budget = request_budget;
  session->Generate(std::move(options), response.BindRemote());
  response.WaitForCompletion();

  EXPECT_TRUE(response.complete());
  EXPECT_EQ(response.thoughts(), expected_thoughts);
  EXPECT_THAT(response.responses(), ElementsAre("solve"));
  EXPECT_EQ(fake_ml::GetLastGenerateOptionsForTesting(), expected_captured);
  return response.output_token_count();
}

TEST_F(OnDeviceModelServiceTest, GenerateWithThinking) {
  auto model = LoadModel();
  auto params = mojom::SessionParams::New();
  params->capabilities.Put(CapabilityFlags::kThinking);
  auto session = StartSessionForThinkingTest(*model, std::move(params),
                                             MakeInput("solve"));

  // 1 visible text chunk + 1 EOS token; the thought chunk is excluded.
  EXPECT_EQ(GenerateWithThinkingAndVerify(session,
                                          /*request_enable_thinking=*/true,
                                          /*request_budget=*/512u,
                                          {.session_enable_thinking = true,
                                           .enable_thinking = true,
                                           .thinking_token_budget = 512u},
                                          {"Thinking (budget=512)"}),
            2u);
}

TEST_F(OnDeviceModelServiceTest, ClonePreservesThinking) {
  auto model = LoadModel();
  auto params = mojom::SessionParams::New();
  params->capabilities.Put(CapabilityFlags::kThinking);
  auto session = StartSessionForThinkingTest(*model, std::move(params),
                                             MakeInput("solve"));

  mojo::Remote<mojom::Session> cloned_session;
  session->Clone(cloned_session.BindNewPipeAndPassReceiver());
  GenerateWithThinkingAndVerify(cloned_session,
                                /*request_enable_thinking=*/true,
                                /*request_budget=*/256u,
                                {.session_enable_thinking = true,
                                 .enable_thinking = true,
                                 .thinking_token_budget = 256u},
                                {"Thinking (budget=256)"});
}

TEST_F(OnDeviceModelServiceTest, GenerateWithThinkingDisabledPerCall) {
  auto model = LoadModel();
  auto params = mojom::SessionParams::New();
  params->capabilities.Put(CapabilityFlags::kThinking);
  auto session = StartSessionForThinkingTest(*model, std::move(params),
                                             MakeInput("solve"));

  // Passing a non-zero budget with `enable_thinking=false` clears the budget
  // in `SessionAccessor::GenerateInternal()` and emits no thoughts.
  GenerateWithThinkingAndVerify(session, /*request_enable_thinking=*/false,
                                /*request_budget=*/256u,
                                {.session_enable_thinking = true,
                                 .enable_thinking = false,
                                 .thinking_token_budget = 0u},
                                {});
}

TEST_F(OnDeviceModelServiceTest, GenerateWithoutThinkingCapabilityClamps) {
  auto model = LoadModel();
  for (bool use_null_params : {false, true}) {
    SCOPED_TRACE(testing::Message() << "use_null_params=" << use_null_params);
    auto session = StartSessionForThinkingTest(
        *model, use_null_params ? nullptr : mojom::SessionParams::New(),
        MakeInput("solve"));
    GenerateWithThinkingAndVerify(session, /*request_enable_thinking=*/true,
                                  /*request_budget=*/512u,
                                  {.session_enable_thinking = false,
                                   .enable_thinking = false,
                                   .thinking_token_budget = 0u},
                                  {});
  }
}

TEST_F(OnDeviceModelServiceTest, AsrStreamSpeculativeDecodingDefaultDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill,
                             features::kOnDeviceModelAsrSpeculativeDecoding});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_FALSE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, -1);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -2);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingEnabledDefaultParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{features::kOnDeviceModelAsrSpeculativeDecoding},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, -1);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -2);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingExplicitPositiveBackoffs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"enable_draft_verification", "true"},
         {"decoder_prefill_backoff", "4"},
         {"final_decoder_prefill_backoff", "8"}}}},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 4);
  EXPECT_EQ(options->final_decoder_prefill_backoff, 8);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingDraftVerificationFalseAndZeroBackoffs) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"enable_draft_verification", "false"},
         {"decoder_prefill_backoff", "0"},
         {"final_decoder_prefill_backoff", "0"}}}},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_FALSE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 0);
  EXPECT_EQ(options->final_decoder_prefill_backoff, 0);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingExplicitSentinels) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"enable_draft_verification", "true"},
         {"decoder_prefill_backoff", "-1"},
         {"final_decoder_prefill_backoff", "-1"}}}},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, -1);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -1);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingExplicitUnsetFinalPrefill) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"enable_draft_verification", "false"},
         {"decoder_prefill_backoff", "3"},
         {"final_decoder_prefill_backoff", "-2"}}}},
      /*disabled_features=*/{features::kOnDeviceModelAsrDecoderPrefill});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_FALSE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 3);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -2);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamDecoderPrefillPreservedWhenSpeculativeDecodingOmitsBackoff) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrDecoderPrefill,
        {{"decoder_prefill_backoff", "6"}}},
       {features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"final_decoder_prefill_backoff", "-1"}}}},
      /*disabled_features=*/{});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 6);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -1);
}

TEST_F(OnDeviceModelServiceTest,
       AsrStreamSpeculativeDecodingExplicitBackoffOverridesDecoderPrefill) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrDecoderPrefill,
        {{"decoder_prefill_backoff", "6"}}},
       {features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"decoder_prefill_backoff", "-1"},
         {"final_decoder_prefill_backoff", "2"}}}},
      /*disabled_features=*/{});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, -1);
  EXPECT_EQ(options->final_decoder_prefill_backoff, 2);
}

TEST_F(
    OnDeviceModelServiceTest,
    AsrStreamSpeculativeDecodingExplicitPositiveBackoffOverridesDecoderPrefill) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrDecoderPrefill,
        {{"decoder_prefill_backoff", "6"}}},
       {features::kOnDeviceModelAsrSpeculativeDecoding,
        {{"decoder_prefill_backoff", "3"},
         {"final_decoder_prefill_backoff", "2"}}}},
      /*disabled_features=*/{});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_TRUE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 3);
  EXPECT_EQ(options->final_decoder_prefill_backoff, 2);
}

TEST_F(OnDeviceModelServiceTest, AsrStreamDecoderPrefillAloneEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeaturesAndParameters(
      {{features::kOnDeviceModelAsrDecoderPrefill,
        {{"decoder_prefill_backoff", "6"}}}},
      /*disabled_features=*/{features::kOnDeviceModelAsrSpeculativeDecoding});

  fake_ml::ResetLastAsrStreamOptionsForTesting();
  auto model = LoadModel();
  EXPECT_EQ(GetAsrTranscript(*model), fake_ml::kFakeAsrTranscript);

  std::optional<fake_ml::CapturedAsrStreamOptions> options =
      fake_ml::GetLastAsrStreamOptionsForTesting();
  ASSERT_TRUE(options.has_value());
  EXPECT_FALSE(options->enable_draft_verification);
  EXPECT_EQ(options->decoder_prefill_backoff, 6);
  EXPECT_EQ(options->final_decoder_prefill_backoff, -2);
}

#if BUILDFLAG(USE_BLINK)
TEST_F(OnDeviceModelServiceTest,
       CanCreateDisconnectsWithSpecificGpuBlockedReasonWhenNotCpuCapable) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{},
      /*disabled_features=*/{features::kOnDeviceModelCpuBackend,
                             features::kOnDeviceModelForceCpuBackend});

  struct TestCase {
    ml::GpuBlockedReason gpu_blocked_reason;
    ServiceDisconnectReason expected_disconnect_reason;
  };
  const TestCase kTestCases[] = {
      {ml::GpuBlockedReason::kBlocklisted,
       ServiceDisconnectReason::kGpuBlocked},
      {ml::GpuBlockedReason::kBlocklistedForCpuAdapter,
       ServiceDisconnectReason::kGpuBlockedCpuAdapter},
      {ml::GpuBlockedReason::kGpuConfigError,
       ServiceDisconnectReason::kGpuConfigError},
  };

  for (const TestCase& test_case : kTestCases) {
    base::HistogramTester histogram_tester;
    ml::DeviceInfo device_info;
    device_info.gpu_blocked_reason = test_case.gpu_blocked_reason;

    ServiceClient client(base::BindLambdaForTesting(
        [device_info](
            mojo::PendingReceiver<mojom::OnDeviceModelService> receiver) {
          auto backend = base::MakeRefCounted<ml::BackendImpl>(
              fake_ml::GetFakeChromeML(),
              base::BindLambdaForTesting(
                  [device_info](const ml::ChromeML&, bool) {
                    return device_info;
                  }));
          EXPECT_EQ(OnDeviceModelService::Create(std::move(receiver),
                                                 std::move(backend)),
                    nullptr);
        }));
    base::test::TestFuture<ServiceDisconnectReason> disconnect_future;
    base::CallbackListSubscription disconnect_subscription =
        client.AddOnDisconnectCallback(
            disconnect_future.GetRepeatingCallback());

    base::test::TestFuture<ServiceDisconnectReason,
                           mojom::DevicePerformanceInfoPtr,
                           mojom::DeviceInfoPtr>
        info_future;
    client.Get()->GetDeviceAndPerformanceInfo(
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(
            base::BindLambdaForTesting(
                [&](mojom::DevicePerformanceInfoPtr perf_info,
                    mojom::DeviceInfoPtr mojo_device_info) mutable {
                  info_future.SetValue(client.last_disconnect_reason(),
                                       std::move(perf_info),
                                       std::move(mojo_device_info));
                }),
            nullptr, nullptr));

    auto [reason_in_callback, perf_info, mojo_device_info] = info_future.Take();
    EXPECT_EQ(reason_in_callback, test_case.expected_disconnect_reason);
    EXPECT_FALSE(perf_info);
    EXPECT_FALSE(mojo_device_info);
    EXPECT_EQ(disconnect_future.Take(), test_case.expected_disconnect_reason);
    EXPECT_EQ(client.last_disconnect_reason(),
              test_case.expected_disconnect_reason);

    histogram_tester.ExpectUniqueSample("OnDeviceModel.GpuBlockedReason",
                                        test_case.gpu_blocked_reason, 1);
  }
}

TEST_F(OnDeviceModelServiceTest,
       ServiceClientResetsDisconnectReasonOnReconnect) {
  int launch_count = 0;
  std::unique_ptr<mojom::OnDeviceModelService> live_service;
  ServiceClient client(base::BindLambdaForTesting(
      [&](mojo::PendingReceiver<mojom::OnDeviceModelService> receiver) {
        ++launch_count;
        if (launch_count == 1) {
          auto backend = base::MakeRefCounted<ml::BackendImpl>(nullptr);
          EXPECT_EQ(OnDeviceModelService::Create(std::move(receiver),
                                                 std::move(backend)),
                    nullptr);
          return;
        }
        auto backend = base::MakeRefCounted<ml::BackendImpl>(
            fake_ml::GetFakeChromeML(),
            base::BindLambdaForTesting([](const ml::ChromeML&, bool) {
              ml::DeviceInfo device_info;
              device_info.gpu_blocked_reason =
                  ml::GpuBlockedReason::kNotBlocked;
              return device_info;
            }));
        live_service = OnDeviceModelService::Create(std::move(receiver),
                                                    std::move(backend));
        ASSERT_TRUE(live_service);
      }));
  base::test::TestFuture<ServiceDisconnectReason> disconnect_future;
  base::CallbackListSubscription disconnect_subscription =
      client.AddOnDisconnectCallback(disconnect_future.GetRepeatingCallback());

  // First launch fails with kFailedToLoadLibrary; pending reply callback
  // observes the populated disconnect reason before unwinding.
  base::test::TestFuture<ServiceDisconnectReason,
                         mojom::DevicePerformanceInfoPtr, mojom::DeviceInfoPtr>
      info_future;
  client.Get()->GetDeviceAndPerformanceInfo(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(
          base::BindLambdaForTesting(
              [&](mojom::DevicePerformanceInfoPtr perf_info,
                  mojom::DeviceInfoPtr mojo_device_info) mutable {
                info_future.SetValue(client.last_disconnect_reason(),
                                     std::move(perf_info),
                                     std::move(mojo_device_info));
              }),
          nullptr, nullptr));
  auto [reason_in_callback, perf_info, mojo_device_info] = info_future.Take();
  EXPECT_EQ(reason_in_callback, ServiceDisconnectReason::kFailedToLoadLibrary);
  EXPECT_FALSE(perf_info);
  EXPECT_FALSE(mojo_device_info);
  EXPECT_EQ(disconnect_future.Take(),
            ServiceDisconnectReason::kFailedToLoadLibrary);
  EXPECT_EQ(client.last_disconnect_reason(),
            ServiceDisconnectReason::kFailedToLoadLibrary);

  // Reconnecting via ServiceClient::Get() resets last_disconnect_reason() to
  // kUnspecified while the new remote is bound.
  client.Get().reset_on_idle_timeout(base::Minutes(1));
  EXPECT_TRUE(client.is_bound());
  EXPECT_EQ(client.last_disconnect_reason(),
            ServiceDisconnectReason::kUnspecified);

  // Dropping the bound service without a custom reason reports kUnspecified.
  live_service.reset();
  EXPECT_EQ(disconnect_future.Take(), ServiceDisconnectReason::kUnspecified);
  EXPECT_EQ(client.last_disconnect_reason(),
            ServiceDisconnectReason::kUnspecified);
}

TEST_F(OnDeviceModelServiceTest,
       CanCreateSucceedsWithoutLoggingWhenCpuCapableAndGpuBlocked) {
  base::test::ScopedFeatureList feature_list(
      features::kOnDeviceModelForceCpuBackend);
  base::HistogramTester histogram_tester;

  ml::DeviceInfo blocked_device_info;
  blocked_device_info.gpu_blocked_reason = ml::GpuBlockedReason::kBlocklisted;
  auto backend = base::MakeRefCounted<ml::BackendImpl>(
      fake_ml::GetFakeChromeML(),
      base::BindLambdaForTesting(
          [blocked_device_info](const ml::ChromeML&, bool log_histogram) {
            if (log_histogram) {
              ml::LogGpuBlocked(blocked_device_info.gpu_blocked_reason);
            }
            return blocked_device_info;
          }));

  mojo::Remote<mojom::OnDeviceModelService> remote;
  auto service = OnDeviceModelService::Create(
      remote.BindNewPipeAndPassReceiver(), backend);
  ASSERT_TRUE(service);
  histogram_tester.ExpectTotalCount("OnDeviceModel.GpuBlockedReason", 0);

  auto [perf_info, device_info] = backend->GetDeviceAndPerformanceInfo();
  EXPECT_EQ(perf_info->performance_class, mojom::PerformanceClass::kGpuBlocked);
  EXPECT_EQ(device_info->gpu_blocked_reason,
            mojom::GpuBlockedReason::kBlocklisted);
  histogram_tester.ExpectUniqueSample("OnDeviceModel.GpuBlockedReason",
                                      ml::GpuBlockedReason::kBlocklisted, 1);
}

TEST_F(OnDeviceModelServiceTest,
       GetDeviceAndPerformanceInfoPopulatesDeviceInfoWhenGpuBlocked) {
  // Case 1: Software renderer (CPU adapter) blocked by the gpu::GPUInfo check.
  {
    base::HistogramTester histogram_tester;
    gpu::GPUInfo gpu_info;
    gpu_info.gpu.vendor_id = 0x1414;
    gpu_info.gpu.device_id = 0x008c;
    gpu_info.gpu.driver_version = "10.0.22621.1";
    const ml::DeviceInfo query_device_info =
        ml::QueryDeviceInfoWithGpuInfo(*fake_ml::GetFakeChromeML(), gpu_info);
    auto [perf_info, device_info] = ml::GetDeviceAndPerformanceInfo(
        *fake_ml::GetFakeChromeML(), query_device_info);
    EXPECT_EQ(perf_info->performance_class,
              mojom::PerformanceClass::kGpuBlocked);
    EXPECT_EQ(perf_info->vram_mb, 0u);
    EXPECT_EQ(device_info->vendor_id, 0x1414);
    EXPECT_EQ(device_info->device_id, 0x008c);
    EXPECT_EQ(device_info->driver_version, "10.0.22621.1");
    EXPECT_EQ(device_info->gpu_blocked_reason,
              mojom::GpuBlockedReason::kBlocklistedForCpuAdapter);
    histogram_tester.ExpectTotalCount("OnDeviceModel.BenchmarkDuration2", 0);
  }

  // Case 2: Hardware GPU blocklisted by the gpu::GPUInfo check (Intel HD 4600
  // 8086:0412).
  {
    base::HistogramTester histogram_tester;
    gpu::GPUInfo gpu_info;
    gpu_info.gpu.vendor_id = 0x8086;
    gpu_info.gpu.device_id = 0x0412;
    gpu_info.gpu.driver_version = "31.0.101.4824";
    const ml::DeviceInfo query_device_info =
        ml::QueryDeviceInfoWithGpuInfo(*fake_ml::GetFakeChromeML(), gpu_info);
    auto [perf_info, device_info] = ml::GetDeviceAndPerformanceInfo(
        *fake_ml::GetFakeChromeML(), query_device_info);
    EXPECT_EQ(perf_info->performance_class,
              mojom::PerformanceClass::kGpuBlocked);
    EXPECT_EQ(perf_info->vram_mb, 0u);
    EXPECT_EQ(device_info->vendor_id, 0x8086);
    EXPECT_EQ(device_info->device_id, 0x0412);
    EXPECT_EQ(device_info->driver_version, "31.0.101.4824");
    EXPECT_EQ(device_info->gpu_blocked_reason,
              mojom::GpuBlockedReason::kBlocklisted);
    histogram_tester.ExpectTotalCount("OnDeviceModel.BenchmarkDuration2", 0);
  }

  // Case 3: Intel GPU that passes the gpu::GPUInfo blocklist check.
  {
    base::HistogramTester histogram_tester;
    gpu::GPUInfo gpu_info;
    gpu_info.gpu.vendor_id = 0x8086;
    gpu_info.gpu.device_id = 0x9a49;
    gpu_info.gpu.driver_version = "32.0.101.6078";
    const ml::DeviceInfo query_device_info =
        ml::QueryDeviceInfoWithGpuInfo(*fake_ml::GetFakeChromeML(), gpu_info);
    auto [perf_info, device_info] = ml::GetDeviceAndPerformanceInfo(
        *fake_ml::GetFakeChromeML(), query_device_info);
    EXPECT_EQ(perf_info->performance_class,
              mojom::PerformanceClass::kGpuBlocked);
    EXPECT_EQ(perf_info->vram_mb, 0u);
    EXPECT_EQ(device_info->vendor_id, 0x8086);
    EXPECT_EQ(device_info->device_id, 0x9a49);
    EXPECT_EQ(device_info->driver_version, "32.0.101.6078");
#if BUILDFLAG(USE_DAWN)
    // With Dawn enabled, the gpu::GPUInfo check passes and QueryGPUAdapter()
    // fails on FakeChromeML with kGpuConfigError.
    EXPECT_EQ(device_info->gpu_blocked_reason,
              mojom::GpuBlockedReason::kGpuConfigError);
#else
    // Without Dawn enabled, gpu::IsWebGPUAdapterBlocklisted() unconditionally
    // blocks the adapter during the gpu::GPUInfo check before
    // QueryGPUAdapter() is invoked.
    EXPECT_EQ(device_info->gpu_blocked_reason,
              mojom::GpuBlockedReason::kBlocklisted);
#endif  // BUILDFLAG(USE_DAWN)
    histogram_tester.ExpectTotalCount("OnDeviceModel.BenchmarkDuration2", 0);
  }
}
#endif  // BUILDFLAG(USE_BLINK)

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(OnDeviceModelServiceTest, BenchmarkDuration2RecordedWhenGpuNotBlocked) {
  base::ScopedMockElapsedTimersForTest mock_timer;
  base::HistogramTester histogram_tester;

  base::test::TestFuture<mojom::DevicePerformanceInfoPtr, mojom::DeviceInfoPtr>
      future;
  service()->GetDeviceAndPerformanceInfo(future.GetCallback());
  auto [perf_info, device_info] = future.Take();
  ASSERT_TRUE(perf_info);
  ASSERT_TRUE(device_info);
  EXPECT_EQ(device_info->gpu_blocked_reason, std::nullopt);
  histogram_tester.ExpectUniqueTimeSample(
      "OnDeviceModel.BenchmarkDuration2",
      base::ScopedMockElapsedTimersForTest::kMockElapsedTime, 1);
  histogram_tester.ExpectTotalCount("OnDeviceModel.BenchmarkDuration", 0);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace on_device_model
