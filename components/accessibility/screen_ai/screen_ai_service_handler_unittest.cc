// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <tuple>
#include <utility>

#include "base/callback_list.h"
#include "base/containers/flat_map.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "components/accessibility/screen_ai/screen_ai_library_provider.h"
#include "components/accessibility/screen_ai/screen_ai_service_handler_base.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "net/base/network_change_notifier.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "services/screen_ai/public/mojom/screen_ai_factory.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace screen_ai {

constexpr char kIsSuspendedMetric[] = "Accessibility.OCR.Service.IsSuspended";
constexpr char kCrashCountBeforeResumeMetric[] =
    "Accessibility.OCR.Service.CrashCountBeforeResume";
constexpr char kComponentAvailableMetric[] =
    "Accessibility.ScreenAI.Component.Available2";
constexpr char kRequestResultMetric[] =
    "Accessibility.ScreenAI.Service.RequestResult";

// The values of `ComponentAvailability` in `enums.xml`.
constexpr int kAvailable = 0;
constexpr int kUnavailableWithNetwork = 1;
constexpr int kUnavailableWithoutNetwork = 2;

// The file in the component folder that lists the model files of the test
// handler, and the model file that the tests put in this list.
constexpr base::FilePath::CharType kFilesListFileName[] =
    FILE_PATH_LITERAL("files_list.txt");
constexpr base::FilePath::CharType kModelFileName[] =
    FILE_PATH_LITERAL("model");

// A library provider without a library, unless the test sets a path. It
// answers the requests for the library when the test tells it to.
class FakeScreenAILibraryProvider : public ScreenAILibraryProvider {
 public:
  // ScreenAILibraryProvider:
  base::FilePath GetBinaryPath() const override { return binary_path_; }
  void RecordUsage() override { ++record_usage_count_; }
  base::CallbackListSubscription EnsureLibraryAvailable(
      base::OnceCallback<void(bool)> callback) override {
    ++library_request_count_;
    if (answer_for_next_request_) {
      // Forget the answer first, as `callback` can ask for the library again.
      bool available = *std::exchange(answer_for_next_request_, std::nullopt);
      std::move(callback).Run(available);
      return {};
    }
    return pending_callbacks_->Add(std::move(callback));
  }

  // Answers the pending requests for the library. Like the real provider, it
  // does not tell this answer to a request that one of the callbacks makes.
  void NotifyLibraryAvailability(bool available) {
    auto callbacks =
        std::exchange(pending_callbacks_, std::make_unique<PendingCallbacks>());
    callbacks->Notify(available);
  }

  // Makes the next request for the library get `available` as its answer
  // before `EnsureLibraryAvailable()` returns. The real provider does this
  // when the library is already on the device, and when a download cannot
  // start.
  void AnswerNextRequestAtOnce(bool available) {
    answer_for_next_request_ = available;
  }

  int record_usage_count() const { return record_usage_count_; }
  int library_request_count() const { return library_request_count_; }
  bool has_pending_callbacks() const { return !pending_callbacks_->empty(); }
  void set_binary_path(const base::FilePath& binary_path) {
    binary_path_ = binary_path;
  }

 private:
  using PendingCallbacks = base::OnceCallbackList<void(bool)>;

  std::unique_ptr<PendingCallbacks> pending_callbacks_ =
      std::make_unique<PendingCallbacks>();
  std::optional<bool> answer_for_next_request_;
  base::FilePath binary_path_;
  int record_usage_count_ = 0;
  int library_request_count_ = 0;
};

class TestScreenAIServiceHandler : public ScreenAIServiceHandlerBase {
 public:
  // The library path and the model files that the handler gives to
  // `InitializeService()`, and the callback for the answer.
  using InitializeRequest =
      base::test::TestFuture<base::FilePath,
                             base::flat_map<base::FilePath, base::File>,
                             base::OnceCallback<void(bool)>>;

  explicit TestScreenAIServiceHandler(ScreenAILibraryProvider* library_provider)
      : ScreenAIServiceHandlerBase(library_provider) {}

  std::string GetServiceName() const override { return "OCR"; }
  base::FilePath GetFilesListFileName() const override {
    return base::FilePath(kFilesListFileName);
  }

