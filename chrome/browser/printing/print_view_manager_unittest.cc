// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/printing/print_view_manager.h"

#include <memory>
#include <string_view>
#include <utility>

#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/printing/print_job.h"
#include "chrome/browser/printing/print_preview_test.h"
#include "chrome/browser/printing/print_view_manager_base.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/printing/common/print.mojom.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "printing/print_settings.h"
#include "printing/printed_document.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "base/memory/weak_ptr.h"
#include "base/test/test_future.h"
#include "chrome/browser/ash/policy/dlp/dialogs/mock_dlp_warn_notifier.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_manager.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_observer.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_restriction_set.h"
#include "chrome/browser/ash/policy/dlp/dlp_rules_manager.h"
#include "chrome/browser/ash/policy/dlp/test/mock_dlp_content_manager.h"
#include "components/printing/browser/print_attribution.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "url/gurl.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
#include "base/auto_reset.h"
#include "base/values.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/printing/print_job_manager.h"
#include "chrome/browser/printing/print_job_worker.h"
#include "chrome/browser/printing/print_test_utils.h"
#include "chrome/browser/printing/printer_query.h"
#include "content/public/test/test_renderer_host.h"
#include "printing/mojom/print.mojom.h"
#include "printing/print_settings_conversion.h"
#include "printing/units.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#endif  // BUILDFLAG(IS_WIN)

namespace printing {

using PrintViewManagerTest = PrintPreviewTest;

namespace {

#if BUILDFLAG(IS_WIN)
class TestPrintQueriesQueueWin : public PrintQueriesQueue {
 public:
  TestPrintQueriesQueueWin() = default;
  TestPrintQueriesQueueWin(const TestPrintQueriesQueueWin&) = delete;
  TestPrintQueriesQueueWin& operator=(const TestPrintQueriesQueueWin&) = delete;

  // Creates a `TestPrinterQueryWin`. Sets up the printer query with the printer
  // settings indicated by `printable_offset_x_`, `printable_offset_y_`, and
  // `print_driver_type_`.
  std::unique_ptr<PrinterQuery> CreatePrinterQuery(
      content::GlobalRenderFrameHostId rfh_id) override;

  // Sets the printer's printable area offsets to `offset_x` and `offset_y`,
  // which should be in pixels. Used to fill in printer settings that would
  // normally be filled in by the backend `PrintingContext`.
  void SetupPrinterOffsets(int offset_x, int offset_y);

  // Sets the printer type to `type`. Used to fill in printer settings that
  // would normally be filled in by the backend `PrintingContext`.
  void SetupPrinterLanguageType(mojom::PrinterLanguageType type);

 private:
  ~TestPrintQueriesQueueWin() override = default;

  mojom::PrinterLanguageType printer_language_type_;
  int printable_offset_x_;
  int printable_offset_y_;
};

class TestPrinterQueryWin : public PrinterQuery {
 public:
  // Can only be called on the IO thread, since this inherits from
  // `PrinterQuery`.
  explicit TestPrinterQueryWin(content::GlobalRenderFrameHostId rfh_id);
  TestPrinterQueryWin(const TestPrinterQueryWin&) = delete;
  TestPrinterQueryWin& operator=(const TestPrinterQueryWin&) = delete;
  ~TestPrinterQueryWin() override;

  // Updates the current settings with `new_settings` dictionary values. Also
  // fills in the settings with values from `offsets_` and `printer_type_` that
  // would normally be filled in by the `PrintingContext`.
  void SetSettings(base::DictValue new_settings,
                   base::OnceClosure callback) override;

  // Sets `printer_language_type_` to `type`. Should be called before
  // `SetSettings()`.
  void SetPrinterLanguageType(mojom::PrinterLanguageType type);

  // Sets printer offsets to `offset_x` and `offset_y`, which should be in DPI.
  // Should be called before `SetSettings()`.
  void SetPrintableAreaOffsets(int offset_x, int offset_y);

