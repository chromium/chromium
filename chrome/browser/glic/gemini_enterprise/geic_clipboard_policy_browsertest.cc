// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client.h"
#include "chrome/browser/enterprise/connectors/reporting/realtime_reporting_client_factory.h"
#include "chrome/browser/enterprise/connectors/test/deep_scanning_test_utils.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_test_helper.h"
#include "chrome/browser/enterprise/data_protection/paste_allowed_request.h"
#include "chrome/browser/glic/gemini_enterprise/geic_enabling.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/scoped_page_context_eligibility.h"
#include "chrome/browser/glic/test_support/test_result.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/chrome_switches.h"
#include "components/enterprise/common/proto/synced/dlp_policy_event.pb.h"
#include "components/enterprise/data_controls/content/browser/last_replaced_clipboard_data.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/dns/mock_host_resolver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/clipboard/test/test_clipboard.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_switches.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace glic {
namespace {

// Mirrors `GlicPasteFailedEligibilityReason::kPageContextIneligible`, which is
// local to chrome/browser/glic/host/guest_util.cc.
constexpr int kPasteFailedPageContextIneligible = 0;

class GeicClipboardPolicyBrowserTest : public GlicBrowserTest {
 public:
  GeicClipboardPolicyBrowserTest() {
    feature_list_.InitAndEnableFeature(features::kGeic);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(geic::kGeicGuestURLSwitch,
                                    GetGuestURL().spec());
    command_line->AppendSwitch(geic::kGeicAllowAnyGuestURLSwitch);
    command_line->AppendSwitch(::switches::kGlicDev);
#if BUILDFLAG(IS_MAC)
    // On Mac, focus may not return to the browser window after an animated
    // dialog closes in browser_tests. Disable dialog animations so tests can
    // refocus the page.
    command_line->AppendSwitch(::switches::kDisableModalAnimations);
#endif
  }

  void SetUpOnMainThread() override {
    ui::TestClipboard::CreateForCurrentThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->ServeFilesFromSourceDirectory("chrome/test/data");
    GlicBrowserTest::SetUpOnMainThread();
    event_report_validator_helper_ = std::make_unique<
        enterprise_connectors::test::EventReportValidatorHelper>(
        GetProfile(), /*browser_test=*/true);
  }

  void TearDownOnMainThread() override {
    glic::ResetClipboardEligibilityMonitorForTesting();
    enterprise_data_protection::PasteAllowedRequest::
        CleanupRequestsForTesting();
    event_report_validator_helper_.reset();
    data_controls::GetLastReplacedClipboardData() = {};
    GlicBrowserTest::TearDownOnMainThread();
    ui::Clipboard::DestroyClipboardForCurrentThread();
  }

 protected:
  std::unique_ptr<enterprise_connectors::test::EventReportValidatorHelper>
      event_report_validator_helper_;

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
  CreateBaseSensitiveDataEvent(
      const GURL& url,
      const GURL& source_url,
      const GURL& destination_url,
      chrome::cros::reporting::proto::DataTransferEventTrigger trigger,
      chrome::cros::reporting::proto::EventResult result,
      int64_t rule_id,
      const std::string& rule_name,
      int64_t content_size) {
    chrome::cros::reporting::proto::DlpSensitiveDataEvent event;
    event.set_url(url.spec());
    event.set_tab_url(url.spec());
    event.set_source(source_url.spec());
    event.set_destination(destination_url.spec());
    event.set_content_type("text/plain");
    event.set_content_size(content_size);
    event.set_trigger(trigger);
    event.set_event_result(result);
    auto* triggered_rule = event.add_triggered_rule_info();
    triggered_rule->set_rule_id(rule_id);
    triggered_rule->set_rule_name(rule_name);
    event.set_profile_identifier(GetProfile()->GetPath().AsUTF8Unsafe());
    event.set_profile_user_name(GetProfile()->GetProfileUserName());
    return event;
  }

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
  CreateExpectedSensitiveDataEvent(
      const GURL& source_url,
      const GURL& destination_url,
      chrome::cros::reporting::proto::EventResult result,
      int64_t rule_id,
      const std::string& rule_name,
      int64_t content_size) {
    return CreateBaseSensitiveDataEvent(
        destination_url, source_url, destination_url,
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            WEB_CONTENT_UPLOAD,
        result, rule_id, rule_name, content_size);
  }