  bool IsConnectionBound() const override { return service_connected_; }
  bool IsServiceEnabled() const override { return service_enabled_; }
  void set_service_enabled(bool enabled) { service_enabled_ = enabled; }
  mojo::GenericPendingReceiver BindConnection() override {
    service_connected_ = true;
    return mojo::GenericPendingReceiver();
  }
  void ResetConnection() override {
    service_connected_ = false;
    if (on_connection_reset_) {
      std::move(on_connection_reset_).Run();
    }
  }

  void InitializeService(const base::FilePath& library_binary_path,
                         base::flat_map<base::FilePath, base::File> model_files,
                         mojo::GenericPendingReceiver service_receiver,
                         base::OnceCallback<void(bool)> callback) override {
    // The service process is not launched in unit tests. The test answers for
    // the service factory with `callback`.
    initialize_request_.SetValue(library_binary_path, std::move(model_files),
                                 std::move(callback));
  }

  // Ready when the handler has called `InitializeService()`.
  InitializeRequest& initialize_request() { return initialize_request_; }

  // `closure` runs the next time the handler resets its connection to the
  // service.
  void set_on_connection_reset(base::OnceClosure closure) {
    on_connection_reset_ = std::move(closure);
  }

 private:
  bool service_connected_ = false;
  bool service_enabled_ = true;
  InitializeRequest initialize_request_;
  base::OnceClosure on_connection_reset_;
};

class ScreenAIServiceShutdownHandlerTest : public ::testing::Test {
 public:
  ScreenAIServiceShutdownHandlerTest() : handler(&library_provider_) {}

  bool IsSuspended() { return handler.GetAndRecordSuspendedState(); }
  void DisconnectService() { handler.OnScreenAIServiceDisconnected(); }
  void SendShuttingdownMessage() { handler.ShuttingDownOnIdle(); }
  bool IsServiceAvailable() {
    std::optional<bool> state = handler.GetServiceState();
    if (state.has_value()) {
      // A true value means that the service is already running which is not
      // possible in unittest.
      EXPECT_FALSE(state.value());
      return false;
    } else {
      // An empty result means that the service is not banned, and can be used.
      return true;
    }
  }

  void InitializeService() { handler.InitializeServiceIfNeeded(); }
  void GetServiceStateAsync(ServiceStateCallback callback) {
    handler.GetServiceStateAsync(std::move(callback));
  }

  // Binds the connection of `handler` to the service factory, like the launch
  // of the service process does. The handler then loads the model files
  // without launching a process.
  void BindServiceFactory() {
    service_factory_receiver_ =
        handler.screen_ai_service_factory_.BindNewPipeAndPassReceiver();
  }

  // Creates the component folder and makes the library provider return the
  // path of a library in it. With `with_model_files`, the folder has a files
  // list and the model file that the list names.
  void CreateComponentFolder(bool with_model_files) {
    ASSERT_TRUE(component_folder_.CreateUniqueTempDir());
    const base::FilePath& folder = component_folder_.GetPath();
    if (with_model_files) {
      ASSERT_TRUE(
          base::WriteFile(folder.Append(kFilesListFileName), "model\n"));
      ASSERT_TRUE(base::WriteFile(folder.Append(kModelFileName), "data"));
    }
    library_provider_.set_binary_path(folder.AppendASCII("library"));
  }

 protected:
  // `ComponentFiles` closes its files on the thread pool. The folder is
  // declared first, so that the task environment runs these tasks before the
  // folder is deleted.
  base::ScopedTempDir component_folder_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  // Outlives `handler`, which keeps a pointer to it.
  FakeScreenAILibraryProvider library_provider_;
  TestScreenAIServiceHandler handler;
  // The other end of the connection of `handler` to the service factory.
  mojo::PendingReceiver<mojom::ScreenAIServiceFactory>
      service_factory_receiver_;
  base::HistogramTester histogram_tester_;
};

