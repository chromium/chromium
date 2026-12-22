// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/extend.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/printing/background_printing_manager.h"
#include "chrome/browser/printing/browser_printing_context_factory_for_test.h"
#include "chrome/browser/printing/print_error_dialog.h"
#include "chrome/browser/printing/print_job.h"
#include "chrome/browser/printing/print_preview_dialog_controller.h"
#include "chrome/browser/printing/print_test_utils.h"
#include "chrome/browser/printing/print_view_manager.h"
#include "chrome/browser/printing/print_view_manager_common.h"
#include "chrome/browser/printing/test_print_preview_observer.h"
#include "chrome/browser/printing/test_print_view_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/read_anything/read_anything_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_entry_point_controller.h"
#include "chrome/browser/ui/read_anything/read_anything_enums.h"
#include "chrome/browser/ui/read_anything/read_anything_prefs.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/frame/contents_container_view.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/prefs/pref_service.h"
#include "components/printing/browser/print_attribution.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/url_formatter.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_accessibility_mode_override.h"
#include "content/public/test/test_utils.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "printing/backend/print_backend.h"
#include "printing/backend/test_print_backend.h"
#include "printing/buildflags/buildflags.h"
#include "printing/printing_context.h"
#include "printing/printing_features.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "ui/accessibility/accessibility_features.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/platform/browser_accessibility.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/test/mock_activation_controller.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ash/policy/dlp/dlp_content_restriction_set.h"
#include "chrome/browser/ash/policy/dlp/dlp_rules_manager.h"
#include "chrome/browser/ash/policy/dlp/test/dlp_content_manager_test_helper.h"
#include "components/enterprise/data_controls/core/browser/dlp_histogram_helper.h"
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && !BUILDFLAG(IS_CHROMEOS)
#include "base/files/file_path.h"
#include "base/strings/stringprintf.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_controller.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_dialog_delegate_base.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/connectors/test/fake_content_analysis_delegate.h"
#include "chrome/browser/policy/dm_token_utils.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/policy/core/common/cloud/dm_token.h"
#include "url/gurl.h"
#endif

#if BUILDFLAG(ENTERPRISE_WATERMARK)
#include "components/enterprise/watermarking/content/watermark_text_container.h"
#include "components/enterprise/watermarking/watermark.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkRect.h"
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

namespace {

// Returns the name of the PDF accessibility node for a line of `text`.
// Lines end in CRLF while kPdfAccessibilityHeuristicEnhancements is off.
std::string LineNodeName(std::string_view text) {
  return base::StrCat({text, "\r\n"});
}

std::optional<uint32_t> GetTextColor(content::WebContents* preview_dialog,
                                     std::string_view name) {
  content::FindAccessibilityNodeCriteria criteria;
  criteria.role = ax::mojom::Role::kStaticText;
  criteria.name = std::string(name);
  ui::AXPlatformNodeDelegate* delegate =
      content::FindAccessibilityNode(preview_dialog, criteria);
  if (!delegate) {
    return std::nullopt;
  }
  auto* node = ui::BrowserAccessibility::FromAXPlatformNodeDelegate(delegate);
  if (!node || node->InternalChildCount() == 0) {
    return std::nullopt;
  }
  // The PDF accessibility tree puts the text color on the inline text box.
  ui::BrowserAccessibility* inline_text_box = node->InternalGetChild(0);
  if (!inline_text_box ||
      !inline_text_box->HasIntAttribute(ax::mojom::IntAttribute::kColor)) {
    return std::nullopt;
  }
  return static_cast<uint32_t>(
      inline_text_box->GetIntAttribute(ax::mojom::IntAttribute::kColor));
}

// Returns the top of the line whose PDF accessibility node is named `name`, in
// pixels from the top of the PDF, or nullopt if the line is not found.
std::optional<float> GetLineTop(content::WebContents* preview_dialog,
                                std::string_view name) {
  content::FindAccessibilityNodeCriteria criteria;
  criteria.role = ax::mojom::Role::kStaticText;
  criteria.name = std::string(name);
  auto* line = ui::BrowserAccessibility::FromAXPlatformNodeDelegate(
      content::FindAccessibilityNode(preview_dialog, criteria));
  if (!line) {
    return std::nullopt;
  }
  // PDF nodes are placed relative to the PDF root, whose transform holds the
  // viewer's zoom and scroll, so the result doesn't change with them.
  return line->GetLocation().y();
}

// Returns the names of the static text nodes under `node` that contain
// `text`.
std::vector<std::string> GetLinesContaining(ui::BrowserAccessibility* node,
                                            std::string_view text) {
  std::vector<std::string> lines;
  if (node->GetRole() == ax::mojom::Role::kStaticText &&
      node->GetName().contains(text)) {
    lines.push_back(node->GetName());
  }
  for (size_t i = 0; i < node->PlatformChildCount(); ++i) {
    base::Extend(lines, GetLinesContaining(node->PlatformGetChild(i), text));
  }
  return lines;
}

// Returns the names of the static text nodes in `preview_dialog`'s PDF that
// contain `text`, or none if the PDF's accessibility tree hasn't loaded yet.
std::vector<std::string> GetPdfLinesContaining(
    content::WebContents* preview_dialog,
    std::string_view text) {
  if (!content::GetRootAccessibilityNode(preview_dialog)) {
    return {};
  }
  content::FindAccessibilityNodeCriteria criteria;
  criteria.role = ax::mojom::Role::kPdfRoot;
  ui::AXPlatformNodeDelegate* pdf =
      content::FindAccessibilityNode(preview_dialog, criteria);
  if (!pdf) {
    return {};
  }
  auto* pdf_root = ui::BrowserAccessibility::FromAXPlatformNodeDelegate(pdf);
  if (!pdf_root) {
    return {};
  }
  return GetLinesContaining(pdf_root, text);
}

// Used by tests that click Print in Print Preview or watch print jobs.
#if !BUILDFLAG(IS_CHROMEOS)
// Selectors for ClickPrintPreviewButton().
constexpr char kPrintButton[] = ".action-button";

// Clicks the Print Preview dialog's button that matches `selector`. Returns
// "clicked" on success, or a string describing which element could not be
// found.
content::EvalJsResult ClickPrintPreviewButton(content::WebContents* dialog,
                                              std::string_view selector) {
  static constexpr char kScript[] = R"(
    (() => {
      const app = document.getElementsByTagName('print-preview-app')[0];
      if (!app) return 'no app';
      const sidebar = app.shadowRoot ?
          app.shadowRoot.querySelector('#sidebar') :
          null;
      if (!sidebar) return 'no sidebar';
      const buttonStrip = sidebar.shadowRoot ?
          sidebar.shadowRoot.querySelector('print-preview-button-strip') :
          null;
      if (!buttonStrip) return 'no buttonStrip';
      const button = buttonStrip.shadowRoot ?
          buttonStrip.shadowRoot.querySelector($1) :
          null;
      if (!button) return 'no button';
      setTimeout(() => button.click(), 0);
      return 'clicked';
    })()
  )";
  return content::EvalJs(dialog, content::JsReplace(kScript, selector));
}