  chrome::cros::reporting::proto::DlpSensitiveDataEvent
  CreateExpectedCopySensitiveDataEvent(
      const GURL& source_url,
      chrome::cros::reporting::proto::EventResult result,
      int64_t rule_id,
      const std::string& rule_name,
      int64_t content_size) {
    return CreateBaseSensitiveDataEvent(
        source_url, source_url, GURL(),
        chrome::cros::reporting::proto::DataTransferEventTrigger::
            CLIPBOARD_COPY,
        result, rule_id, rule_name, content_size);
  }

  static void ClearClipboard() {
    ui::Clipboard::GetForCurrentThread()->Clear(
        ui::ClipboardBuffer::kCopyPaste);
  }

  static std::u16string ReadCurrentClipboardText() {
    return ui::clipboard_test_util::ReadText(
        ui::Clipboard::GetForCurrentThread(), ui::ClipboardBuffer::kCopyPaste,
        /*data_dst=*/nullptr);
  }

  // Returns the GEiC guest `WebContents`, or nullptr (with a recorded test
  // failure) if the GEiC client never became ready.
  content::WebContents* GetReadyGeicGuest() {
    if (TestResult<void> ready = WaitForGlicClient(); !ready.has_value()) {
      ADD_FAILURE() << "GEiC client did not become ready: " << ready.error();
      return nullptr;
    }
    EXPECT_EQ(GlicProviderLatch::GetProviderForTesting(*GetProfile()),
              GlicProvider::kGeminiEnterprise);

    GlicInstanceImpl* instance = GetOnlyGlicInstance();
    if (!instance) {
      ADD_FAILURE() << "No Glic instance found";
      return nullptr;
    }
    content::WebContents* geic_guest = instance->host().web_client_contents();
    EXPECT_TRUE(geic_guest != nullptr && IsGlicGuest(geic_guest));
    return geic_guest;
  }

  // Prepares a focused, selected `<textarea>` in `source_contents` so calling
  // `source_contents->Copy()` exercises the real Blink DOM copy path.
  static void PrepareDomCopySource(content::WebContents* source_contents,
                                   const std::u16string& text) {
    source_contents->Focus();
    ASSERT_TRUE(content::ExecJs(source_contents, content::JsReplace(
                                                     R"js(
              let p = document.getElementById('geic-page-text');
              if (!p) {
                p = document.createElement('p');
                p.id = 'geic-page-text';
                document.body.appendChild(p);
              }
              p.textContent = $1;

              let el = document.getElementById('geic-copy-source');
              if (!el) {
                el = document.createElement('textarea');
                el.id = 'geic-copy-source';
                document.body.appendChild(el);
              }
              el.value = $1;
              el.focus();
              el.select();
            )js",
                                                     base::UTF16ToUTF8(text))));
  }