TEST_F(ScreenAIServiceShutdownHandlerTest, SuspendedAfterCrash) {
  EXPECT_FALSE(IsSuspended());
  DisconnectService();
  EXPECT_TRUE(IsSuspended());
  EXPECT_FALSE(IsServiceAvailable());
  histogram_tester_.ExpectBucketCount(kIsSuspendedMetric, false, 1);
  // Expect two since it's queried twice in `IsSuspended` and
  // `IsServiceAvailable`.
  histogram_tester_.ExpectBucketCount(kIsSuspendedMetric, true, 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, NotSuspendedAfterShutdown) {
  EXPECT_FALSE(IsSuspended());
  SendShuttingdownMessage();
  DisconnectService();
  EXPECT_FALSE(IsSuspended());
  EXPECT_TRUE(IsServiceAvailable());
  // Expect 3 since it's queried twice in `IsSuspended` and once in
  // `IsServiceAvailable`.
  histogram_tester_.ExpectUniqueSample(kIsSuspendedMetric, false, 3);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, CrashCountBeforeResume) {
  EXPECT_FALSE(IsSuspended());
  DisconnectService();
  EXPECT_TRUE(IsSuspended());
  EXPECT_FALSE(IsServiceAvailable());
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(IsSuspended());
  EXPECT_TRUE(IsServiceAvailable());

  // Revive after crash is only recorded after shutdown message is received and
  // service disconnects.
  SendShuttingdownMessage();
  DisconnectService();
  histogram_tester_.ExpectUniqueSample(kCrashCountBeforeResumeMetric, 1, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, SecondCrashLongerSuspend) {
  EXPECT_FALSE(IsSuspended());
  DisconnectService();
  EXPECT_TRUE(IsSuspended());
  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(IsSuspended());
  // Crash again.
  DisconnectService();
  EXPECT_TRUE(IsSuspended());
  task_environment_.FastForwardBy(base::Minutes(1));
  // Still suspended as the second crash results in longer suspend.
  EXPECT_TRUE(IsSuspended());
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_FALSE(IsSuspended());

  SendShuttingdownMessage();
  DisconnectService();
  histogram_tester_.ExpectUniqueSample(kCrashCountBeforeResumeMetric, 2, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, DownloadsLibraryWhenNotAvailable) {
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  EXPECT_FALSE(service_state.IsReady());

  // Normally the request stays in the queue until the download finishes and
  // the handler is told about it. Here the service is initialized while the
  // library is still not on the device, which is what happens when a caller
  // binds the service before the download completes. The handler asks for the
  // download and tells the pending request that the service is not ready.
  InitializeService();
  EXPECT_EQ(library_provider_.record_usage_count(), 1);
  EXPECT_FALSE(service_state.Get());

  // The handler has asked for the library twice: for the request, and when it
  // found no library to launch the service with.
  EXPECT_EQ(library_provider_.library_request_count(), 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       DoesNotWaitForDownloadThatLaunchStarts) {
  // A caller binds the service while the library is not on the device.
  InitializeService();
  EXPECT_EQ(library_provider_.library_request_count(), 1);

  // The handler only starts the download. It does not wait for it.
  EXPECT_FALSE(library_provider_.has_pending_callbacks());
}

TEST_F(ScreenAIServiceShutdownHandlerTest, DoesNotLaunchWithInvalidPath) {
  for (const auto* path :
       {FILE_PATH_LITERAL("library.so"), FILE_PATH_LITERAL("../library.so")}) {
    library_provider_.set_binary_path(base::FilePath(path));
    base::test::TestFuture<bool> service_state;
    GetServiceStateAsync(service_state.GetCallback());
    EXPECT_FALSE(service_state.IsReady());

    library_provider_.NotifyLibraryAvailability(true);
    EXPECT_FALSE(service_state.Get());
    EXPECT_FALSE(handler.IsProcessRunningForTesting());
  }

  // The handler has asked for the library once for each request, and not
  // again when it did not launch the service.
  EXPECT_EQ(library_provider_.library_request_count(), 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, AsksForLibraryWhenStateIsNotKnown) {
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());

  // The request waits until the library provider tells if the library is
  // available.
  EXPECT_EQ(library_provider_.library_request_count(), 1);
  EXPECT_FALSE(service_state.IsReady());

  library_provider_.NotifyLibraryAvailability(false);
  EXPECT_FALSE(service_state.Get());
}

TEST_F(ScreenAIServiceShutdownHandlerTest, AsksForLibraryOnceWhileWaiting) {
  base::test::TestFuture<bool> first_service_state;
  base::test::TestFuture<bool> second_service_state;
  GetServiceStateAsync(first_service_state.GetCallback());
  GetServiceStateAsync(second_service_state.GetCallback());
  EXPECT_EQ(library_provider_.library_request_count(), 1);

  // The answer of the library provider is for both requests.
  library_provider_.NotifyLibraryAvailability(false);
  EXPECT_FALSE(first_service_state.Get());
  EXPECT_FALSE(second_service_state.Get());

  // A request that comes after the answer asks for the library again.
  base::test::TestFuture<bool> third_service_state;
  GetServiceStateAsync(third_service_state.GetCallback());
  EXPECT_EQ(library_provider_.library_request_count(), 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       AnswersWhenLibraryIsNotAvailableAtOnce) {
  // Normally the library provider answers later. Here it tells that the
  // library is not available before the request for it returns.
  library_provider_.AnswerNextRequestAtOnce(false);
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  ASSERT_TRUE(service_state.IsReady());
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kComponentAvailableMetric,
                                       kUnavailableWithNetwork, 1);

  // The handler does not wait for the library anymore, so the next request
  // asks for it again.
  base::test::TestFuture<bool> next_service_state;
  GetServiceStateAsync(next_service_state.GetCallback());
  EXPECT_EQ(library_provider_.library_request_count(), 2);
  EXPECT_TRUE(library_provider_.has_pending_callbacks());
}

TEST_F(ScreenAIServiceShutdownHandlerTest, UsesLibraryThatIsAvailableAtOnce) {
  // The handler does not launch the service with this path, so the test can
  // see the end of the request.
  library_provider_.set_binary_path(
      base::FilePath(FILE_PATH_LITERAL("library.so")));

  // Normally the library provider answers later. Here it tells that the
  // library is available before the request for it returns.
  library_provider_.AnswerNextRequestAtOnce(true);
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  ASSERT_TRUE(service_state.IsReady());
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kComponentAvailableMetric, kAvailable,
                                       1);

  // The handler does not wait for the library anymore, so the next request
  // asks for it again.
  base::test::TestFuture<bool> next_service_state;
  GetServiceStateAsync(next_service_state.GetCallback());
  EXPECT_EQ(library_provider_.library_request_count(), 2);
  EXPECT_TRUE(library_provider_.has_pending_callbacks());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RequestFromCallbackOfRequestThatFailsAtOnce) {
  // Normally a request is answered after `GetServiceStateAsync()` has
  // returned. Here the library provider answers at once, so the callback of
  // the first request runs inside that call. It asks for the service again,
  // like a caller that tries once more.
  library_provider_.AnswerNextRequestAtOnce(false);
  base::test::TestFuture<bool> second_service_state;
  GetServiceStateAsync(base::BindLambdaForTesting([&](bool successful) {
    EXPECT_FALSE(successful);
    GetServiceStateAsync(second_service_state.GetCallback());
  }));

  // The second request has asked for the library, and still waits for it
  // after the first one has returned.
  EXPECT_EQ(library_provider_.library_request_count(), 2);
  EXPECT_TRUE(library_provider_.has_pending_callbacks());
  EXPECT_FALSE(second_service_state.IsReady());

  library_provider_.NotifyLibraryAvailability(false);
  EXPECT_FALSE(second_service_state.Get());
}

TEST_F(ScreenAIServiceShutdownHandlerTest, RequestFromCallbackOfFailedRequest) {
  // The callback of the first request asks for the service again when the
  // library provider tells that the library is not available.
  base::test::TestFuture<bool> second_service_state;
  GetServiceStateAsync(base::BindLambdaForTesting([&](bool successful) {
    EXPECT_FALSE(successful);
    GetServiceStateAsync(second_service_state.GetCallback());
  }));
  library_provider_.NotifyLibraryAvailability(false);

  // The second request waits for a new answer of the library provider.
  EXPECT_EQ(library_provider_.library_request_count(), 2);
  EXPECT_TRUE(library_provider_.has_pending_callbacks());
  EXPECT_FALSE(second_service_state.IsReady());

  library_provider_.NotifyLibraryAvailability(false);
  EXPECT_FALSE(second_service_state.Get());
}

TEST_F(ScreenAIServiceShutdownHandlerTest, DoesNotAskForLibraryWhenSuspended) {
  DisconnectService();

  // The request is answered at once, as the service is suspended.
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  ASSERT_TRUE(service_state.IsReady());
  EXPECT_FALSE(service_state.Get());
  EXPECT_EQ(library_provider_.library_request_count(), 0);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, StopsWaitingWhenDestroyed) {
  {
    TestScreenAIServiceHandler other_handler(&library_provider_);
    other_handler.GetServiceStateAsync(base::DoNothing());
    EXPECT_TRUE(library_provider_.has_pending_callbacks());
  }

  // The library provider does not keep the request of a destroyed handler.
  EXPECT_FALSE(library_provider_.has_pending_callbacks());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsLibraryAsAvailableWhenStateIsKnown) {
  DisconnectService();

  // The service is suspended, so its state is known and the library is not
  // asked for.
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  histogram_tester_.ExpectUniqueSample(kComponentAvailableMetric, kAvailable,
                                       1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsLibraryAvailabilityAfterAskingForIt) {
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());

  // Nothing is recorded while the request waits for the library.
  histogram_tester_.ExpectTotalCount(kComponentAvailableMetric, 0);

  library_provider_.NotifyLibraryAvailability(true);
  histogram_tester_.ExpectUniqueSample(kComponentAvailableMetric, kAvailable,
                                       1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsNetworkStateWhenLibraryIsNotAvailable) {
  base::test::TestFuture<bool> first_service_state;
  GetServiceStateAsync(first_service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(false);
  histogram_tester_.ExpectUniqueSample(kComponentAvailableMetric,
                                       kUnavailableWithNetwork, 1);

  network::TestNetworkConnectionTracker::GetInstance()->SetConnectionType(
      net::NetworkChangeNotifier::CONNECTION_NONE);
  base::test::TestFuture<bool> second_service_state;
  GetServiceStateAsync(second_service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(false);
  histogram_tester_.ExpectBucketCount(kComponentAvailableMetric,
                                      kUnavailableWithoutNetwork, 1);
  histogram_tester_.ExpectTotalCount(kComponentAvailableMetric, 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest, InitializesServiceWithModelFiles) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);

  // The handler loads the model files on the thread pool, and then asks to
  // initialize the service with them.
  auto [library_binary_path, model_files, callback] =
      handler.initialize_request().Take();
  EXPECT_EQ(library_binary_path, library_provider_.GetBinaryPath());
  ASSERT_EQ(model_files.size(), 1u);
  EXPECT_EQ(model_files.begin()->first, base::FilePath(kModelFileName));
  EXPECT_TRUE(model_files.begin()->second.IsValid());

  // The request waits for the answer of the service factory.
  EXPECT_FALSE(service_state.IsReady());
  std::move(callback).Run(true);
  EXPECT_TRUE(service_state.Get());
  EXPECT_TRUE(handler.IsConnectionBoundForTesting());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       ResetsConnectionWhenServiceIsNotInitialized) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);

  // Normally the service factory initializes the service with the model
  // files. Here it answers that it could not.
  auto [library_binary_path, model_files, callback] =
      handler.initialize_request().Take();
  EXPECT_TRUE(handler.IsConnectionBoundForTesting());
  std::move(callback).Run(false);
  EXPECT_FALSE(service_state.Get());
  EXPECT_FALSE(handler.IsConnectionBoundForTesting());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       DoesNotInitializeServiceWithoutModelFiles) {
  // Normally the component folder has a files list. Here it has none, so no
  // model file is loaded.
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/false));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);

  // The connection to the service is bound while the files are loaded.
  EXPECT_TRUE(handler.IsConnectionBoundForTesting());

  EXPECT_FALSE(service_state.Get());
  EXPECT_FALSE(handler.IsConnectionBoundForTesting());
  EXPECT_FALSE(handler.initialize_request().IsReady());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       DoesNotInitializeServiceThatDisconnectsWhileFilesLoad) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<void> connection_reset;
  handler.set_on_connection_reset(connection_reset.GetCallback());
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);
  EXPECT_FALSE(service_state.IsReady());

  // Normally the service factory stays connected while the model files are
  // loaded. Here it disconnects before the handler gets the files. The
  // request is told that the service is not ready.
  DisconnectService();
  EXPECT_FALSE(service_state.Get());

  // When the files are loaded, there is no service factory to give them to.
  // The handler only resets its connection to the service.
  EXPECT_TRUE(connection_reset.Wait());
  EXPECT_FALSE(handler.IsConnectionBoundForTesting());
  EXPECT_FALSE(handler.initialize_request().IsReady());
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       DoesNotRecordRequestResultWhenDisabled) {
  handler.set_service_enabled(false);
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  EXPECT_FALSE(service_state.Get());

  InitializeService();
  histogram_tester_.ExpectTotalCount(kRequestResultMetric, 0);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureWhenSuspended) {
  DisconnectService();

  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  EXPECT_FALSE(service_state.Get());

  InitializeService();
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureWhenLibraryUnavailable) {
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(false);
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureWhenModelFilesMissing) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/false));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureWhenInitializationFails) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);
  std::get<2>(handler.initialize_request().Take()).Run(false);
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultSuccessAndSkipsImmediateDirectBind) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);
  std::get<2>(handler.initialize_request().Take()).Run(true);
  EXPECT_TRUE(service_state.Get());

  // Direct bind while already bound is skipped to avoid double-counting.
  InitializeService();

  // Another readiness check while bound still counts as a success.
  base::test::TestFuture<bool> already_bound_state;
  GetServiceStateAsync(already_bound_state.GetCallback());
  EXPECT_TRUE(already_bound_state.Get());

  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, true, 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureOnMidInitDisconnect) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());
  library_provider_.NotifyLibraryAvailability(true);
  auto init_request = handler.initialize_request().Take();

  DisconnectService();
  EXPECT_FALSE(service_state.Get());
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureForDirectInitializeWithoutBinary) {
  InitializeService();
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureForDirectInitializeWithInvalidPath) {
  library_provider_.set_binary_path(
      base::FilePath(FILE_PATH_LITERAL("../library.so")));
  InitializeService();
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultFailureForDirectInitializeWithoutModelFiles) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/false));
  BindServiceFactory();
  base::test::TestFuture<void> connection_reset;
  handler.set_on_connection_reset(connection_reset.GetCallback());
  InitializeService();
  EXPECT_TRUE(connection_reset.Wait());
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultSuccessOnceForDirectInitialize) {
  ASSERT_NO_FATAL_FAILURE(CreateComponentFolder(/*with_model_files=*/true));
  BindServiceFactory();
  InitializeService();
  std::get<2>(handler.initialize_request().Take()).Run(true);

  // A second direct call while already bound is skipped.
  InitializeService();
  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, true, 1);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       RecordsRequestResultWhenDirectInitializeRunsDuringDownload) {
  base::test::TestFuture<bool> service_state;
  GetServiceStateAsync(service_state.GetCallback());

  InitializeService();
  EXPECT_FALSE(service_state.Get());

  histogram_tester_.ExpectUniqueSample(kRequestResultMetric, false, 2);
}