// Counts the print jobs that a TestPrintViewManager creates and waits for the
// jobs to be destroyed.
class JobWatcher : public printing::PrintJob::Observer {
 public:
  JobWatcher() = default;
  JobWatcher(const JobWatcher&) = delete;
  JobWatcher& operator=(const JobWatcher&) = delete;
  ~JobWatcher() override = default;

  // For UseTestPrintViewManager().
  printing::OnDidCreatePrintJobCallback GetCallback() {
    return base::BindRepeating(&JobWatcher::OnCreated, base::Unretained(this));
  }

  // Returns at once if every created job is already destroyed.
  void WaitForCreatedJobsDestroyed() {
    if (destroyed_count_ == created_count_) {
      return;
    }
    base::RunLoop run_loop;
    quit_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  int created_count() const { return created_count_; }

  // printing::PrintJob::Observer:
  void OnDestruction() override {
    ++destroyed_count_;
    if (destroyed_count_ == created_count_ && quit_) {
      std::move(quit_).Run();
    }
  }

 private:
  void OnCreated(printing::PrintJob* print_job) {
    ++created_count_;
    print_job->AddObserver(*this);
  }

  int created_count_ = 0;
  int destroyed_count_ = 0;
  base::OnceClosure quit_;
};
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && !BUILDFLAG(IS_CHROMEOS)
// Observes the content analysis dialog to record when it is shown and whether
// its widget is visible, and when it is destroyed.
class ScanDialogObserver : public enterprise_connectors::
                               ContentAnalysisDialogController::TestObserver {
 public:
  ScanDialogObserver() {
    enterprise_connectors::ContentAnalysisDialogController::
        SetShowDialogDelayForTesting(base::TimeDelta());
    enterprise_connectors::ContentAnalysisDialogController::
        SetObserverForTesting(this);
  }
  ScanDialogObserver(const ScanDialogObserver&) = delete;
  ScanDialogObserver& operator=(const ScanDialogObserver&) = delete;
  ~ScanDialogObserver() override {
    enterprise_connectors::ContentAnalysisDialogController::
        SetObserverForTesting(nullptr);
  }

  void ViewsFirstShown(
      enterprise_connectors::ContentAnalysisDialogDelegateBase* dialog,
      base::TimeTicks timestamp) override {
    shown_ = true;
    // Desktop builds always create the Views implementation.
    views::Widget* widget =
        static_cast<enterprise_connectors::ContentAnalysisDialogDelegate*>(
            dialog)
            ->GetWidget();
    widget_visible_ = widget && widget->IsVisible();
  }

  void DestructorCalled(
      enterprise_connectors::ContentAnalysisDialogDelegateBase* dialog)
      override {
    destroyed_ = true;
  }

  bool shown() const { return shown_; }
  bool widget_visible() const { return widget_visible_; }
  bool destroyed() const { return destroyed_; }

 private:
  bool shown_ = false;
  bool widget_visible_ = false;
  bool destroyed_ = false;
};
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) &&
        // !BUILDFLAG(IS_CHROMEOS)

}  // namespace

// Base for the IRM printing fixtures below.
class ReadAnythingPrintingTestBase : public InProcessBrowserTest {
 public:
  static constexpr char kArticlePath[] =
      "/reading_mode/multi_page_article.html";
  static constexpr char kTopSentinel[] = "TOP_SENTINEL_ALPHA_12345";
  static constexpr char kBottomSentinel[] = "BOTTOM_SENTINEL_OMEGA_67890";