  // Performs a real renderer DOM selection and `WebContents::Copy()` in
  // `source_contents`, verifying that the text lands on the clipboard through
  // `ClipboardHostImpl` and `ChromeContentBrowserClient`.
  static void CopyFromTabDom(content::WebContents* source_contents,
                             const std::u16string& text) {
    ASSERT_NO_FATAL_FAILURE(PrepareDomCopySource(source_contents, text));
    source_contents->Copy();
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ReadCurrentClipboardText() == text; }));
  }

  // Invokes `navigator.clipboard.writeText(...)` inside `source_contents` with
  // transient user activation from `ExecJs` (matching the GEiC response Copy
  // button). Waits for Blink to observe document focus first so `writeText()`
  // cannot race ahead of focus propagation and reject with `NotAllowedError`.
  static void TriggerAsyncClipboardWriteText(
      content::WebContents* source_contents,
      const std::u16string& text) {
    source_contents->Focus();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return content::EvalJs(source_contents, "document.hasFocus()")
          .ExtractBool();
    }));
    ASSERT_TRUE(
        content::ExecJs(source_contents,
                        content::JsReplace("navigator.clipboard.writeText($1);",
                                           base::UTF16ToUTF8(text))));
  }

  // Installs and focuses an editable `<textarea>` inside `target_contents` so
  // `target_contents->Paste()` exercises the full Blink -> `ClipboardHostImpl`
  // -> `RenderFrameHostImpl::IsClipboardPasteAllowedByPolicy` pipeline.
  static void PrepareDomPasteTarget(content::WebContents* target_contents) {
    target_contents->Focus();
    ASSERT_TRUE(content::ExecJs(target_contents, R"js(
      let target = document.getElementById('geic-paste-target');
      if (!target) {
        target = document.createElement('textarea');
        target.id = 'geic-paste-target';
        document.body.appendChild(target);
      }
      target.value = '';
      target.focus();
    )js"));
  }

  static std::string GetDomPasteTargetValue(
      content::WebContents* target_contents) {
    return content::EvalJs(target_contents,
                           "document.getElementById('geic-paste-target').value")
        .ExtractString();
  }

  // Opens GEiC on an eligible tab and returns the ready `PrivilegedWebContents`
  // guest.
  content::WebContents* OpenGeicOnEligibleTab() {
    const GURL eligible_url =
        embedded_test_server()->GetURL("eligible.example.com", "/title1.html");
    tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
    if (!active_tab ||
        !content::NavigateToURL(active_tab->GetContents(), eligible_url)) {
      ADD_FAILURE() << "Failed to navigate active tab to eligible URL";
      return nullptr;
    }
    if (auto result = OpenGlicForActiveTab(); !result.has_value()) {
      ADD_FAILURE() << "OpenGlicForActiveTab failed: " << result.error();
      return nullptr;
    }
    return GetReadyGeicGuest();
  }

  void VerifySourceOnlyCopyBlockFromGeicGuest(bool use_async_clipboard_api,
                                              int64_t rule_id,
                                              const std::string& rule_name,
                                              const std::u16string& secret) {
    content::WebContents* geic_guest = OpenGeicOnEligibleTab();
    ASSERT_TRUE(geic_guest);
    const GURL guest_url = geic_guest->GetLastCommittedURL();
    const std::string guest_host = url::Origin::Create(guest_url).host();

    data_controls::SetDataControls(
        GetProfile()->GetPrefs(),
        {base::StringPrintf(R"({
          "name": "%s",
          "rule_id": "%s",
          "sources": {
            "urls": ["%s"]
          },
          "restrictions": [
            {"class": "CLIPBOARD", "level": "BLOCK"}
          ]
        })",
                            rule_name.c_str(),
                            base::NumberToString(rule_id).c_str(),
                            guest_host.c_str())});

    ClearClipboard();

    base::RunLoop report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(report_loop.QuitClosure());
    validator.ExpectSensitiveDataEvent(CreateExpectedCopySensitiveDataEvent(
        guest_url,
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED,
        rule_id, rule_name, secret.size() * sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper block_dialog(
        data_controls::DataControlsDialog::Type::kClipboardCopyBlock);
    auto* dialog_manager =
        web_modal::WebContentsModalDialogManager::FromWebContents(geic_guest);
    ASSERT_TRUE(dialog_manager);
    EXPECT_FALSE(dialog_manager->IsDialogActive());

    if (use_async_clipboard_api) {
      ASSERT_NO_FATAL_FAILURE(
          TriggerAsyncClipboardWriteText(geic_guest, secret));
    } else {
      ASSERT_NO_FATAL_FAILURE(PrepareDomCopySource(geic_guest, secret));
      geic_guest->Copy();
    }

    block_dialog.WaitForDialogToInitialize();
    EXPECT_TRUE(dialog_manager->IsDialogActive());
    ASSERT_TRUE(block_dialog.dialog_delegate());
    EXPECT_TRUE(block_dialog.dialog_delegate()->GetWidget());
    EXPECT_TRUE(ReadCurrentClipboardText().empty());
    report_loop.Run();

    block_dialog.CloseDialogWithoutBypass();
    block_dialog.WaitForDialogToClose();
    EXPECT_FALSE(dialog_manager->IsDialogActive());

    EXPECT_TRUE(ReadCurrentClipboardText().empty());
  }

  void VerifyBlockedPasteOutToPersonalTab(content::WebContents* geic_guest,
                                          int64_t rule_id,
                                          const std::string& rule_name,
                                          const std::u16string& secret) {
    const GURL guest_url = geic_guest->GetLastCommittedURL();
    ASSERT_NO_FATAL_FAILURE(CopyFromTabDom(geic_guest, secret));

    const GURL personal_url =
        embedded_test_server()->GetURL("personal.example.com", "/title1.html");
    tabs::TabInterface* personal_tab = CreateUserInitiatedTab(personal_url);
    ASSERT_TRUE(personal_tab);
    content::WebContents* personal_contents = personal_tab->GetContents();

    base::RunLoop report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(report_loop.QuitClosure());
    validator.ExpectSensitiveDataEvent(CreateExpectedSensitiveDataEvent(
        guest_url, personal_url,
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED,
        rule_id, rule_name, secret.size() * sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper block_dialog(
        data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
    ASSERT_NO_FATAL_FAILURE(PrepareDomPasteTarget(personal_contents));
    personal_contents->Paste();

    block_dialog.WaitForDialogToInitialize();
    report_loop.Run();

    block_dialog.CloseDialogWithoutBypass();
    block_dialog.WaitForDialogToClose();

    EXPECT_EQ(GetDomPasteTargetValue(personal_contents), "");
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  ScopedPageContextEligibilityForTesting scoped_eligibility_;
};

// Verifies that under `GlicProvider::kGeminiEnterprise`, an Enterprise
// `DataControlsRules` CLIPBOARD BLOCK rule
// with `"gemini_in_chrome": true`:
// 1. Intercepts a real renderer `Paste()` into the GEiC guest DOM, shows
//    `kClipboardPasteBlock`, uploads an `EVENT_RESULT_BLOCKED` audit report,
//    and prevents the DOM `<textarea>` from receiving the copied text.
// 2. Does not block `GlicSharingManager::GetContextFromTab()` (which backs
//    `getContextFromFocusedTab()`) from extracting page text from that same
//    DLP-restricted tab.
IN_PROC_BROWSER_TEST_F(
    GeicClipboardPolicyBrowserTest,
    BlockPasteRuleBlocksDomPasteAndReportsAuditWhileTabContextSucceeds) {
  data_controls::SetDataControls(GetProfile()->GetPrefs(), {R"({
        "name": "block_eligible_tab_to_geic",
        "rule_id": "123",
        "sources": {
          "urls": ["eligible.example.com"]
        },
        "destinations": {
          "gemini_in_chrome": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  const GURL url =
      embedded_test_server()->GetURL("eligible.example.com", "/title1.html");
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  content::WebContents* source_contents = active_tab->GetContents();
  ASSERT_TRUE(content::NavigateToURL(source_contents, url));

  ASSERT_OK(OpenGlicForActiveTab());
  content::WebContents* geic_guest = GetReadyGeicGuest();
  ASSERT_TRUE(geic_guest);

  ASSERT_NO_FATAL_FAILURE(
      CopyFromTabDom(source_contents, u"confidential geic secret"));

  base::RunLoop report_loop;
  auto validator = event_report_validator_helper_->CreateValidator();
  validator.SetDoneClosure(report_loop.QuitClosure());
  validator.ExpectSensitiveDataEvent(CreateExpectedSensitiveDataEvent(
      url, geic_guest->GetLastCommittedURL(),
      chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BLOCKED, 123,
      "block_eligible_tab_to_geic",
      std::u16string_view(u"confidential geic secret").size() *
          sizeof(char16_t)));

  data_controls::DesktopDataControlsDialogTestHelper block_dialog(
      data_controls::DataControlsDialog::Type::kClipboardPasteBlock);
  base::HistogramTester histogram_tester;

  ASSERT_NO_FATAL_FAILURE(PrepareDomPasteTarget(geic_guest));
  geic_guest->Paste();

  block_dialog.WaitForDialogToInitialize();
  report_loop.Run();
  histogram_tester.ExpectTotalCount("Glic.Paste.FailedEligibilityReason.Web",
                                    0);

  block_dialog.CloseDialogWithoutBypass();
  block_dialog.WaitForDialogToClose();

  // Flush any pending renderer tasks and verify the GEiC guest DOM target never
  // received the blocked clipboard text.
  EXPECT_EQ(GetDomPasteTargetValue(geic_guest), "");

  // Meanwhile, focused-tab context extraction (`GetContextFromTab`, which backs
  // `getContextFromFocusedTab`) on the same DLP-restricted tab is unaffected by
  // the CLIPBOARD Data Controls rule and reads the page text that was blocked
  // from being pasted.
  auto options = mojom::TabContextOptions::New();
  options->inner_text = true;
  options->inner_text_bytes_limit = 10000;
  options->annotated_page_content = true;
  base::test::TestFuture<GlicGetContextResult> context_future;
  GlicInstanceImpl* instance = GetOnlyGlicInstance();
  ASSERT_TRUE(instance);
  instance->GetSharingManagerInternal().GetContextFromTab(
      active_tab->GetHandle(), *options, context_future.GetCallback());
  GlicGetContextResult context_result = context_future.Take();
  ASSERT_TRUE(context_result.has_value()) << context_result.error().message;
  ASSERT_TRUE(context_result.value()->is_tab_context());
  const mojom::TabContextResultPtr& tab_context =
      context_result.value()->get_tab_context();
  ASSERT_TRUE(tab_context->web_page_data);
  ASSERT_TRUE(tab_context->web_page_data->main_document);
  EXPECT_THAT(tab_context->web_page_data->main_document->inner_text,
              testing::HasSubstr("confidential geic secret"));
  EXPECT_TRUE(tab_context->annotated_page_data);
}

// Verifies that a CLIPBOARD WARN rule targeting `"gemini_in_chrome": true`
// shows `kClipboardPasteWarn` over the GEiC guest:
// 1. Cancelling the warning leaves the GEiC guest `<textarea>` empty and
//    reports `EVENT_RESULT_WARNED`.
// 2. Bypassing the warning populates the GEiC guest `<textarea>` with the
//    pasted text and reports `EVENT_RESULT_WARNED` + `EVENT_RESULT_BYPASSED`.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       WarnPasteRuleCancelAndBypassOnDomPasteIntoGeicGuest) {
  data_controls::SetDataControls(GetProfile()->GetPrefs(), {R"({
        "name": "warn_eligible_tab_to_geic",
        "rule_id": "456",
        "sources": {
          "urls": ["eligible.example.com"]
        },
        "destinations": {
          "gemini_in_chrome": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ]
      })"});

  const GURL url =
      embedded_test_server()->GetURL("eligible.example.com", "/title1.html");
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  content::WebContents* source_contents = active_tab->GetContents();
  ASSERT_TRUE(content::NavigateToURL(source_contents, url));

  ASSERT_OK(OpenGlicForActiveTab());
  content::WebContents* geic_guest = GetReadyGeicGuest();
  ASSERT_TRUE(geic_guest);

  ASSERT_NO_FATAL_FAILURE(
      CopyFromTabDom(source_contents, u"warned geic secret"));

  // 1. User cancels the warning dialog: DOM paste is blocked and only WARNED is
  // reported.
  {
    base::RunLoop warn_report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(warn_report_loop.QuitClosure());
    validator.ExpectSensitiveDataEvent(CreateExpectedSensitiveDataEvent(
        url, geic_guest->GetLastCommittedURL(),
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED, 456,
        "warn_eligible_tab_to_geic",
        std::u16string_view(u"warned geic secret").size() * sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper warn_dialog(
        data_controls::DataControlsDialog::Type::kClipboardPasteWarn);
    ASSERT_NO_FATAL_FAILURE(PrepareDomPasteTarget(geic_guest));
    geic_guest->Paste();

    warn_dialog.WaitForDialogToInitialize();
    warn_report_loop.Run();
    warn_dialog.CloseDialogWithoutBypass();
    warn_dialog.WaitForDialogToClose();

    EXPECT_EQ(GetDomPasteTargetValue(geic_guest), "");
  }

  // Clear the 5s per-(rfh_id, seqno) multi-format paste dedup cache before
  // simulating a second independent user paste attempt.
  enterprise_data_protection::PasteAllowedRequest::CleanupRequestsForTesting();

  // 2. User bypasses the warning dialog: DOM `<textarea>` in the GEiC guest
  // receives the pasted text and both WARNED and BYPASSED are reported.
  {
    base::RunLoop bypass_report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(bypass_report_loop.QuitClosure());
    validator.ExpectSensitiveDataEventWarnThenBypass(
        CreateExpectedSensitiveDataEvent(
            url, geic_guest->GetLastCommittedURL(),
            chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED,
            456, "warn_eligible_tab_to_geic",
            std::u16string_view(u"warned geic secret").size() *
                sizeof(char16_t)),
        CreateExpectedSensitiveDataEvent(
            url, geic_guest->GetLastCommittedURL(),
            chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED,
            456, "warn_eligible_tab_to_geic",
            std::u16string_view(u"warned geic secret").size() *
                sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper warn_dialog(
        data_controls::DataControlsDialog::Type::kClipboardPasteWarn);
    ASSERT_NO_FATAL_FAILURE(PrepareDomPasteTarget(geic_guest));
    geic_guest->Paste();

    warn_dialog.WaitForDialogToInitialize();
    warn_dialog.BypassWarning();
    warn_dialog.WaitForDialogToClose();

    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetDomPasteTargetValue(geic_guest) == "warned geic secret";
    }));

    bypass_report_loop.Run();
  }
}

// Verifies that copying from a page-context-ineligible tab and pasting into the
// GEiC guest is blocked by `GlicClipboardEligibilityMonitor` even when no
// Enterprise DataControlsRules are configured.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       IneligibleTabCopyBlockedFromPastingIntoGeicGuest) {
  const GURL ineligible_url =
      embedded_test_server()->GetURL("ineligible.example.com", "/title1.html");
  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  content::WebContents* source_contents = active_tab->GetContents();
  ASSERT_TRUE(content::NavigateToURL(source_contents, ineligible_url));

  ASSERT_OK(OpenGlicForActiveTab());
  content::WebContents* geic_guest = GetReadyGeicGuest();
  ASSERT_TRUE(geic_guest);

  ASSERT_NO_FATAL_FAILURE(
      CopyFromTabDom(source_contents, u"ineligible tab secret"));

  base::HistogramTester histogram_tester;
  ASSERT_NO_FATAL_FAILURE(PrepareDomPasteTarget(geic_guest));
  geic_guest->Paste();

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetBucketCount(
               "Glic.Paste.FailedEligibilityReason.Web",
               kPasteFailedPageContextIneligible) >= 1;
  }));
  histogram_tester.ExpectUniqueSample("Glic.Paste.FailedEligibilityReason.Web",
                                      kPasteFailedPageContextIneligible, 1);
  EXPECT_EQ(GetDomPasteTargetValue(geic_guest), "");
}

// Verifies that a source-only DataControlsRules CLIPBOARD BLOCK rule on the
// GEiC guest origin blocks real DOM `Copy()` from the `PrivilegedWebContents`
// side panel, anchors the `kClipboardCopyBlock` modal dialog on the guest,
// uploads an `EVENT_RESULT_BLOCKED` audit report with the GEiC URL as source,
// and keeps the secret off the clipboard.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       BlockCopySourceRuleBlocksDomCopyFromGeicGuest) {
  VerifySourceOnlyCopyBlockFromGeicGuest(
      /*use_async_clipboard_api=*/false, /*rule_id=*/201,
      "block_geic_copy_source_dom", u"geic confidential dom copy");
}

// Verifies that the same source-only DataControlsRules CLIPBOARD BLOCK rule on
// the GEiC guest origin also blocks `navigator.clipboard.writeText(...)` (used
// by the GEiC response Copy button), shows `kClipboardCopyBlock` on the
// `PrivilegedWebContents` side panel, reports `EVENT_RESULT_BLOCKED`, and keeps
// the secret off the clipboard.
IN_PROC_BROWSER_TEST_F(
    GeicClipboardPolicyBrowserTest,
    BlockCopySourceRuleBlocksAsyncClipboardWriteFromGeicGuest) {
  VerifySourceOnlyCopyBlockFromGeicGuest(
      /*use_async_clipboard_api=*/true, /*rule_id=*/202,
      "block_geic_copy_source_async", u"geic confidential async copy");
}

// Verifies that an OS-clipboard DataControlsRules CLIPBOARD BLOCK rule on the
// GEiC guest origin (`destinations: { os_clipboard: true }`) replaces the OS
// clipboard text with
// `IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE` for both DOM
// `Copy()` and `navigator.clipboard.writeText(...)` while keeping the original
// text cached only for managed Chrome pastes.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       BlockOsClipboardRuleReplacesClipboardTextFromGeicGuest) {
  content::WebContents* geic_guest = OpenGeicOnEligibleTab();
  ASSERT_TRUE(geic_guest);
  const std::string guest_host =
      url::Origin::Create(geic_guest->GetLastCommittedURL()).host();

  data_controls::SetDataControls(GetProfile()->GetPrefs(),
                                 {base::StringPrintf(R"({
        "name": "block_geic_os_clipboard",
        "rule_id": "203",
        "sources": {
          "urls": ["%s"]
        },
        "destinations": {
          "os_clipboard": true
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })",
                                                     guest_host.c_str())});

  const std::u16string expected_warning = l10n_util::GetStringUTF16(
      IDS_ENTERPRISE_DATA_CONTROLS_COPY_PREVENTION_WARNING_MESSAGE);

  // `destinations: { os_clipboard: true }` BLOCK performs OS-clipboard string
  // replacement (and caches the original data in `LastReplacedClipboardData`
  // for managed Chrome pastes) without emitting a CLIPBOARD_COPY audit event.
  struct {
    bool use_async_clipboard_api;
    std::u16string secret;
  } kCases[] = {
      {false, u"geic os clipboard dom secret"},
      {true, u"geic os clipboard async secret"},
  };

  for (const auto& test_case : kCases) {
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.ExpectNoReport();

    ClearClipboard();
    if (test_case.use_async_clipboard_api) {
      ASSERT_NO_FATAL_FAILURE(
          TriggerAsyncClipboardWriteText(geic_guest, test_case.secret));
    } else {
      ASSERT_NO_FATAL_FAILURE(
          PrepareDomCopySource(geic_guest, test_case.secret));
      geic_guest->Copy();
    }

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ReadCurrentClipboardText() == expected_warning; }));
    EXPECT_EQ(
        data_controls::GetLastReplacedClipboardData().clipboard_paste_data.text,
        test_case.secret);

    // Flush async reporting tasks before `validator` goes out of scope so any
    // unexpected report would be caught by `ExpectNoReport()`.
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::RunLoop().RunUntilIdle();
  }
}

