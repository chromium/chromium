// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/screen_ai/pref_names.h"
#include "chrome/browser/screen_ai/screen_ai_install_state.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler.h"
#include "components/accessibility/main_content_extraction/main_content_extraction_service_handler_factory.h"
#include "components/accessibility/ocr/ocr_service_handler.h"
#include "components/accessibility/ocr/ocr_service_handler_factory.h"
#include "components/accessibility/screen_ai/resource_monitor.h"
#include "components/accessibility/screen_ai/screen_ai_service_handler_base.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_test.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "services/screen_ai/public/cpp/utilities.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_features.mojom-features.h"

namespace {

enum class LibraryAvailablity {
  kAvailable,
  kAvailableWithDelay,
  kNotAvailable,
};

enum class Service {
  kMainContentExtraction,
  kOCR,
};

class ResultsWaiter {
 public:
  ResultsWaiter() = default;
  ~ResultsWaiter() = default;

  void OnResultsCallback(bool successful) {
    result_ = successful;
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void WaitForResult() {
    if (result_) {
      return;
    }

    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void ResetResult() { result_ = std::nullopt; }

  bool GetResult() {
    EXPECT_TRUE(result_);
    return *result_;
  }

  base::WeakPtr<ResultsWaiter> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 protected:
  std::optional<bool> result_;
  base::OnceClosure quit_closure_;

  base::WeakPtrFactory<ResultsWaiter> weak_ptr_factory_{this};
};

base::FilePath GetComponentBinaryPath() {
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)
  return screen_ai::GetComponentBinaryPathForTests();
#else
  NOTREACHED() << "Test library is used on a not-suppported platform.";
#endif
}

}  // namespace

namespace screen_ai {

class ScreenAIServiceHandlerTest
    : public InProcessBrowserTest,
      public testing::WithParamInterface<
          std::tuple<LibraryAvailablity, bool, bool>> {
 public:
  ScreenAIServiceHandlerTest() {
    std::vector<base::test::FeatureRef> enabled;
    std::vector<base::test::FeatureRef> disabled;

    if (IsOCREnabled()) {
      enabled.push_back(ax::mojom::features::kScreenAIOCREnabled);
    } else {
      disabled.push_back(ax::mojom::features::kScreenAIOCREnabled);
    }

    if (IsMainContentExtractionEnabled()) {
      enabled.push_back(
          ax::mojom::features::kScreenAIMainContentExtractionEnabled);
    } else {
      disabled.push_back(
          ax::mojom::features::kScreenAIMainContentExtractionEnabled);
    }

    if (IsLibraryAvailableAtStartUp() || IsLibraryAvailableLater()) {
      enabled.push_back(::features::kScreenAITestMode);
    }

    feature_list_.InitWithFeatures(enabled, disabled);
  }

  ~ScreenAIServiceHandlerTest() override = default;

  bool IsLibraryAvailableAtStartUp() {
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)
    return std::get<0>(GetParam()) == LibraryAvailablity::kAvailable;
#else
    return false;
#endif
  }

  bool IsLibraryAvailableLater() {
#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)
    return std::get<0>(GetParam()) == LibraryAvailablity::kAvailableWithDelay;
#else
    return false;
#endif
  }

  bool IsOCREnabled() { return std::get<1>(GetParam()); }
  bool IsMainContentExtractionEnabled() { return std::get<2>(GetParam()); }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    if (IsLibraryAvailableAtStartUp()) {
      base::FilePath library_path = GetComponentBinaryPath();
      CHECK(!library_path.empty());
      CHECK(base::PathExists(library_path));
      ScreenAIInstallState::GetInstance()->SetComponentFolder(
          library_path.DirName());
    } else if (IsLibraryAvailableLater()) {
      // Assume library download has failed before, but will succeed once it's
      // asked again.
      ScreenAIInstallState::GetInstance()->SetState(
          ScreenAIInstallState::State::kDownloadFailed);
    }
  }