  // InProcessBrowserTest:
  void SetUp() override {
    test_print_backend_ = base::MakeRefCounted<printing::TestPrintBackend>();
    printing::PrintBackend::SetPrintBackendForTesting(
        test_print_backend_.get());
    InProcessBrowserTest::SetUp();
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    browser()->GetProfile()->GetPrefs()->ClearPref(
        prefs::kAccessibilityReadAnythingLastOpenedPresentationState);
    printing::PrintingContext::SetPrintingContextFactoryForTest(
        &test_printing_context_factory_);
    AddPrinter("printer1");
    test_printing_context_factory_.SetPrinterNameForSubsequentContexts(
        "printer1");
    SetShowPrintErrorDialogForTest(base::DoNothing());
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    SetShowPrintErrorDialogForTest(base::NullCallback());
    printing::PrintingContext::SetPrintingContextFactoryForTest(nullptr);
    if (content::WebContents* irm_contents = GetImmersiveWebContents()) {
      if (auto* manager =
              web_modal::WebContentsModalDialogManager::FromWebContents(
                  irm_contents)) {
        manager->CloseAllDialogs();
      }
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

  void TearDown() override {
    InProcessBrowserTest::TearDown();
    printing::PrintBackend::SetPrintBackendForTesting(nullptr);
  }

  void NavigateToArticle() {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL(kArticlePath)));
  }

  void NavigateToArticleInNewTab() {
    ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
        browser(), embedded_test_server()->GetURL(kArticlePath),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  }

  tabs::TabInterface* GetActiveTab() {
    return browser()->GetTabStripModel()->GetActiveTab();
  }

  // Shows IRM on the active tab and waits until its app has loaded.
  content::WebContents* OpenIRM() {
    tabs::TabInterface* tab = GetActiveTab();
    read_anything::ReadAnythingEntryPointController::ShowUI(
        browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);

    // Print commands must not target the IRM contents before the overlay is
    // visible.
    views::View* overlay_view = GetActiveImmersiveOverlay();
    if (!overlay_view || !overlay_view->GetVisible()) {
      EXPECT_EQ(printing::GetWebContentsToPrint(tab), tab->GetContents());
    }

    EXPECT_TRUE(base::test::RunUntil(
        [&]() { return overlay_view && overlay_view->GetVisible(); }));

    content::WebContents* irm_contents = GetImmersiveWebContents();
    CHECK(irm_contents);
    EXPECT_TRUE(content::WaitForLoadStop(irm_contents));
    EXPECT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(irm_contents,
                             "!!document.querySelector('read-anything-app')"
                             "?.shadowRoot?.querySelector('#container')")
          .ExtractBool();
    }));
    return irm_contents;
  }

  // Waits until IRM shows the whole article.
  void WaitForDistillation(content::WebContents* irm_contents) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(irm_contents,
                             content::JsReplace(
                                 "document.querySelector('read-anything-app')"
                                 "?.shadowRoot?.querySelector('#container')"
                                 "?.innerText.includes($1) ?? false",
                                 kBottomSentinel))
          .ExtractBool();
    }));
  }

  // Waits until line focus pads the IRM content so that its first and last
  // lines can scroll to the middle of the screen.
  void WaitForLineFocusPadding(content::WebContents* irm_contents) {
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(irm_contents,
                             "parseFloat(getComputedStyle("
                             "document.querySelector('read-anything-app')"
                             ".shadowRoot.querySelector('#container'))"
                             ".paddingTop) > 0")
          .ExtractBool();
    }));
  }

  // Runs IDC_PRINT and checks that the preview is for the tab's page, not for
  // `irm_contents`.
  void PrintAndExpectPreviewForTab(tabs::TabInterface* tab,
                                   content::WebContents* irm_contents) {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    observer.WaitUntilPreviewIsReady();
    auto* dialog_controller =
        printing::PrintPreviewDialogController::GetInstance();
    ASSERT_TRUE(dialog_controller);
    EXPECT_TRUE(
        dialog_controller->GetPrintPreviewForContents(tab->GetContents()));
    EXPECT_FALSE(dialog_controller->GetPrintPreviewForContents(irm_contents));
  }

 private:
  views::View* GetActiveImmersiveOverlay() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view
        ->GetContentsContainerViewFor(GetActiveTab()->GetContents())
        ->GetViewByID(VIEW_ID_READ_ANYTHING_OVERLAY);
  }

  // Returns the IRM WebContents, or null if IRM is not showing.
  content::WebContents* GetImmersiveWebContents() {
    views::View* overlay_view = GetActiveImmersiveOverlay();
    if (!overlay_view || !overlay_view->GetVisible() ||
        overlay_view->children().empty()) {
      return nullptr;
    }
    views::WebView* web_view =
        static_cast<views::WebView*>(overlay_view->children()[0]);
    return web_view->GetWebContents();
  }

  void AddPrinter(const std::string& printer_name) {
    printing::PrinterBasicInfo printer_info(
        printer_name, /*display_name=*/"test printer",
        /*printer_description=*/"A printer for testing.",
        printing::test::GetPrintInfoOptions());

    auto default_caps =
        std::make_unique<printing::PrinterSemanticCapsAndDefaults>();
    default_caps->copies_max = 1;
    default_caps->dpis = printing::test::GetPrinterCapabilitiesDefaultDpis();
    default_caps->default_dpi = printing::test::kPrinterCapabilitiesDpi;
    default_caps->papers.push_back(printing::test::GetPaperLetter());
    test_print_backend_->AddValidPrinter(
        printer_name, std::move(default_caps),
        std::make_unique<printing::PrinterBasicInfo>(printer_info));
    test_print_backend_->SetDefaultPrinterName(printer_name);
  }

  scoped_refptr<printing::TestPrintBackend> test_print_backend_;
  printing::BrowserPrintingContextFactoryForTest test_printing_context_factory_;
};