// Verifies cross-tab paste-out blocking from the GEiC side panel into an
// untrusted/personal destination tab using a source URL rule on the GEiC
// origin.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       BlockPasteOutFromGeicGuestToPersonalTabByOrigin) {
  content::WebContents* geic_guest = OpenGeicOnEligibleTab();
  ASSERT_TRUE(geic_guest);
  const std::string guest_host =
      url::Origin::Create(geic_guest->GetLastCommittedURL()).host();

  data_controls::SetDataControls(GetProfile()->GetPrefs(),
                                 {base::StringPrintf(R"({
        "name": "block_geic_origin_to_personal",
        "rule_id": "204",
        "sources": {
          "urls": ["%s"]
        },
        "destinations": {
          "urls": ["personal.example.com"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })",
                                                     guest_host.c_str())});

  VerifyBlockedPasteOutToPersonalTab(geic_guest, /*rule_id=*/204,
                                     "block_geic_origin_to_personal",
                                     u"geic origin paste-out secret");
}

// Verifies cross-tab paste-out blocking from the GEiC side panel into an
// untrusted/personal destination tab using `"sources": {"gemini_in_chrome":
// true}`, which relies on `ChromeRulesService::ExtractPasteActionContext`
// recognizing `PrivilegedWebContents` via `glic::IsGlicGuest`.
IN_PROC_BROWSER_TEST_F(
    GeicClipboardPolicyBrowserTest,
    BlockPasteOutFromGeicGuestToPersonalTabByGeminiInChrome) {
  content::WebContents* geic_guest = OpenGeicOnEligibleTab();
  ASSERT_TRUE(geic_guest);

  data_controls::SetDataControls(GetProfile()->GetPrefs(), {R"({
        "name": "block_gemini_in_chrome_to_personal",
        "rule_id": "205",
        "sources": {
          "gemini_in_chrome": true
        },
        "destinations": {
          "urls": ["personal.example.com"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "BLOCK"}
        ]
      })"});

  VerifyBlockedPasteOutToPersonalTab(geic_guest, /*rule_id=*/205,
                                     "block_gemini_in_chrome_to_personal",
                                     u"geic gemini source paste-out secret");
}