  void GetServiceStateAsync(Service service, ServiceStateCallback callback) {
    GetHandler(service)->GetServiceStateAsync(std::move(callback));
  }

  bool IsConnectionBound(Service service) {
    return GetHandler(service)->IsConnectionBoundForTesting();
  }

  void GetServiceStateAndWaitForResult(Service service) {
    waiter_.ResetResult();
    GetServiceStateAsync(service,
                         base::BindOnce(&ResultsWaiter::OnResultsCallback,
                                        waiter_.GetWeakPtr()));
    SimulateDownload();
    waiter_.WaitForResult();
  }

  void SimulateDownload() {
    if (IsLibraryAvailableAtStartUp()) {
      return;
    }

    if (IsLibraryAvailableLater()) {
      if (!ScreenAIInstallState::GetInstance()->IsComponentAvailable()) {
        base::ThreadPool::PostTaskAndReplyWithResult(
            FROM_HERE,
            {base::MayBlock(), base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
            base::BindOnce(&GetComponentBinaryPath),
            base::BindOnce([](const base::FilePath component_path) {
              ScreenAIInstallState::GetInstance()->SetComponentFolder(
                  component_path.DirName());
            }));
      }

      return;
    }

    ScreenAIInstallState::GetInstance()->SetState(
        ScreenAIInstallState::State::kDownloadFailed);
  }

  bool ExpectedInitializationResult(Service service) {
    if (!IsLibraryAvailableAtStartUp() && !IsLibraryAvailableLater()) {
      return false;
    }

    switch (service) {
      case Service::kOCR:
        return IsOCREnabled();

      case Service::kMainContentExtraction:
        return IsMainContentExtractionEnabled();
    }
  }

  ScreenAIServiceHandlerBase* GetHandler(Service service) {
    switch (service) {
      case Service::kMainContentExtraction:
        return MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
            browser()->GetProfile());
      case Service::kOCR:
        return OcrServiceHandlerFactory::GetForBrowserContext(
            browser()->GetProfile());
    }
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  ResultsWaiter waiter_;
};

IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest, OCRInitialization) {
  Service service = Service::kOCR;

  GetServiceStateAndWaitForResult(service);

  bool expected_result = ExpectedInitializationResult(service);
  EXPECT_EQ(waiter_.GetResult(), expected_result);
  EXPECT_EQ(IsConnectionBound(service), expected_result);

  // What about the second time?
  GetServiceStateAndWaitForResult(service);
  EXPECT_EQ(waiter_.GetResult(), expected_result);
}

IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest,
                       MainContentExtractionInitialization) {
  Service service = Service::kMainContentExtraction;

  GetServiceStateAndWaitForResult(service);

  bool expected_result = ExpectedInitializationResult(service);
  EXPECT_EQ(waiter_.GetResult(), expected_result);
  EXPECT_EQ(IsConnectionBound(service), expected_result);

  // What about the second time?
  GetServiceStateAndWaitForResult(service);
  EXPECT_EQ(waiter_.GetResult(), expected_result);
}

IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest, MixedInitialization) {
  Service service = Service::kMainContentExtraction;
  GetServiceStateAndWaitForResult(service);
  EXPECT_EQ(waiter_.GetResult(), ExpectedInitializationResult(service));

  service = Service::kOCR;
  GetServiceStateAndWaitForResult(service);
  EXPECT_EQ(waiter_.GetResult(), ExpectedInitializationResult(service));
}

// Tests if asking for initialization of a second service before getting the
// result of the first one passes.
IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest,
                       MixedInitializationWithoutWait) {
  Service service1 = Service::kOCR;
  Service service2 = Service::kMainContentExtraction;

  ResultsWaiter waiter1;
  ResultsWaiter waiter2;

  GetServiceStateAsync(
      service1,
      base::BindOnce(&ResultsWaiter::OnResultsCallback, waiter1.GetWeakPtr()));
  GetServiceStateAsync(
      service2,
      base::BindOnce(&ResultsWaiter::OnResultsCallback, waiter2.GetWeakPtr()));

  SimulateDownload();

  waiter1.WaitForResult();
  waiter2.WaitForResult();

  EXPECT_EQ(waiter1.GetResult(), ExpectedInitializationResult(service1));
  EXPECT_EQ(waiter2.GetResult(), ExpectedInitializationResult(service2));
}