class ReadAnythingPrintingBrowserTest : public ReadAnythingPrintingTestBase {
 public:
  ReadAnythingPrintingBrowserTest() {
    // TODO(crbug.com/467180032): When kPdfAccessibilityHeuristicEnhancements
    // is enabled by default, stop disabling it and update LineNodeName(). The
    // accessibility node names in these tests assume it is disabled.
    std::vector<base::test::FeatureRef> disabled_features = {
        features::kPdfAccessibilityHeuristicEnhancements};
#if BUILDFLAG(ENABLE_OOP_PRINTING)
    // The fixture's test printer is installed only in the browser process.
    // With OOP printing, Print Preview gets printers from the print backend
    // service instead, finds none, and clicking Print does nothing.
    disabled_features.push_back(printing::features::kEnableOopPrintDrivers);
#endif
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kImmersiveReadAnythingPrint},
        disabled_features);
  }

  // Must be called before `contents` makes its first print call: the renderer
  // binds to the print manager lazily and doesn't rebind.
  printing::TestPrintViewManager* UseTestPrintViewManager(
      content::WebContents* contents,
      printing::OnDidCreatePrintJobCallback callback = {}) {
    auto manager = std::make_unique<printing::TestPrintViewManager>(
        contents, std::move(callback));
    auto* raw_manager = manager.get();
    contents->SetUserData(printing::PrintViewManager::UserDataKey(),
                          std::move(manager));
    return raw_manager;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Prints IRM and checks that the output has all of the distilled content and
// the Reading Mode theme.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       PrintsFullStyledIrmContent) {
  NavigateToArticle();
  browser()->GetProfile()->GetPrefs()->SetInteger(
      prefs::kAccessibilityReadAnythingColorInfo,
      static_cast<int>(read_anything::mojom::Colors::kDark));

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  observer.WaitUntilPreviewIsReady();

  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);
  EXPECT_TRUE(dialog_controller->GetPrintPreviewForContents(irm_contents));
  EXPECT_FALSE(dialog_controller->GetPrintPreviewForContents(
      GetActiveTab()->GetContents()));

  EXPECT_GE(observer.rendered_page_count(), 2u);
  content::WebContents* preview_dialog =
      dialog_controller->GetPrintPreviewForContents(irm_contents);
  ASSERT_TRUE(preview_dialog);
  content::ScopedAccessibilityModeOverride mode_override(preview_dialog,
                                                         ui::kAXModeComplete);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      preview_dialog, LineNodeName(kBottomSentinel));
  content::WaitForAccessibilityTreeToContainNodeWithName(
      preview_dialog, LineNodeName(kTopSentinel));

  // The Dark theme draws light text. Printing darkens light text unless the
  // print CSS sets `print-color-adjust: exact`.
  std::optional<uint32_t> color =
      GetTextColor(preview_dialog, LineNodeName(kBottomSentinel));
  ASSERT_TRUE(color.has_value());
  uint8_t a = (*color >> 24) & 0xFF;
  uint8_t r = (*color >> 16) & 0xFF;
  uint8_t g = (*color >> 8) & 0xFF;
  uint8_t b = *color & 0xFF;
  EXPECT_GE(a, 0xC0u);
  EXPECT_GE(r, 0xC0u);
  EXPECT_GE(g, 0xC0u);
  EXPECT_GE(b, 0xC0u);
}

// The header and footer of an IRM print show Reading Mode's page title and the
// tab's URL, not IRM's.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       IrmPrintHeaderAndFooterShowTabTitleAndUrl) {
  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);
  const std::u16string expected_title = l10n_util::GetStringFUTF16(
      IDS_READING_MODE_PAGE_TITLE, GetActiveTab()->GetContents()->GetTitle());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return irm_contents->GetTitle() == expected_title; }));

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  content::WebContents* preview_dialog =
      observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  ASSERT_TRUE(preview_dialog);
  // IRM must be the one printing, or a print of the tab would pass too.
  ASSERT_EQ(irm_contents,
            printing::PrintPreviewDialogController::GetInstance()->GetInitiator(
                preview_dialog));

  content::ScopedAccessibilityModeOverride mode_override(preview_dialog,
                                                         ui::kAXModeComplete);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      preview_dialog, LineNodeName(kBottomSentinel));

  const std::string tab_url = base::UTF16ToUTF8(url_formatter::FormatUrl(
      GetActiveTab()->GetContents()->GetLastCommittedURL()));
  ASSERT_GE(observer.rendered_page_count(), 2u);
  EXPECT_THAT(
      GetPdfLinesContaining(preview_dialog, base::UTF16ToUTF8(expected_title)),
      testing::SizeIs(observer.rendered_page_count()));
  EXPECT_THAT(GetPdfLinesContaining(preview_dialog, tab_url),
              testing::SizeIs(observer.rendered_page_count()));
  EXPECT_THAT(GetPdfLinesContaining(preview_dialog, "chrome-untrusted"),
              testing::IsEmpty());
}