 private:
  std::optional<gfx::Point> offsets_;
  std::optional<mojom::PrinterLanguageType> printer_language_type_;
};

std::unique_ptr<PrinterQuery> TestPrintQueriesQueueWin::CreatePrinterQuery(
    content::GlobalRenderFrameHostId rfh_id) {
  auto test_query = std::make_unique<TestPrinterQueryWin>(rfh_id);
  test_query->SetPrinterLanguageType(printer_language_type_);
  test_query->SetPrintableAreaOffsets(printable_offset_x_, printable_offset_y_);
  return test_query;
}

void TestPrintQueriesQueueWin::SetupPrinterOffsets(int offset_x, int offset_y) {
  printable_offset_x_ = offset_x;
  printable_offset_y_ = offset_y;
}

void TestPrintQueriesQueueWin::SetupPrinterLanguageType(
    mojom::PrinterLanguageType type) {
  printer_language_type_ = type;
}

TestPrinterQueryWin::TestPrinterQueryWin(
    content::GlobalRenderFrameHostId rfh_id)
    : PrinterQuery(rfh_id) {}

TestPrinterQueryWin::~TestPrinterQueryWin() = default;

void TestPrinterQueryWin::SetSettings(base::DictValue new_settings,
                                      base::OnceClosure callback) {
  DCHECK(offsets_);
  DCHECK(printer_language_type_);
  std::unique_ptr<PrintSettings> settings =
      PrintSettingsFromJobSettings(new_settings);
  mojom::ResultCode result = mojom::ResultCode::kSuccess;
  if (!settings) {
    settings = std::make_unique<PrintSettings>();
    result = mojom::ResultCode::kFailed;
  }

  float device_microns_per_device_unit =
      static_cast<float>(kMicronsPerInch) / settings->device_units_per_inch();
  gfx::Size paper_size =
      gfx::Size(settings->requested_media().size_microns.width() /
                    device_microns_per_device_unit,
                settings->requested_media().size_microns.height() /
                    device_microns_per_device_unit);
  gfx::Rect paper_rect(0, 0, paper_size.width(), paper_size.height());
  paper_rect.Inset(gfx::Insets::VH(offsets_->y(), offsets_->x()));
  settings->SetPrinterPrintableArea(paper_size, paper_rect, true);
  settings->set_printer_language_type(*printer_language_type_);

  GetSettingsDone(std::move(callback), /*maybe_is_modifiable=*/std::nullopt,
                  std::move(settings), result);
}

void TestPrinterQueryWin::SetPrinterLanguageType(
    mojom::PrinterLanguageType type) {
  printer_language_type_ = type;
}

void TestPrinterQueryWin::SetPrintableAreaOffsets(int offset_x, int offset_y) {
  offsets_ = gfx::Point(offset_x, offset_y);
}

class TestPrintJobWin : public PrintJob {
 public:
  // Create an empty `PrintJob`. When initializing with this constructor,
  // post-constructor initialization must be done with `Initialize()`.
  TestPrintJobWin() = default;

  // Getters for values stored by `TestPrintJobWin` in Start...Converter
  // functions.
  const gfx::Size& page_size() const { return page_size_; }
  const gfx::Rect& content_area() const { return content_area_; }
  const gfx::Point& physical_offsets() const { return physical_offsets_; }
  mojom::PrinterLanguageType type() const { return type_; }

  // All remaining functions are `PrintJob` implementation.
  void Initialize(std::unique_ptr<PrinterQuery> query,
                  const std::u16string& name,
                  uint32_t page_count) override {
    // Since we do not actually print in these tests, just let this get
    // destroyed when this function exits.
    std::unique_ptr<PrintJobWorker> worker =
        query->TransferContextToNewWorker(nullptr);
    set_rfh_id_for_testing(query->rfh_id());

    scoped_refptr<PrintedDocument> new_doc =
        base::MakeRefCounted<PrintedDocument>(query->ExtractSettings(), name,
                                              query->cookie());

    new_doc->set_page_count(page_count);
    UpdatePrintedDocument(new_doc.get());
  }

  // Sets `job_pending_` to true.
  void StartPrinting() override { set_job_pending_for_testing(true); }

  // Sets `job_pending_` to false and deletes the worker.
  void Stop() override { set_job_pending_for_testing(false); }

  // Sets `job_pending_` to false and deletes the worker.
  void Cancel() override { set_job_pending_for_testing(false); }

  void OnFailed() override {}

  void OnDocDone(int job_id, PrintedDocument* document) override {}

  // Intentional no-op, returns true.
  bool FlushJob(base::TimeDelta timeout) override { return true; }

  // These functions fill in the corresponding member variables based on the
  // arguments passed in.
  void StartPdfToEmfConversion(scoped_refptr<base::RefCountedMemory> bytes,
                               const gfx::Size& page_size,
                               const gfx::Rect& content_area,
                               const GURL& url) override {
    page_size_ = page_size;
    content_area_ = content_area;
    type_ = mojom::PrinterLanguageType::kNone;
  }

  void StartPdfToPostScriptConversion(
      scoped_refptr<base::RefCountedMemory> bytes,
      const gfx::Rect& content_area,
      const gfx::Point& physical_offsets,
      bool ps_level2,
      const GURL& url) override {
    content_area_ = content_area;
    physical_offsets_ = physical_offsets;
    type_ = ps_level2 ? mojom::PrinterLanguageType::kPostscriptLevel2
                      : mojom::PrinterLanguageType::kPostscriptLevel3;
  }

  void StartPdfToTextConversion(scoped_refptr<base::RefCountedMemory> bytes,
                                const gfx::Size& page_size,
                                const GURL& url) override {
    page_size_ = page_size;
    type_ = mojom::PrinterLanguageType::kTextOnly;
  }

 private:
  ~TestPrintJobWin() override { set_job_pending_for_testing(false); }

  gfx::Size page_size_;
  gfx::Rect content_area_;
  gfx::Point physical_offsets_;
  mojom::PrinterLanguageType type_;
};
#endif  // BUILDFLAG(IS_WIN)

class TestPrintViewManagerForSystemDialogPrint : public PrintViewManager {
 public:
  explicit TestPrintViewManagerForSystemDialogPrint(
      content::WebContents* web_contents)
      : PrintViewManager(web_contents) {}
  ~TestPrintViewManagerForSystemDialogPrint() override = default;