// Tests if repeated asking for initialization of a service before getting the
// result of the first request passes.
IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest,
                       RepeatedInitializationWithoutWait) {
  Service service = Service::kOCR;

  ResultsWaiter waiter1;
  ResultsWaiter waiter2;

  GetServiceStateAsync(
      service,
      base::BindOnce(&ResultsWaiter::OnResultsCallback, waiter1.GetWeakPtr()));
  GetServiceStateAsync(
      service,
      base::BindOnce(&ResultsWaiter::OnResultsCallback, waiter2.GetWeakPtr()));

  SimulateDownload();

  waiter1.WaitForResult();
  waiter2.WaitForResult();

  EXPECT_EQ(waiter1.GetResult(), ExpectedInitializationResult(service));
  EXPECT_EQ(waiter2.GetResult(), ExpectedInitializationResult(service));
}

// Tests that the browser can shut down while a request waits for the library.
// The library provider is never destroyed, so it has to stop observing the
// install state when the request goes away with the profile. Otherwise the
// install state would still observe the component updater at shutdown
// (crbug.com/573217746).
IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest, ShutdownWithPendingRequest) {
  // A request only waits for the library when the library has to be
  // downloaded and the download can start.
  if (IsLibraryAvailableAtStartUp() || !IsOCREnabled() ||
      !ScreenAIInstallState::IsDeviceCompatible()) {
    return;
  }

  GetServiceStateAsync(Service::kOCR, base::DoNothing());

  // The request has started the download and waits for it.
  EXPECT_EQ(ScreenAIInstallState::GetInstance()->get_state(),
            ScreenAIInstallState::State::kDownloading);
}

// Tests that a caller can ask for a service again from the callback that tells
// it that the service is not available. This also holds when that callback
// runs before the first request returns.
IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest,
                       RequestFromCallbackOfFailedRequest) {
  // The requests below only fail when the library has to be downloaded.
  if (IsLibraryAvailableAtStartUp() || !IsOCREnabled()) {
    return;
  }

  // Normally a request waits for the download to end. The download does not
  // start for a device that cannot run the library, so here each request fails
  // as soon as it asks for the library.
  ScreenAIInstallState::SetDeviceCompatibleForTesting(false);

  ResultsWaiter second_request_waiter;
  GetServiceStateAsync(
      Service::kOCR, base::BindLambdaForTesting([&](bool successful) {
        EXPECT_FALSE(successful);
        GetServiceStateAsync(
            Service::kOCR, base::BindOnce(&ResultsWaiter::OnResultsCallback,
                                          second_request_waiter.GetWeakPtr()));
      }));

  second_request_waiter.WaitForResult();
  EXPECT_FALSE(second_request_waiter.GetResult());
}