// Static line focus pads the IRM content so that the first and last lines can
// scroll to the middle of the screen. Printing leaves the padding out, so the
// printout is laid out the same as with line focus off.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       LineFocusPaddingIsNotPrinted) {
  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);
  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  uint32_t off_page_count = 0;
  {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    observer.WaitUntilPreviewIsReady();
    off_page_count = observer.rendered_page_count();
  }
  content::WebContents* preview =
      dialog_controller->GetPrintPreviewForContents(irm_contents);
  ASSERT_TRUE(preview);
  std::optional<float> off_top_sentinel;
  {
    content::ScopedAccessibilityModeOverride mode_override(preview,
                                                           ui::kAXModeComplete);
    content::WaitForAccessibilityTreeToContainNodeWithName(
        preview, LineNodeName(kTopSentinel));
    off_top_sentinel = GetLineTop(preview, LineNodeName(kTopSentinel));
  }
  ASSERT_TRUE(off_top_sentinel.has_value());

  // Close IRM, which closes the preview. Wait until the preview is destroyed
  // so that its callbacks can't reach the next observer.
  content::WebContentsDestroyedWatcher watcher(preview);
  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);
  watcher.Wait();

  // IRM reads the line focus prefs only when it loads. Each tab loads its own
  // IRM, so turn on line focus and then open IRM in a new tab. IRM takes the
  // mode from the last non-disabled pref, and whether it is on from the other.
  constexpr int kLineFocus =
      static_cast<int>(read_anything::mojom::LineFocus::kMediumStaticWindow);
  PrefService* pref_service = browser()->GetProfile()->GetPrefs();
  pref_service->SetInteger(prefs::kAccessibilityReadAnythingLineFocus,
                           kLineFocus);
  pref_service->SetInteger(
      prefs::kAccessibilityReadAnythingLastNonDisabledLineFocus, kLineFocus);
  NavigateToArticleInNewTab();
  content::WebContents* line_focus_irm_contents = OpenIRM();
  ASSERT_TRUE(line_focus_irm_contents);
  ASSERT_NE(line_focus_irm_contents, irm_contents);
  WaitForDistillation(line_focus_irm_contents);
  WaitForLineFocusPadding(line_focus_irm_contents);

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  observer.WaitUntilPreviewIsReady();

  EXPECT_EQ(observer.rendered_page_count(), off_page_count);
  content::WebContents* line_focus_preview =
      dialog_controller->GetPrintPreviewForContents(line_focus_irm_contents);
  ASSERT_TRUE(line_focus_preview);
  content::ScopedAccessibilityModeOverride mode_override(line_focus_preview,
                                                         ui::kAXModeComplete);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      line_focus_preview, LineNodeName(kTopSentinel));
  std::optional<float> top_sentinel =
      GetLineTop(line_focus_preview, LineNodeName(kTopSentinel));
  ASSERT_TRUE(top_sentinel.has_value());
  // The PDF viewer rounds text boxes to whole points, which are 4/3 px.
  EXPECT_NEAR(*top_sentinel, *off_top_sentinel, 2);
}

// Closing IRM with a preview open closes the preview and restores the print
// target, and IRM can print again after it is reopened.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       CloseWithPreviewOpenThenReopenPrintsAgain) {
  NavigateToArticle();
  tabs::TabInterface* tab = GetActiveTab();
  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);
  {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    observer.WaitUntilPreviewIsReady();
  }

  content::WebContents* old_dialog =
      dialog_controller->GetPrintPreviewForContents(irm_contents);
  ASSERT_TRUE(old_dialog);
  content::WebContentsDestroyedWatcher watcher(old_dialog);

  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);

  EXPECT_EQ(printing::GetWebContentsToPrint(tab), tab->GetContents());
  // The preview closes asynchronously. Wait until it is destroyed, which also
  // keeps callbacks from the old dialog from reaching the next observer.
  watcher.Wait();
  EXPECT_EQ(dialog_controller->GetPrintPreviewForContents(irm_contents),
            nullptr);

  ASSERT_EQ(OpenIRM(), irm_contents);
  WaitForDistillation(irm_contents);

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  observer.WaitUntilPreviewIsReady();

  EXPECT_TRUE(dialog_controller->GetPrintPreviewForContents(irm_contents));
  EXPECT_FALSE(
      dialog_controller->GetPrintPreviewForContents(tab->GetContents()));

  EXPECT_GE(observer.rendered_page_count(), 2u);
  content::WebContents* preview_dialog =
      dialog_controller->GetPrintPreviewForContents(irm_contents);
  ASSERT_TRUE(preview_dialog);
  content::ScopedAccessibilityModeOverride mode_override(preview_dialog,
                                                         ui::kAXModeComplete);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      preview_dialog, LineNodeName(kBottomSentinel));
}

// After IRM closes, Print prints the page again.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       PrintsPageAfterIrmCloses) {
  NavigateToArticle();
  tabs::TabInterface* tab = GetActiveTab();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);

  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);

  PrintAndExpectPreviewForTab(tab, irm_contents);
}