  // PrintViewManager:
  void PrintForSystemDialogImpl() override {
    // There has to be a target frame so DidShowPrintDialog() does not crash.
    // Manually set it, as there is no IPC in progress.
    print_manager_host_receivers_for_testing().SetCurrentTargetFrameForTesting(
        web_contents()->GetPrimaryMainFrame());
    DidShowPrintDialog();
    print_manager_host_receivers_for_testing().SetCurrentTargetFrameForTesting(
        nullptr);
  }
};

#if BUILDFLAG(IS_CHROMEOS)
class TestDlpContentManager : public policy::MockDlpContentManager {
 public:
  using policy::DlpContentManager::SetWarnNotifierForTesting;
  using policy::DlpContentManager::UpdateConfidentiality;
};
#endif  // BUILDFLAG(IS_CHROMEOS)

}  // namespace

#if BUILDFLAG(IS_WIN)
class TestPrintViewManagerWin : public PrintViewManagerBase {
 public:
  explicit TestPrintViewManagerWin(content::WebContents* web_contents)
      : PrintViewManagerBase(web_contents) {}
  TestPrintViewManagerWin(const TestPrintViewManagerWin&) = delete;
  TestPrintViewManagerWin& operator=(const TestPrintViewManagerWin&) = delete;

  ~TestPrintViewManagerWin() override {
    // Set this null here. Otherwise, the `PrintViewManagerBase` destructor
    // will try to de-register for notifications that were not registered for
    // in `CreateNewPrintJob()`.
    print_job_ = nullptr;
  }

  // Mostly copied from `PrintViewManager::PrintPreviewNow()`. We can't
  // override `PrintViewManager` since it is a user data class.
  bool PrintPreviewNow(content::RenderFrameHost* rfh, bool has_selection) {
    // Don't print / print preview crashed tabs.
    if (IsCrashed())
      return false;

    mojo::AssociatedRemote<mojom::PrintRenderFrame> print_render_frame;
    rfh->GetRemoteAssociatedInterfaces()->GetInterface(&print_render_frame);
    print_render_frame->InitiatePrintPreview(
        has_selection);
    return true;
  }

  // Getters for validating arguments to StartPdf...Conversion functions
  const gfx::Size& page_size() { return test_job()->page_size(); }

  const gfx::Rect& content_area() { return test_job()->content_area(); }

  const gfx::Point& physical_offsets() {
    return test_job()->physical_offsets();
  }

  mojom::PrinterLanguageType type() { return test_job()->type(); }

  // Ends the run loop.
  void FakePrintCallback(const base::Value& error) {
    DCHECK(run_loop_);
    run_loop_->Quit();
  }

  // Starts a run loop that quits when the print callback is called to indicate
  // printing is complete.
  void WaitForCallback() {
    base::RunLoop run_loop;
    base::AutoReset<raw_ptr<base::RunLoop>> auto_reset(&run_loop_, &run_loop);
    run_loop.Run();
  }

 protected:
  // Override to create a `TestPrintJobWin` instead of a real one.
  bool SetupNewPrintJob(std::unique_ptr<PrinterQuery> query) override {
    print_job_ = base::MakeRefCounted<TestPrintJobWin>();
    print_job_->Initialize(std::move(query), RenderSourceName(),
                           number_pages());
    return true;
  }
  void GetPrintPreviewParams(GetPrintPreviewParamsCallback callback) override {
    NOTREACHED();
  }
  void SetupScriptedPrintPreview(
      SetupScriptedPrintPreviewCallback callback) override {
    NOTREACHED();
  }
  void ShowScriptedPrintPreview() override { NOTREACHED(); }
  void RequestPrintPreview(
      mojom::RequestPrintPreviewParamsPtr params) override {
    NOTREACHED();
  }
  void CheckForCancel(const base::UnguessableToken& preview_ui_id,
                      int32_t request_id,
                      CheckForCancelCallback callback) override {
    NOTREACHED();
  }
  void SetAccessibilityTree(
      int32_t cookie,
      const ui::AXTreeUpdate& accessibility_tree) override {
    NOTREACHED();
  }

 private:
  TestPrintJobWin* test_job() {
    return static_cast<TestPrintJobWin*>(print_job_.get());
  }

  raw_ptr<base::RunLoop> run_loop_ = nullptr;
};
#endif  // BUILDFLAG(IS_WIN)

TEST_F(PrintViewManagerTest, PrintSubFrameAndDestroy) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* sub_frame =
      content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
          ->AppendChild("child");
  content::RenderFrameHostTester::For(sub_frame)
      ->InitializeRenderFrameIfNeeded();

  PrintViewManager::CreateForWebContents(web_contents());
  PrintViewManager* print_view_manager =
      PrintViewManager::FromWebContents(web_contents());
  ASSERT_TRUE(print_view_manager);
  EXPECT_FALSE(print_view_manager->print_preview_rfh());

  print_view_manager->PrintPreviewNow(sub_frame, false);
  EXPECT_TRUE(print_view_manager->print_preview_rfh());

