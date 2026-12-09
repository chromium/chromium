// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/printing/print_job.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/printing/print_job_worker.h"
#include "chrome/browser/printing/printer_query.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/test/browser_task_environment.h"
#include "printing/mojom/print.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include "base/containers/span.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/ref_counted_memory.h"
#include "base/notreached.h"
#include "base/test/test_future.h"
#include "chrome/browser/printing/pdf_to_emf_converter.h"
#include "chrome/browser/printing/print_job_manager.h"
#include "chrome/browser/printing/printing_service.h"
#include "chrome/services/printing/public/mojom/pdf_to_emf_converter.mojom.h"
#include "chrome/services/printing/public/mojom/printing_service.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "printing/buildflags/buildflags.h"
#include "printing/pdf_render_settings.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#endif

namespace printing {

namespace {

class TestPrintJobWorker : public PrintJobWorker {
 public:
  TestPrintJobWorker(
      std::unique_ptr<PrintingContext::Delegate> printing_context_delegate,
      std::unique_ptr<PrintingContext> printing_context,
      PrintJob* print_job)
      : PrintJobWorker(std::move(printing_context_delegate),
                       std::move(printing_context),
                       print_job) {}
  ~TestPrintJobWorker() override = default;
  friend class TestQuery;
};

class TestQuery : public PrinterQuery {
 public:
  TestQuery() : PrinterQuery(content::GlobalRenderFrameHostId()) {}

  void GetSettingsDone(base::OnceClosure callback,
                       std::optional<bool> maybe_is_modifiable,
                       std::unique_ptr<PrintSettings> new_settings,
                       mojom::ResultCode result) override {
    FAIL();
  }

  TestQuery(const TestQuery&) = delete;
  TestQuery& operator=(const TestQuery&) = delete;

  ~TestQuery() override = default;

  std::unique_ptr<PrintJobWorker> TransferContextToNewWorker(
      PrintJob* print_job) override {
    // We're screwing up here since we're calling worker from the main thread.
    // That's fine for testing. It is actually simulating PrinterQuery behavior.
    auto worker = std::make_unique<TestPrintJobWorker>(
        std::move(printing_context_delegate_), std::move(printing_context_),
        print_job);
    worker->printing_context()->UseDefaultSettings();
    SetSettingsForTest(worker->printing_context()->TakeAndResetSettings());

    return std::move(worker);
  }
};

class TestPrintJob : public PrintJob {
 public:
  explicit TestPrintJob(bool* check) : check_(check) {}

 private:
  ~TestPrintJob() override { *check_ = true; }
  const raw_ptr<bool> check_;
};

#if BUILDFLAG(IS_WIN)
class TestPrintJobObserver : public PrintJob::Observer {
 public:
  explicit TestPrintJobObserver(PrintJob* job) : job_(job) {
    job_->AddObserver(*this);
  }

  ~TestPrintJobObserver() override {
    if (job_) {
      job_->RemoveObserver(*this);
    }
  }

  // PrintJob::Observer:
  void OnFailed() override { failed_future_.SetValue(); }

  void OnDestruction() override {
    job_ = nullptr;
    destroyed_future_.SetValue();
  }

  bool failed() const { return failed_future_.IsReady(); }
  [[nodiscard]] bool WaitForFailure() { return failed_future_.Wait(); }
  [[nodiscard]] bool WaitForDestruction() { return destroyed_future_.Wait(); }

 private:
  raw_ptr<PrintJob> job_;
  base::test::TestFuture<void> failed_future_;
  base::test::TestFuture<void> destroyed_future_;
};

class FakePdfToEmfConverter : public mojom::PdfToEmfConverter {
 public:
  FakePdfToEmfConverter() = default;
  ~FakePdfToEmfConverter() override = default;

  // mojom::PdfToEmfConverter:
  void ConvertPage(uint32_t page_index, ConvertPageCallback callback) override {
    NOTREACHED();
  }
  void SetWebContentsURL(const GURL& url) override {}
  void SetUseSkiaRendererPolicy(bool use_skia) override {}
};

class FakePdfToEmfConverterFactory : public mojom::PdfToEmfConverterFactory {
 public:
  explicit FakePdfToEmfConverterFactory(uint32_t page_count)
      : page_count_(page_count) {}
  ~FakePdfToEmfConverterFactory() override = default;

  // mojom::PdfToEmfConverterFactory:
  void CreateConverter(base::ReadOnlySharedMemoryRegion pdf_region,
                       const PdfRenderSettings& render_settings,
                       CreateConverterCallback callback) override {
    std::move(callback).Run(converter_receiver_.BindNewPipeAndPassRemote(),
                            page_count_);
  }

 private:
  const uint32_t page_count_;
  FakePdfToEmfConverter converter_;
  mojo::Receiver<mojom::PdfToEmfConverter> converter_receiver_{&converter_};
};

class FakePrintingService : public mojom::PrintingService {
 public:
  explicit FakePrintingService(uint32_t page_count) : factory_(page_count) {
    SetPrintingServiceForTesting(receiver_.BindNewPipeAndPassRemote());
  }
  FakePrintingService(const FakePrintingService&) = delete;
  FakePrintingService& operator=(const FakePrintingService&) = delete;
  ~FakePrintingService() override {
    SetPrintingServiceForTesting(mojo::NullRemote());
  }