// Tests that the use of a service is recorded for a regular profile, and not
// for an off-the-record profile.
IN_PROC_BROWSER_TEST_P(ScreenAIServiceHandlerTest,
                       OffTheRecordProfileDoesNotRecordUsage) {
  // The use of the library is recorded when a service is launched, which needs
  // the library. The test launches both services, so it runs once, when both
  // are enabled.
  if (!IsLibraryAvailableAtStartUp() || !IsOCREnabled() ||
      !IsMainContentExtractionEnabled()) {
    return;
  }

  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(
      local_state->GetTime(prefs::kScreenAILastUsedTimePrefName).is_null());

  Profile* off_the_record_profile =
      browser()->GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  waiter_.ResetResult();
  OcrServiceHandlerFactory::GetForBrowserContext(off_the_record_profile)
      ->GetServiceStateAsync(base::BindOnce(&ResultsWaiter::OnResultsCallback,
                                            waiter_.GetWeakPtr()));
  waiter_.WaitForResult();
  ASSERT_TRUE(waiter_.GetResult());
  EXPECT_TRUE(
      local_state->GetTime(prefs::kScreenAILastUsedTimePrefName).is_null());

  waiter_.ResetResult();
  MainContentExtractionServiceHandlerFactory::GetForBrowserContext(
      off_the_record_profile)
      ->GetServiceStateAsync(base::BindOnce(&ResultsWaiter::OnResultsCallback,
                                            waiter_.GetWeakPtr()));
  waiter_.WaitForResult();
  ASSERT_TRUE(waiter_.GetResult());
  EXPECT_TRUE(
      local_state->GetTime(prefs::kScreenAILastUsedTimePrefName).is_null());

  GetServiceStateAndWaitForResult(Service::kOCR);
  ASSERT_TRUE(waiter_.GetResult());
  EXPECT_FALSE(
      local_state->GetTime(prefs::kScreenAILastUsedTimePrefName).is_null());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ScreenAIServiceHandlerTest,
    ::testing::Combine(testing::Values(LibraryAvailablity::kAvailable,
                                       LibraryAvailablity::kAvailableWithDelay,
                                       LibraryAvailablity::kNotAvailable),
                       testing::Bool(),
                       testing::Bool()),
    [](const testing::TestParamInfo<std::tuple<LibraryAvailablity, bool, bool>>&
           info) {
      return base::StringPrintf(
          "Library_%s_OCR_%s_MCE_%s",
          std::get<0>(info.param) == LibraryAvailablity::kAvailable
              ? "Available"
              : (std::get<0>(info.param) ==
                         LibraryAvailablity::kAvailableWithDelay
                     ? "AvailableWithDelay"
                     : "NotAvailable"),
          std::get<1>(info.param) ? "Enabled" : "Disabled",
          std::get<2>(info.param) ? "Enabled" : "Disabled");
    });

#if BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)

// A browser where the library is available and OCR is enabled.
class ScreenAIResourceMonitorTest : public InProcessBrowserTest {
 public:
  ScreenAIResourceMonitorTest() {
    feature_list_.InitWithFeatures({ax::mojom::features::kScreenAIOCREnabled,
                                    ::features::kScreenAITestMode},
                                   {});
  }

  // InProcessBrowserTest:
  void SetUpOnMainThread() override {
    base::FilePath library_path = GetComponentBinaryPath();
    CHECK(!library_path.empty());
    CHECK(base::PathExists(library_path));
    ScreenAIInstallState::GetInstance()->SetComponentFolder(
        library_path.DirName());
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Tests that the resource monitor of each service measures the process of its
// own service. The OCR services of a profile and of its off-the-record profile
// run in two processes with the same name.
IN_PROC_BROWSER_TEST_F(ScreenAIResourceMonitorTest,
                       ResourceMonitorsMeasureTheirOwnProcess) {
  Profile* profile = browser()->GetProfile();
  OcrServiceHandler* handler =
      OcrServiceHandlerFactory::GetForBrowserContext(profile);
  OcrServiceHandler* off_the_record_handler =
      OcrServiceHandlerFactory::GetForBrowserContext(
          profile->GetPrimaryOTRProfile(/*create_if_needed=*/true));
  ASSERT_NE(handler, off_the_record_handler);

  // Both services are started at once. A service that is not used shuts down
  // a few seconds after it is ready, so both have to run at the same time.
  handler->GetServiceStateAsync(base::DoNothing());
  off_the_record_handler->GetServiceStateAsync(base::DoNothing());

  // A monitor is created in a task that is posted when its process starts,
  // before its service is ready.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return handler->GetResourceMonitorForTesting() &&
           off_the_record_handler->GetResourceMonitorForTesting();
  }));
  EXPECT_NE(
      handler->GetResourceMonitorForTesting()->GetProcessContextForTesting(),
      off_the_record_handler->GetResourceMonitorForTesting()
          ->GetProcessContextForTesting());
}

#endif  // BUILDFLAG(ENABLE_SCREEN_AI_BROWSERTESTS)

}  // namespace screen_ai