  content::RenderFrameHostTester::For(sub_frame)->Detach();
  EXPECT_FALSE(print_view_manager->print_preview_rfh());
}

TEST_F(PrintViewManagerTest, PrintForSystemDialog) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForSystemDialogPrint>(
          web_contents());

  ASSERT_TRUE(print_view_manager->PrintPreviewNow(
      web_contents()->GetPrimaryMainFrame(), /*has_selection=*/false));

  base::RunLoop run_loop;
  bool dialog_shown = false;
  EXPECT_TRUE(print_view_manager->PrintForSystemDialogNow(
      base::BindLambdaForTesting([&]() {
        dialog_shown = true;
        run_loop.Quit();
      })));
  run_loop.Run();
  EXPECT_TRUE(dialog_shown);

  print_view_manager->PrintPreviewDone();
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(PrintViewManagerTest, RejectPrintPreviewRequestChecksAttributedTabDlp) {
  std::unique_ptr<content::WebContents> tab_contents = CreateTestWebContents();
  TestDlpContentManager dlp_manager;
  policy::ScopedDlpContentObserverForTesting scoped_dlp_observer(&dlp_manager);
  auto warn_notifier =
      std::make_unique<policy::MockDlpWarnNotifier>(/*should_proceed=*/false);
  auto* warn_notifier_ptr = warn_notifier.get();
  dlp_manager.SetWarnNotifierForTesting(std::move(warn_notifier));

  policy::DlpContentRestrictionSet print_warn;
  print_warn.SetRestriction(policy::DlpContentRestriction::kPrint,
                            policy::DlpRulesManager::Level::kWarn,
                            GURL("https://example.com"));

  PrintViewManager print_view_manager(web_contents());
  auto is_print_allowed = [&]() -> bool {
    base::test::TestFuture<bool> should_proceed;
    print_view_manager.RejectPrintPreviewRequestIfRestricted(
        web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
        should_proceed.GetCallback());
    return should_proceed.Take();
  };

  // Unassociated `WebContents` checks its own DLP restrictions.
  dlp_manager.UpdateConfidentiality(web_contents(), print_warn);
  EXPECT_CALL(*warn_notifier_ptr, ShowDlpWarningDialog);
  EXPECT_FALSE(is_print_allowed());
  testing::Mock::VerifyAndClearExpectations(warn_notifier_ptr);

  // Associating `web_contents()` with an unrestricted tab switches DLP checks
  // strictly to `tab_contents` (ignoring restrictions on `web_contents()`).
  tabs::MockTabInterface mock_tab;
  base::WeakPtrFactory<tabs::TabInterface> weak_factory(&mock_tab);
  ON_CALL(mock_tab, GetWeakPtr()).WillByDefault([&]() {
    return weak_factory.GetWeakPtr();
  });
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(tab_contents.get()));
  SetPrintAttributionTab(*web_contents(), mock_tab);

  EXPECT_CALL(*warn_notifier_ptr, ShowDlpWarningDialog).Times(0);
  EXPECT_TRUE(is_print_allowed());
  testing::Mock::VerifyAndClearExpectations(warn_notifier_ptr);

  // Restrictions on `tab_contents` apply even when `web_contents()` itself is
  // unrestricted.
  dlp_manager.UpdateConfidentiality(web_contents(),
                                    policy::DlpContentRestrictionSet());
  dlp_manager.UpdateConfidentiality(tab_contents.get(), print_warn);
  EXPECT_CALL(*warn_notifier_ptr, ShowDlpWarningDialog);
  EXPECT_FALSE(is_print_allowed());
  testing::Mock::VerifyAndClearExpectations(warn_notifier_ptr);

  // Once the attributed tab is gone, the request fails closed without invoking
  // DLP.
  weak_factory.InvalidateWeakPtrs();
  EXPECT_CALL(*warn_notifier_ptr, ShowDlpWarningDialog).Times(0);
  EXPECT_FALSE(is_print_allowed());
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_WIN)
// Verifies that `StartPdfToPostScriptConversion` is called with the correct
// printable area offsets. See crbug.com/41376276.
TEST_F(PrintViewManagerTest, PostScriptHasCorrectOffsets) {
  scoped_refptr<TestPrintQueriesQueueWin> queue =
      base::MakeRefCounted<TestPrintQueriesQueueWin>();

  // Setup PostScript printer with printable area offsets of 0.1in.
  queue->SetupPrinterLanguageType(
      mojom::PrinterLanguageType::kPostscriptLevel2);
  int offset_in_pixels = static_cast<int>(test::kPrinterDpi * 0.1f);
  queue->SetupPrinterOffsets(offset_in_pixels, offset_in_pixels);
  g_browser_process->print_job_manager()->SetQueueForTest(queue);

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerWin>(web_contents());
  PrintViewManager::SetReceiverImplForTesting(print_view_manager.get());

  print_view_manager->PrintPreviewNow(web_contents()->GetPrimaryMainFrame(),
                                      false);

  base::DictValue print_ticket =
      test::GetPrintTicket(mojom::PrinterType::kLocal);
  const char kTestData[] = "abc";
  auto print_data = base::MakeRefCounted<base::RefCountedStaticMemory>(
      base::as_byte_span(kTestData));
  PrinterHandler::PrintCallback callback =
      base::BindOnce(&TestPrintViewManagerWin::FakePrintCallback,
                     base::Unretained(print_view_manager.get()));
  print_view_manager->PrintForPrintPreview(
      std::move(print_ticket), print_data,
      web_contents()->GetPrimaryMainFrame(), std::move(callback));
  print_view_manager->WaitForCallback();

  EXPECT_EQ(gfx::Point(60, 60), print_view_manager->physical_offsets());
  EXPECT_EQ(gfx::Rect(0, 0, 5100, 6600), print_view_manager->content_area());
  EXPECT_EQ(mojom::PrinterLanguageType::kPostscriptLevel2,
            print_view_manager->type());

  PrintViewManager::SetReceiverImplForTesting(nullptr);
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)
namespace {

class TestPrintJobForContentAnalysis : public PrintJob {
 public:
  TestPrintJobForContentAnalysis() = default;
  TestPrintJobForContentAnalysis(const TestPrintJobForContentAnalysis&) =
      delete;
  TestPrintJobForContentAnalysis& operator=(
      const TestPrintJobForContentAnalysis&) = delete;