// Verifies that a source-only CLIPBOARD WARN rule on the GEiC guest origin
// shows `kClipboardCopyWarn` over the GEiC `PrivilegedWebContents` side panel:
// 1. Cancelling the warning keeps the secret off the clipboard and reports
//    `EVENT_RESULT_WARNED`.
// 2. Bypassing the warning writes the secret to the clipboard and reports
//    `EVENT_RESULT_WARNED` + `EVENT_RESULT_BYPASSED`.
IN_PROC_BROWSER_TEST_F(GeicClipboardPolicyBrowserTest,
                       WarnCopyOutRuleCancelAndBypassOnGeicGuest) {
  content::WebContents* geic_guest = OpenGeicOnEligibleTab();
  ASSERT_TRUE(geic_guest);
  const GURL guest_url = geic_guest->GetLastCommittedURL();
  const std::string guest_host = url::Origin::Create(guest_url).host();

  data_controls::SetDataControls(GetProfile()->GetPrefs(),
                                 {base::StringPrintf(R"({
        "name": "warn_geic_copy_out",
        "rule_id": "206",
        "sources": {
          "urls": ["%s"]
        },
        "restrictions": [
          {"class": "CLIPBOARD", "level": "WARN"}
        ]
      })",
                                                     guest_host.c_str())});

  const std::u16string kSecret = u"warned geic copy secret";
  auto* dialog_manager =
      web_modal::WebContentsModalDialogManager::FromWebContents(geic_guest);
  ASSERT_TRUE(dialog_manager);

  // 1. User cancels the warning dialog: copy is aborted and only WARNED is
  // reported.
  {
    ClearClipboard();
    base::RunLoop warn_report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(warn_report_loop.QuitClosure());
    validator.ExpectSensitiveDataEvent(CreateExpectedCopySensitiveDataEvent(
        guest_url,
        chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED, 206,
        "warn_geic_copy_out", kSecret.size() * sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper warn_dialog(
        data_controls::DataControlsDialog::Type::kClipboardCopyWarn);
    ASSERT_NO_FATAL_FAILURE(PrepareDomCopySource(geic_guest, kSecret));
    geic_guest->Copy();

    warn_dialog.WaitForDialogToInitialize();
    EXPECT_TRUE(dialog_manager->IsDialogActive());
    warn_report_loop.Run();
    EXPECT_TRUE(ReadCurrentClipboardText().empty());

    warn_dialog.CloseDialogWithoutBypass();
    warn_dialog.WaitForDialogToClose();
    EXPECT_FALSE(dialog_manager->IsDialogActive());
    EXPECT_TRUE(ReadCurrentClipboardText().empty());
  }

  // 2. User bypasses the warning dialog: clipboard receives the copied text and
  // both WARNED and BYPASSED are reported.
  {
    ClearClipboard();
    base::RunLoop bypass_report_loop;
    auto validator = event_report_validator_helper_->CreateValidator();
    validator.SetDoneClosure(bypass_report_loop.QuitClosure());
    validator.ExpectSensitiveDataEventWarnThenBypass(
        CreateExpectedCopySensitiveDataEvent(
            guest_url,
            chrome::cros::reporting::proto::EventResult::EVENT_RESULT_WARNED,
            206, "warn_geic_copy_out", kSecret.size() * sizeof(char16_t)),
        CreateExpectedCopySensitiveDataEvent(
            guest_url,
            chrome::cros::reporting::proto::EventResult::EVENT_RESULT_BYPASSED,
            206, "warn_geic_copy_out", kSecret.size() * sizeof(char16_t)));

    data_controls::DesktopDataControlsDialogTestHelper warn_dialog(
        data_controls::DataControlsDialog::Type::kClipboardCopyWarn);
    ASSERT_NO_FATAL_FAILURE(
        TriggerAsyncClipboardWriteText(geic_guest, kSecret));

    warn_dialog.WaitForDialogToInitialize();
    EXPECT_TRUE(dialog_manager->IsDialogActive());
    EXPECT_TRUE(ReadCurrentClipboardText().empty());

    warn_dialog.BypassWarning();
    warn_dialog.WaitForDialogToClose();
    EXPECT_FALSE(dialog_manager->IsDialogActive());

    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return ReadCurrentClipboardText() == kSecret; }));
    bypass_report_loop.Run();
  }
}

}  // namespace
}  // namespace glic