// If a user requests print and closes IRM before preview arrives, the request
// is dropped and does not show or crash, and IRM can print again after it is
// reopened.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       PrintRequestWhileClosingIrmIsDroppedThenReopenPrints) {
  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);
  NavigateToArticle();
  tabs::TabInterface* tab = GetActiveTab();

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);
  auto* test_pvm = UseTestPrintViewManager(irm_contents);

  chrome::ExecuteCommand(browser(), IDC_PRINT);
  chrome::ExecuteCommand(browser(), IDC_SHOW_READING_MODE_KEYBOARD);

  EXPECT_EQ(printing::GetWebContentsToPrint(tab), tab->GetContents());
  test_pvm->WaitUntilPreviewIsShownOrCancelled();

  EXPECT_EQ(dialog_controller->GetPrintPreviewForContents(irm_contents),
            nullptr);
  EXPECT_EQ(dialog_controller->GetPrintPreviewForContents(tab->GetContents()),
            nullptr);

  ASSERT_EQ(OpenIRM(), irm_contents);
  WaitForDistillation(irm_contents);

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  observer.WaitUntilPreviewIsReady();

  EXPECT_TRUE(dialog_controller->GetPrintPreviewForContents(irm_contents));
  EXPECT_FALSE(
      dialog_controller->GetPrintPreviewForContents(tab->GetContents()));

  EXPECT_GE(observer.rendered_page_count(), 2u);
  content::WebContents* preview_dialog =
      dialog_controller->GetPrintPreviewForContents(irm_contents);
  ASSERT_TRUE(preview_dialog);
  content::ScopedAccessibilityModeOverride mode_override(preview_dialog,
                                                         ui::kAXModeComplete);
  content::WaitForAccessibilityTreeToContainNodeWithName(
      preview_dialog, LineNodeName(kBottomSentinel));
}

// AddPrinter() adds "printer1" to TestPrintBackend as its default printer,
// whereas on ChromeOS LocalPrinterHandlerChromeos queries
// ash::CupsPrintersManager and has no default printer. Print Preview then
// selects Save as PDF, which does not hide the dialog while a print is pending.
#if !BUILDFLAG(IS_CHROMEOS)
// Closing IRM while a print is pending in the background cancels the print.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       IrmClosedDuringHiddenPendingPrintCancelsPrint) {
  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  JobWatcher job_watcher;
  UseTestPrintViewManager(irm_contents, job_watcher.GetCallback());

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  content::WebContents* dialog =
      observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  ASSERT_TRUE(dialog);
  content::WebContentsDestroyedWatcher dialog_watcher(dialog);
  ASSERT_EQ("clicked", ClickPrintPreviewButton(dialog, kPrintButton));
  ASSERT_TRUE(base::test::RunUntil([&] {
    return g_browser_process->background_printing_manager()
        ->HasPrintPreviewDialog(dialog);
  }));

  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);
  // Closing IRM cancels the pending print synchronously, so check before
  // waiting.
  ASSERT_EQ(printing::PrintPreviewDialogController::GetInstance()
                ->GetPrintPreviewForContents(irm_contents),
            nullptr);
  dialog_watcher.Wait();
  job_watcher.WaitForCreatedJobsDestroyed();

  EXPECT_EQ(0, job_watcher.created_count());
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS)
// A ChromeOS DLP print restriction on the tab's page blocks an IRM print.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       DlpPrintRestrictionBlocksIrmPrint) {
  NavigateToArticle();
  content::WebContents* tab_contents = GetActiveTab()->GetContents();
  policy::DlpContentRestrictionSet restrictions;
  restrictions.SetRestriction(policy::DlpContentRestriction::kPrint,
                              policy::DlpRulesManager::Level::kBlock,
                              tab_contents->GetLastCommittedURL());
  policy::DlpContentManagerTestHelper dlp_helper;
  dlp_helper.ChangeConfidentiality(tab_contents, restrictions);

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);
  ASSERT_EQ(irm_contents, printing::GetWebContentsToPrint(GetActiveTab()));

  auto* print_view_manager = UseTestPrintViewManager(irm_contents);

  base::HistogramTester histogram_tester;
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  // Returns once IRM's print request is allowed or rejected.
  print_view_manager->WaitUntilPreviewIsShownOrCancelled();

  EXPECT_FALSE(printing::PrintPreviewDialogController::GetInstance()
                   ->GetPrintPreviewForContents(irm_contents));
  histogram_tester.ExpectUniqueSample(
      data_controls::GetDlpHistogramPrefix() +
          data_controls::dlp::kPrintingBlockedUMA,
      true, 1);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) && !BUILDFLAG(IS_CHROMEOS)