  void SetDocument(scoped_refptr<PrintedDocument> doc) {
    UpdatePrintedDocument(std::move(doc));
  }

  using PrintJob::set_rfh_id_for_testing;

  void StartPrinting() override { set_job_pending_for_testing(true); }
  void Stop() override { set_job_pending_for_testing(false); }
  void Cancel() override { set_job_pending_for_testing(false); }

#if BUILDFLAG(IS_WIN)
  void StartPdfToEmfConversion(scoped_refptr<base::RefCountedMemory> bytes,
                               const gfx::Size& page_size,
                               const gfx::Rect& content_area,
                               const GURL& url) override {
    printed_data_ = bytes;
  }
  scoped_refptr<base::RefCountedMemory> printed_data() const {
    return printed_data_;
  }
#endif

 protected:
  ~TestPrintJobForContentAnalysis() override {
    set_job_pending_for_testing(false);
  }

#if BUILDFLAG(IS_WIN)
 private:
  scoped_refptr<base::RefCountedMemory> printed_data_;
#endif
};

class FakePrintAnalysisDelegate
    : public enterprise_connectors::ContentAnalysisDelegate {
 public:
  FakePrintAnalysisDelegate(
      content::WebContents* contents,
      Data data,
      CompletionCallback callback,
      enterprise_connectors::DeepScanAccessPoint access_point,
      base::OnceCallback<void(CompletionCallback)> save_callback)
      : ContentAnalysisDelegate(contents,
                                ClearPageRegion(std::move(data)),
                                base::DoNothing(),
                                access_point) {
    std::move(save_callback).Run(std::move(callback));
  }
  FakePrintAnalysisDelegate(const FakePrintAnalysisDelegate&) = delete;
  FakePrintAnalysisDelegate& operator=(const FakePrintAnalysisDelegate&) =
      delete;
  ~FakePrintAnalysisDelegate() override = default;

 private:
  static Data ClearPageRegion(Data data) {
    data.page = base::ReadOnlySharedMemoryRegion();
    return data;
  }
};

class TestPrintViewManagerForContentAnalysis : public PrintViewManagerBase {
 public:
  explicit TestPrintViewManagerForContentAnalysis(
      content::WebContents* web_contents)
      : PrintViewManagerBase(web_contents) {}
  TestPrintViewManagerForContentAnalysis(
      const TestPrintViewManagerForContentAnalysis&) = delete;
  TestPrintViewManagerForContentAnalysis& operator=(
      const TestPrintViewManagerForContentAnalysis&) = delete;
  ~TestPrintViewManagerForContentAnalysis() override { print_job_ = nullptr; }

  void SetPrintJobForTesting(scoped_refptr<PrintJob> print_job) {
    print_job_ = print_job;
  }

  using PrintViewManagerBase::ContentAnalysisBeforePrintingDocument;
  using PrintViewManagerBase::OnJobDone;
  using PrintViewManagerBase::set_content_analysis_before_printing_document;