 private:
  // mojom::PrintingService:
#if BUILDFLAG(ENABLE_PRINT_PREVIEW)
  void BindPdfNupConverter(
      mojo::PendingReceiver<mojom::PdfNupConverter> receiver) override {
    NOTREACHED();
  }
  void BindPdfToPwgRasterConverter(
      mojo::PendingReceiver<mojom::PdfToPwgRasterConverter> receiver) override {
    NOTREACHED();
  }
#endif
  void BindPdfToEmfConverterFactory(
      mojo::PendingReceiver<mojom::PdfToEmfConverterFactory> receiver)
      override {
    factory_receiver_.Bind(std::move(receiver));
  }

  FakePdfToEmfConverterFactory factory_;
  mojo::Receiver<mojom::PdfToEmfConverterFactory> factory_receiver_{&factory_};
  mojo::Receiver<mojom::PrintingService> receiver_{this};
};
#endif  // BUILDFLAG(IS_WIN)

}  // namespace

TEST(PrintJobTest, SimplePrint) {
  // Test the multi-threaded nature of PrintJob to make sure we can use it with
  // known lifetime.

  content::BrowserTaskEnvironment task_environment;
  bool check = false;
  scoped_refptr<PrintJob> job(base::MakeRefCounted<TestPrintJob>(&check));
  job->Initialize(std::make_unique<TestQuery>(), std::u16string(), 1);
#if BUILDFLAG(IS_CHROMEOS)
  job->SetSource(PrintJob::Source::kPrintPreview, /*source_id=*/"");
#endif  // BUILDFLAG(IS_CHROMEOS)
  job->Stop();
  while (job->document()) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_FALSE(job->document());
  job.reset();
  while (!check) {
    base::RunLoop().RunUntilIdle();
  }
  EXPECT_TRUE(check);
}

TEST(PrintJobTest, SimplePrintLateInit) {
  bool check = false;
  content::BrowserTaskEnvironment task_environment;
  scoped_refptr<PrintJob> job(base::MakeRefCounted<TestPrintJob>(&check));
  job.reset();
  EXPECT_TRUE(check);
}

#if BUILDFLAG(IS_WIN)
TEST(PrintJobTest, PageRangeMapping) {
  content::BrowserTaskEnvironment task_environment;

  int page_count = 4;
  std::vector<uint32_t> input_full = {0, 1, 2, 3};
  std::vector<uint32_t> expected_output_full = {0, 1, 2, 3};
  EXPECT_EQ(expected_output_full,
            PrintJob::GetFullPageMapping(input_full, page_count));

  std::vector<uint32_t> input_12 = {1, 2};
  std::vector<uint32_t> expected_output_12 = {kInvalidPageIndex, 1, 2,
                                              kInvalidPageIndex};
  EXPECT_EQ(expected_output_12,
            PrintJob::GetFullPageMapping(input_12, page_count));

  std::vector<uint32_t> input_03 = {0, 3};
  std::vector<uint32_t> expected_output_03 = {0, kInvalidPageIndex,
                                              kInvalidPageIndex, 3};
  EXPECT_EQ(expected_output_03,
            PrintJob::GetFullPageMapping(input_03, page_count));

  std::vector<uint32_t> input_0 = {0};
  std::vector<uint32_t> expected_output_0 = {
      0, kInvalidPageIndex, kInvalidPageIndex, kInvalidPageIndex};
  EXPECT_EQ(expected_output_0,
            PrintJob::GetFullPageMapping(input_0, page_count));

  std::vector<uint32_t> input_invalid = {4, 100};
  std::vector<uint32_t> expected_output_invalid = {
      kInvalidPageIndex, kInvalidPageIndex, kInvalidPageIndex,
      kInvalidPageIndex};
  EXPECT_EQ(expected_output_invalid,
            PrintJob::GetFullPageMapping(input_invalid, page_count));
}

TEST(PrintJobTest, StartConversionInitFailure) {
  content::BrowserTaskEnvironment task_environment;
  PrintJobManager print_job_manager;
  auto job = base::MakeRefCounted<PrintJob>(&print_job_manager);
  TestPrintJobObserver observer(job.get());

  job->Initialize(std::make_unique<TestQuery>(), std::u16string(),
                  /*page_count=*/1);
  // Pass empty data so ReadOnlySharedMemoryRegion::Create() fails during init.
  job->StartConversionToNativeFormat(
      base::MakeRefCounted<base::RefCountedStaticMemory>(), gfx::Size(100, 100),
      gfx::Rect(0, 0, 100, 100), gfx::Point(), GURL());
  EXPECT_FALSE(observer.failed());
  EXPECT_TRUE(observer.WaitForFailure());

  job.reset();
  EXPECT_TRUE(observer.WaitForDestruction());
}

TEST(PrintJobTest, StartConversionGetPageFailure) {
  content::BrowserTaskEnvironment task_environment;
  FakePrintingService fake_printing_service(/*page_count=*/2);
  ScopedSimulateFailureGettingPageForTests fail_getting_page;

  PrintJobManager print_job_manager;
  auto job = base::MakeRefCounted<PrintJob>(&print_job_manager);
  TestPrintJobObserver observer(job.get());

  job->Initialize(std::make_unique<TestQuery>(), std::u16string(),
                  /*page_count=*/2);
  job->StartConversionToNativeFormat(
      base::MakeRefCounted<base::RefCountedStaticMemory>(
          base::byte_span_from_cstring("dummy pdf")),
      gfx::Size(100, 100), gfx::Rect(0, 0, 100, 100), gfx::Point(), GURL());
  EXPECT_FALSE(observer.failed());
  EXPECT_TRUE(observer.WaitForFailure());

  job.reset();
  EXPECT_TRUE(observer.WaitForDestruction());
}
#endif  // BUILDFLAG(IS_WIN)

}  // namespace printing