// Tests that a print content analysis policy for the article's URL applies to
// a print from IRM, whose own URL the policy does not list, and that the scan
// dialog is visible while IRM covers the tab. Not on ChromeOS, where Print
// Preview has no default printer to print to (see above).
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       EnterprisePolicyBlocksIrmPrintFromPreview) {
  NavigateToArticle();
  const GURL article_url = embedded_test_server()->GetURL(kArticlePath);
  content::WebContents* tab_contents = GetActiveTab()->GetContents();

  static constexpr char kDmToken[] = "fake-dm-token";
  policy::SetDMTokenForTesting(policy::DMToken::CreateValidToken(kDmToken));
  enterprise_connectors::test::SetAnalysisConnector(
      browser()->GetProfile()->GetPrefs(),
      enterprise_connectors::AnalysisConnector::PRINT,
      base::StringPrintf(R"({"service_provider": "google",
                             "enable": [{"url_list": ["%s"], "tags": ["dlp"]}],
                             "block_until_verdict": 1})",
                         article_url.spec().c_str()));
  content::WebContents* scanned_contents = nullptr;
  enterprise_connectors::ContentAnalysisDelegate::SetFactoryForTesting(
      base::BindLambdaForTesting(
          [&scanned_contents](
              content::WebContents* web_contents,
              enterprise_connectors::ContentAnalysisDelegate::Data data,
              enterprise_connectors::ContentAnalysisDelegate::CompletionCallback
                  callback,
              enterprise_connectors::DeepScanAccessPoint access_point) {
            scanned_contents = web_contents;
            using enterprise_connectors::test::FakeContentAnalysisDelegate;
            return FakeContentAnalysisDelegate::Create(
                base::DoNothing(),
                base::BindRepeating(
                    [](const std::string&, const base::FilePath&) {
                      return FakeContentAnalysisDelegate::DlpResponse(
                          enterprise_connectors::ContentAnalysisResponse::
                              Result::SUCCESS,
                          "block_rule",
                          enterprise_connectors::TriggeredRule::BLOCK);
                    }),
                kDmToken, web_contents, std::move(data), std::move(callback),
                access_point);
          }));
  base::ScopedClosureRunner reset_factory(base::BindOnce(
      &enterprise_connectors::ContentAnalysisDelegate::ResetFactoryForTesting));

  ScanDialogObserver dialog_observer;

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  JobWatcher job_watcher;
  UseTestPrintViewManager(irm_contents, job_watcher.GetCallback());

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  content::WebContents* preview_dialog =
      observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  ASSERT_TRUE(preview_dialog);
  ASSERT_EQ(irm_contents,
            printing::PrintPreviewDialogController::GetInstance()->GetInitiator(
                preview_dialog));
  content::WebContentsDestroyedWatcher preview_watcher(preview_dialog);

  ASSERT_EQ("clicked", ClickPrintPreviewButton(preview_dialog, kPrintButton));
  ASSERT_TRUE(base::test::RunUntil([&] { return dialog_observer.shown(); }));

  EXPECT_EQ(tab_contents, scanned_contents);
  EXPECT_TRUE(dialog_observer.widget_visible());

  // `TestObserver` causes `ContentAnalysisDialogController` to close failure
  // dialogs on update.
  ASSERT_TRUE(
      base::test::RunUntil([&] { return dialog_observer.destroyed(); }));
  preview_watcher.Wait();
  job_watcher.WaitForCreatedJobsDestroyed();

  EXPECT_EQ(0, job_watcher.created_count());
}
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS) &&
        // !BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENTERPRISE_WATERMARK)
// An IRM print carries the tab's enterprise watermark.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       IrmPrintHasTabWatermark) {
  // One short plain word: the PDF's accessibility tree splits rotated
  // watermark text into several nodes, but a word this short stays whole.
  static constexpr char kWatermark[] = "SECRET";

  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  enterprise_watermark::WatermarkBlock block =
      enterprise_watermark::DrawWatermarkToPaintRecord(
          kWatermark, /*fill_color=*/SK_ColorBLACK,
          /*outline_color=*/SK_ColorBLACK, /*font_size=*/24);
  enterprise_watermark::WatermarkTextContainer::GetOrCreateForWebContents(
      GetActiveTab()->GetContents())
      ->SetWatermarkText(
          block.record.ToSkPicture(SkRect::MakeWH(block.width, block.height)),
          block.width, block.height);

  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
  chrome::ExecuteCommand(browser(), IDC_PRINT);
  content::WebContents* preview_dialog =
      observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  ASSERT_TRUE(preview_dialog);
  // IRM must be the one printing, or a print of the tab would have the
  // watermark too.
  ASSERT_EQ(irm_contents,
            printing::PrintPreviewDialogController::GetInstance()->GetInitiator(
                preview_dialog));

  content::ScopedAccessibilityModeOverride mode_override(preview_dialog,
                                                         ui::kAXModeComplete);
  // Match the body line as a substring: the rotated watermark text changes how
  // the PDF's other text is split into nodes.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !GetPdfLinesContaining(preview_dialog, kBottomSentinel).empty();
  }));
  EXPECT_THAT(GetPdfLinesContaining(preview_dialog, kWatermark),
              testing::Not(testing::IsEmpty()));
}
#endif  // BUILDFLAG(ENTERPRISE_WATERMARK)