 protected:
  void GetPrintPreviewParams(GetPrintPreviewParamsCallback callback) override {
    NOTREACHED();
  }
  void SetupScriptedPrintPreview(
      SetupScriptedPrintPreviewCallback callback) override {
    NOTREACHED();
  }
  void ShowScriptedPrintPreview() override { NOTREACHED(); }
  void RequestPrintPreview(
      mojom::RequestPrintPreviewParamsPtr params) override {
    NOTREACHED();
  }
  void CheckForCancel(const base::UnguessableToken& preview_ui_id,
                      int32_t request_id,
                      CheckForCancelCallback callback) override {
    NOTREACHED();
  }
  void SetAccessibilityTree(
      int32_t cookie,
      const ui::AXTreeUpdate& accessibility_tree) override {
    NOTREACHED();
  }
};

mojom::DidPrintDocumentParamsPtr CreateDidPrintDocumentParams(
    int cookie,
    std::string_view data) {
  base::MappedReadOnlyRegion region =
      base::ReadOnlySharedMemoryRegion::Create(data.size());
  EXPECT_TRUE(region.IsValid());
  region.mapping.GetMemoryAsSpan<uint8_t>().copy_prefix_from(
      base::as_byte_span(data));

  auto params = mojom::DidPrintDocumentParams::New();
  params->document_cookie = cookie;
  params->page_size = gfx::Size(100, 100);
  params->content_area = gfx::Rect(0, 0, 100, 100);
  params->physical_offsets = gfx::Point(0, 0);
  params->content = mojom::DidPrintContentParams::New();
  params->content->metafile_data_region = std::move(region.region);
  return params;
}

scoped_refptr<TestPrintJobForContentAnalysis> CreateTestPrintJob(
    int cookie,
    content::GlobalRenderFrameHostId rfh_id) {
  auto test_job = base::MakeRefCounted<TestPrintJobForContentAnalysis>();
  test_job->set_rfh_id_for_testing(rfh_id);
  auto settings = std::make_unique<PrintSettings>();
  settings->set_device_name(u"TestPrinter");
  settings->set_is_modifiable(false);
  auto document = base::MakeRefCounted<PrintedDocument>(std::move(settings),
                                                        u"Doc", cookie);
  test_job->SetDocument(std::move(document));
  return test_job;
}

void SetContentAnalysisFactory(
    enterprise_connectors::ContentAnalysisDelegate::CompletionCallback*
        saved_callback) {
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [saved_callback](
              content::WebContents* contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point)
              -> std::unique_ptr<
                  enterprise_connectors::ContentAnalysisDelegate> {
            return std::make_unique<FakePrintAnalysisDelegate>(
                contents, std::move(data), std::move(callback), access_point,
                base::BindLambdaForTesting(
                    [saved_callback](
                        enterprise_connectors::ContentAnalysisDelegate::
                            CompletionCallback cb) {
                      *saved_callback = std::move(cb);
                    }));
          }));
}

void ExpectPrintedData(TestPrintJobForContentAnalysis& test_job,
                       std::string_view expected) {
#if BUILDFLAG(IS_WIN)
  ASSERT_TRUE(test_job.printed_data());
  ASSERT_GE(test_job.printed_data()->size(), expected.size());
  const std::string_view printed_data(
      reinterpret_cast<const char*>(test_job.printed_data()->data()),
      expected.size());
#else
  ASSERT_TRUE(test_job.document());
  auto doc_data = test_job.document()->GetDocumentData();
  ASSERT_TRUE(doc_data.data.IsValid());
  base::ReadOnlySharedMemoryMapping mapping = doc_data.data.Map();
  ASSERT_TRUE(mapping.IsValid());
  ASSERT_GE(mapping.size(), expected.size());
  const std::string_view printed_data(
      mapping.GetMemoryAsSpan<const char>().data(), expected.size());
#endif
  EXPECT_EQ(expected, printed_data);
}

}  // namespace

using PrintViewManagerBaseTest = PrintPreviewTest;

TEST_F(PrintViewManagerBaseTest,
       ContentAnalysisBeforePrintingDocumentSnapshotProtectsAgainstMutation) {
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));
  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  auto test_job = CreateTestPrintJob(
      /*cookie=*/123, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(test_job);

  // Set up shared memory with initial benign data.
  constexpr std::string_view kBenignData = "BENIGN_DATA_FOR_TESTING";
  constexpr std::string_view kMutatedData = "MUTATED_SENSITIVE_DATA!";
  static_assert(kBenignData.size() == kMutatedData.size());

  base::MappedReadOnlyRegion region =
      base::ReadOnlySharedMemoryRegion::Create(kBenignData.size());
  ASSERT_TRUE(region.IsValid());
  region.mapping.GetMemoryAsSpan<uint8_t>().copy_prefix_from(
      base::as_byte_span(kBenignData));

  auto shared_data =
      base::RefCountedSharedMemoryMapping::CreateFromWholeRegion(region.region);
  ASSERT_TRUE(shared_data);

  // Intercept the content analysis completion callback using the testing
  // factory.
  enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
      saved_callback;
  SetContentAnalysisFactory(&saved_callback);

  enterprise_connectors::ContentAnalysisDelegate::Data scanning_data;
  print_view_manager->ContentAnalysisBeforePrintingDocument(
      std::move(scanning_data), shared_data, gfx::Size(100, 100),
      gfx::Rect(0, 0, 100, 100), gfx::Point(0, 0));

  // The analysis scan has been initiated. In production, DidPrintDocument would
  // now return and unblock the renderer.
  // Now simulate a compromised renderer modifying the shared memory before the
  // scan verdict arrives.
  region.mapping.GetMemoryAsSpan<uint8_t>().copy_prefix_from(
      base::as_byte_span(kMutatedData));

  // The scan completes with an ALLOW verdict.
  ASSERT_TRUE(saved_callback);
  enterprise_connectors::ContentAnalysisDelegate::Data result_data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  result.page_result = true;
  std::move(saved_callback).Run(result_data, result);

  // Verify that the data sent to the printer matches the benign snapshot taken
  // before the mutation, NOT the mutated data.
  ExpectPrintedData(*test_job, kBenignData);
}