TEST_F(ScreenAIServiceShutdownHandlerTest,
       DoesNotRecordRequestResultWhenDestroyedWhilePending) {
  {
    TestScreenAIServiceHandler other_handler(&library_provider_);
    other_handler.GetServiceStateAsync(base::DoNothing());
  }
  histogram_tester_.ExpectTotalCount(kRequestResultMetric, 0);
}

TEST(ScreenAIComponentFilesTest, RejectsPathsOutsideOfComponentFolder) {
  const base::FilePath kFilesList(kFilesListFileName);
  // ComponentFiles closes its files on the thread pool. `temp_dir` is declared
  // first, so that the task environment runs these tasks before the folder is
  // deleted.
  base::ScopedTempDir temp_dir;
  base::test::TaskEnvironment task_environment;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  const base::FilePath component_folder =
      temp_dir.GetPath().AppendASCII("component");
  ASSERT_TRUE(base::CreateDirectory(component_folder));
  ASSERT_TRUE(base::WriteFile(component_folder.AppendASCII("model"), "data"));
  ASSERT_TRUE(base::WriteFile(temp_dir.GetPath().AppendASCII("other"), "data"));
  const base::FilePath binary_path = component_folder.AppendASCII("library");

  ASSERT_TRUE(base::WriteFile(component_folder.Append(kFilesList), "model\n"));
  EXPECT_EQ(ComponentFiles(binary_path, kFilesList).model_files_.size(), 1u);

  ASSERT_TRUE(base::WriteFile(component_folder.Append(kFilesList),
                              "model\n../other\n"));
  EXPECT_TRUE(ComponentFiles(binary_path, kFilesList).model_files_.empty());

  ASSERT_TRUE(
      base::WriteFile(component_folder.Append(kFilesList),
                      temp_dir.GetPath().AppendASCII("other").AsUTF8Unsafe()));
  EXPECT_TRUE(ComponentFiles(binary_path, kFilesList).model_files_.empty());
}

}  // namespace screen_ai