// Printing IRM records the metric once per print; changing a Print Preview
// setting or printing the regular tab does not record additional samples.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingBrowserTest,
                       RecordsPrintInitiatedMetricOncePerIrmPrint) {
  base::HistogramTester histogram_tester;
  static constexpr char kHistogram[] =
      "Accessibility.ReadAnything.ImmersivePrintInitiated";

  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  content::WebContents* preview_dialog = nullptr;
  {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/true);
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    preview_dialog = observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  }
  ASSERT_TRUE(preview_dialog);
  ASSERT_EQ(irm_contents,
            printing::PrintPreviewDialogController::GetInstance()->GetInitiator(
                preview_dialog));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return histogram_tester.GetBucketCount(kHistogram, true) >= 1; }));
  histogram_tester.ExpectUniqueSample(kHistogram, true, 1);

  // Changing layout forces Print Preview to re-render in the initiator
  // renderer, which must not record another sample.
  {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
    ASSERT_TRUE(content::ExecJs(
        preview_dialog,
        "document.getElementsByTagName('print-preview-app')[0]"
        ".shadowRoot.querySelector('#sidebar')"
        ".shadowRoot.querySelector('print-preview-layout-settings')"
        ".setSetting('layout', true);"));
    observer.WaitUntilPreviewIsReady();
    EXPECT_GT(observer.rendered_page_count(), 0u);
  }
  histogram_tester.ExpectUniqueSample(kHistogram, true, 1);

  {
    content::WebContentsDestroyedWatcher preview_watcher(preview_dialog);
    auto* dialog_manager =
        web_modal::WebContentsModalDialogManager::FromWebContents(irm_contents);
    ASSERT_TRUE(dialog_manager);
    dialog_manager->CloseAllDialogs();
    preview_watcher.Wait();
  }
  {
    printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
    chrome::ExecuteCommand(browser(), IDC_PRINT);
    preview_dialog = observer.WaitUntilPreviewIsReadyAndReturnPreviewDialog();
  }
  ASSERT_TRUE(preview_dialog);
  ASSERT_EQ(irm_contents,
            printing::PrintPreviewDialogController::GetInstance()->GetInitiator(
                preview_dialog));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return histogram_tester.GetBucketCount(kHistogram, true) >= 2; }));
  histogram_tester.ExpectUniqueSample(kHistogram, true, 2);

  content::WebContentsDestroyedWatcher watcher(preview_dialog);
  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);
  watcher.Wait();
  PrintAndExpectPreviewForTab(GetActiveTab(), irm_contents);
  histogram_tester.ExpectUniqueSample(kHistogram, true, 2);
}

// On Mac, Cmd+P goes through the main menu, not the browser's shortcuts.
#if !BUILDFLAG(IS_MAC)
class ReadAnythingPrintingShortcutBrowserTest
    : public ReadAnythingPrintingBrowserTest {
 public:
  void SetUp() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_ =
        std::make_unique<views::test::MockActivationController>();
#endif
    ReadAnythingPrintingBrowserTest::SetUp();
  }

  void TearDownOnMainThread() override {
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
    activation_controller_.reset();
#endif
    ReadAnythingPrintingBrowserTest::TearDownOnMainThread();
  }

 private:
#if defined(USE_MOCK_ACTIVATION_CONTROLLER)
  // Browser shortcuts only run in the active window. This emulates activation
  // so that tests running in parallel can't deactivate this test's window.
  std::unique_ptr<views::test::MockActivationController> activation_controller_;
#endif
};

// Ctrl+P in IRM prints IRM.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingShortcutBrowserTest,
                       CtrlPPrintsIrm) {
  NavigateToArticle();
  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);
  WaitForDistillation(irm_contents);

  input::NativeWebKeyboardEvent ctrl_p(blink::WebInputEvent::Type::kRawKeyDown,
                                       blink::WebInputEvent::kControlKey,
                                       base::TimeTicks::Now());
  ctrl_p.windows_key_code = ui::VKEY_P;
  ctrl_p.dom_code = static_cast<int>(ui::DomCode::US_P);
  ctrl_p.dom_key = ui::DomKey::FromCharacter('p');
  printing::TestPrintPreviewObserver observer(/*wait_for_loaded=*/false);
  // Send the key to the IRM page, as a key press does. If the page doesn't
  // handle it, it goes on to the browser's shortcuts.
  irm_contents->GetPrimaryMainFrame()
      ->GetRenderWidgetHost()
      ->ForwardKeyboardEvent(ctrl_p);
  observer.WaitUntilPreviewIsReady();

  auto* dialog_controller =
      printing::PrintPreviewDialogController::GetInstance();
  ASSERT_TRUE(dialog_controller);
  EXPECT_TRUE(dialog_controller->GetPrintPreviewForContents(irm_contents));
  EXPECT_FALSE(dialog_controller->GetPrintPreviewForContents(
      GetActiveTab()->GetContents()));
}
#endif  // !BUILDFLAG(IS_MAC)

class ReadAnythingPrintingDisabledBrowserTest
    : public ReadAnythingPrintingTestBase {
 public:
  ReadAnythingPrintingDisabledBrowserTest() {
    feature_list_.InitAndDisableFeature(features::kImmersiveReadAnythingPrint);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// With kImmersiveReadAnythingPrint disabled, IRM gets no PrintViewManager and
// print commands target the tab's page.
IN_PROC_BROWSER_TEST_F(ReadAnythingPrintingDisabledBrowserTest,
                       FeatureFlagDisabledRegression) {
  NavigateToArticle();

  content::WebContents* irm_contents = OpenIRM();
  ASSERT_TRUE(irm_contents);

  // With flag disabled, `PrintViewManager` and print attribution are not
  // attached to the IRM contents.
  EXPECT_EQ(printing::PrintViewManager::FromWebContents(irm_contents), nullptr);
  EXPECT_EQ(printing::GetPrintAttributionContents(*irm_contents), irm_contents);

  tabs::TabInterface* tab = GetActiveTab();
  EXPECT_EQ(printing::GetWebContentsToPrint(tab), tab->GetContents());

  // After IRM closes, Print prints the page.
  read_anything::ReadAnythingEntryPointController::ToggleUI(
      browser(), read_anything::mojom::ReadAnythingOpenTrigger::kOmniboxChip);
  PrintAndExpectPreviewForTab(tab, irm_contents);
}