TEST_F(PrintViewManagerBaseTest,
       RejectsDuplicateDidPrintDocumentDuringPendingContentAnalysis) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));
  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  constexpr int kCookie = 123;
  auto test_job = CreateTestPrintJob(
      kCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(test_job);

  enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
      saved_callback;
  SetContentAnalysisFactory(&saved_callback);

  enterprise_connectors::ContentAnalysisDelegate::Data scanning_data;
  print_view_manager->set_content_analysis_before_printing_document(
      base::BindOnce(&TestPrintViewManagerForContentAnalysis::
                         ContentAnalysisBeforePrintingDocument,
                     base::Unretained(print_view_manager.get()),
                     std::move(scanning_data)));

  mojo::AssociatedRemote<mojom::PrintManagerHost> remote;
  print_view_manager->BindReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver(),
      web_contents()->GetPrimaryMainFrame());

  constexpr std::string_view kBenignData = "BENIGN_DECOY_DATA_12345";
  constexpr std::string_view kSensitiveData = "TOP_SECRET_SENSITIVE_99";

  // First DidPrintDocument consumes the one-shot gate and starts async scan.
  base::test::TestFuture<bool> first_future;
  remote->DidPrintDocument(CreateDidPrintDocumentParams(kCookie, kBenignData),
                           first_future.GetCallback());
  EXPECT_TRUE(first_future.Get());
  ASSERT_TRUE(saved_callback);

  // Second DidPrintDocument for the same print job while verdict is pending
  // must be rejected as a bad message.
  mojo::test::BadMessageObserver bad_message_observer;
  remote->DidPrintDocument(
      CreateDidPrintDocumentParams(kCookie, kSensitiveData), base::DoNothing());
  EXPECT_EQ("Duplicate DidPrintDocument for the same print job",
            bad_message_observer.WaitForBadMessage());

  // Complete the scan with ALLOW and verify only the scanned benign data is
  // printed, never the sensitive payload from the duplicate IPC.
  enterprise_connectors::ContentAnalysisDelegate::Data result_data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  result.page_result = true;
  std::move(saved_callback).Run(result_data, result);

  ExpectPrintedData(*test_job, kBenignData);
}

TEST_F(PrintViewManagerBaseTest,
       ContentAnalysisVerdictAfterPrintJobReleasedDoesNotCrash) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));
  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  constexpr int kCookie = 123;
  auto test_job = CreateTestPrintJob(
      kCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(test_job);

  enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
      saved_callback;
  SetContentAnalysisFactory(&saved_callback);

  enterprise_connectors::ContentAnalysisDelegate::Data scanning_data;
  print_view_manager->set_content_analysis_before_printing_document(
      base::BindOnce(&TestPrintViewManagerForContentAnalysis::
                         ContentAnalysisBeforePrintingDocument,
                     base::Unretained(print_view_manager.get()),
                     std::move(scanning_data)));

  mojo::AssociatedRemote<mojom::PrintManagerHost> remote;
  print_view_manager->BindReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver(),
      web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<bool> future;
  remote->DidPrintDocument(CreateDidPrintDocumentParams(kCookie, "BENIGN_DATA"),
                           future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_TRUE(saved_callback);

  // Simulate the print job being released (e.g., renderer killed) before the
  // content analysis verdict arrives.
  print_view_manager->SetPrintJobForTesting(nullptr);

  enterprise_connectors::ContentAnalysisDelegate::Data result_data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  result.page_result = true;
  std::move(saved_callback).Run(result_data, result);
}

TEST_F(PrintViewManagerBaseTest,
       ContentAnalysisStaleVerdictForReplacedJobIsIgnored) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));
  enterprise_connectors::ContentAnalysisDelegate::DisableUIForTesting();

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  constexpr int kFirstCookie = 123;
  auto first_job = CreateTestPrintJob(
      kFirstCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(first_job);

  enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
      saved_callback;
  SetContentAnalysisFactory(&saved_callback);

  enterprise_connectors::ContentAnalysisDelegate::Data scanning_data;
  print_view_manager->set_content_analysis_before_printing_document(
      base::BindOnce(&TestPrintViewManagerForContentAnalysis::
                         ContentAnalysisBeforePrintingDocument,
                     base::Unretained(print_view_manager.get()),
                     std::move(scanning_data)));

  mojo::AssociatedRemote<mojom::PrintManagerHost> remote;
  print_view_manager->BindReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver(),
      web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<bool> future;
  remote->DidPrintDocument(
      CreateDidPrintDocumentParams(kFirstCookie, "FIRST_JOB_DATA"),
      future.GetCallback());
  EXPECT_TRUE(future.Get());
  ASSERT_TRUE(saved_callback);

  // Replace the print job with a new job (different cookie) before the first
  // job's content analysis verdict arrives.
  constexpr int kSecondCookie = 456;
  auto second_job = CreateTestPrintJob(
      kSecondCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(second_job);

  enterprise_connectors::ContentAnalysisDelegate::Data result_data;
  enterprise_connectors::ContentAnalysisDelegate::Result result;
  result.page_result = true;
  std::move(saved_callback).Run(result_data, result);

  // The stale verdict must not start or print onto the replacement job.
  EXPECT_FALSE(second_job->is_job_pending());
#if BUILDFLAG(IS_WIN)
  EXPECT_FALSE(second_job->printed_data());
#else
  EXPECT_FALSE(second_job->document()->HasDocument());
#endif
}

TEST_F(PrintViewManagerBaseTest,
       RejectsDuplicateDidPrintDocumentWithoutContentAnalysis) {
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  constexpr int kCookie = 123;
  auto test_job = CreateTestPrintJob(
      kCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(test_job);

  mojo::AssociatedRemote<mojom::PrintManagerHost> remote;
  print_view_manager->BindReceiver(
      remote.BindNewEndpointAndPassDedicatedReceiver(),
      web_contents()->GetPrimaryMainFrame());

  constexpr std::string_view kFirstData = "FIRST_DOCUMENT_DATA";
  constexpr std::string_view kSecondData = "SECOND_DOCUMENT_DATA";

  base::test::TestFuture<bool> first_future;
  remote->DidPrintDocument(CreateDidPrintDocumentParams(kCookie, kFirstData),
                           first_future.GetCallback());
  EXPECT_TRUE(first_future.Get());

  mojo::test::BadMessageObserver bad_message_observer;
  remote->DidPrintDocument(CreateDidPrintDocumentParams(kCookie, kSecondData),
                           base::DoNothing());
  EXPECT_EQ("Duplicate DidPrintDocument for the same print job",
            bad_message_observer.WaitForBadMessage());

  ExpectPrintedData(*test_job, kFirstData);

  // Completing the current job resets state so a subsequent print job succeeds.
  print_view_manager->OnJobDone();
  constexpr int kSecondCookie = 456;
  auto second_job = CreateTestPrintJob(
      kSecondCookie, web_contents()->GetPrimaryMainFrame()->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(second_job);

  mojo::AssociatedRemote<mojom::PrintManagerHost> second_remote;
  print_view_manager->BindReceiver(
      second_remote.BindNewEndpointAndPassDedicatedReceiver(),
      web_contents()->GetPrimaryMainFrame());

  base::test::TestFuture<bool> second_job_future;
  second_remote->DidPrintDocument(
      CreateDidPrintDocumentParams(kSecondCookie, kSecondData),
      second_job_future.GetCallback());
  EXPECT_TRUE(second_job_future.Get());
  ExpectPrintedData(*second_job, kSecondData);
}

TEST_F(PrintViewManagerBaseTest, IgnoresDidPrintDocumentFromNonOwningFrame) {
  content::RenderFrameHost* main_rfh = web_contents()->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(main_rfh)
      ->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* sub_frame =
      content::RenderFrameHostTester::For(main_rfh)->AppendChild("child");
  ASSERT_TRUE(sub_frame);
  content::RenderFrameHostTester::For(sub_frame)
      ->InitializeRenderFrameIfNeeded();

  auto print_view_manager =
      std::make_unique<TestPrintViewManagerForContentAnalysis>(web_contents());

  constexpr int kCookie = 123;
  auto test_job = CreateTestPrintJob(kCookie, main_rfh->GetGlobalId());
  print_view_manager->SetPrintJobForTesting(test_job);

  mojo::AssociatedRemote<mojom::PrintManagerHost> main_remote;
  print_view_manager->BindReceiver(
      main_remote.BindNewEndpointAndPassDedicatedReceiver(), main_rfh);

  mojo::AssociatedRemote<mojom::PrintManagerHost> subframe_remote;
  print_view_manager->BindReceiver(
      subframe_remote.BindNewEndpointAndPassDedicatedReceiver(), sub_frame);

  constexpr std::string_view kSpoofedData = "SPOOFED_SUBFRAME_DATA";
  constexpr std::string_view kLegitimateData = "LEGITIMATE_MAIN_DATA";

  // A DidPrintDocument IPC from a non-owning frame must be rejected without
  // consuming the job's document slot or affecting the owning frame.
  base::test::TestFuture<bool> subframe_future;
  subframe_remote->DidPrintDocument(
      CreateDidPrintDocumentParams(kCookie, kSpoofedData),
      subframe_future.GetCallback());
  EXPECT_FALSE(subframe_future.Get());

  // The owning frame's subsequent DidPrintDocument must still succeed without
  // being treated as a duplicate bad message.
  base::test::TestFuture<bool> main_future;
  main_remote->DidPrintDocument(
      CreateDidPrintDocumentParams(kCookie, kLegitimateData),
      main_future.GetCallback());
  EXPECT_TRUE(main_future.Get());
  ExpectPrintedData(*test_job, kLegitimateData);
}
#endif  // BUILDFLAG(ENTERPRISE_CONTENT_ANALYSIS)

}  // namespace printing
