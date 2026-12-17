// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_action_tab_helper.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/icu_test_util.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/text_selection/browser/selection_action_presenter.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_browser_test_helper.h"
#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/context_menu_interceptor.h"
#include "content/public/test/hit_test_region_observer.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/dns/mock_host_resolver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"
#include "third_party/blink/public/common/input/web_pointer_properties.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/vector2d.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace text_selection {
namespace {

class RecordingSelectionActionPresenter : public SelectionActionPresenter {
 public:
  void Show(tabs::TabInterface& tab,
            content::RenderFrameHost& source_frame,
            const gfx::Rect& anchor_rect_in_screen,
            const SelectionAction& primary_action,
            const ClassifiedSelection& selection) override {
    ++show_count_;
    showing_ = true;
    last_source_frame_ = source_frame.GetWeakDocumentPtr();
    last_anchor_rect_ = anchor_rect_in_screen;
    last_action_.emplace(primary_action);
  }

  void Hide() override { showing_ = false; }

  bool is_showing() const { return showing_; }
  int show_count() const { return show_count_; }
  content::RenderFrameHost* last_source_frame() const {
    return last_source_frame_.AsRenderFrameHostIfValid();
  }
  const gfx::Rect& last_anchor_rect() const { return last_anchor_rect_; }
  const std::optional<SelectionAction>& last_action() const {
    return last_action_;
  }

  base::WeakPtr<RecordingSelectionActionPresenter> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

 private:
  int show_count_ = 0;
  bool showing_ = false;
  content::WeakDocumentPtr last_source_frame_;
  gfx::Rect last_anchor_rect_;
  std::optional<SelectionAction> last_action_;
  base::WeakPtrFactory<RecordingSelectionActionPresenter> weak_factory_{this};
};

constexpr std::string_view kDefaultTestPageHtml =
    "<html><body style=\"margin: 24px; font: 20px/1.6 monospace;\">"
    "<p id=\"tz\" style=\"white-space: nowrap;\">Join our standup at "
    "<span id=\"tz_target\">3:00 PM CET</span> tomorrow.</p>"
    "<p id=\"utc\" style=\"white-space: nowrap;\">Maintenance at "
    "<span id=\"utc_target\">15:00 UTC</span> tonight.</p>"
    "</body></html>";

std::unique_ptr<net::test_server::HttpResponse> HandleTestPage(
    const net::test_server::HttpRequest& request) {
  auto response = std::make_unique<net::test_server::BasicHttpResponse>();
  response->set_code(net::HTTP_OK);
  response->set_content_type("text/html; charset=utf-8");
  if (request.relative_url == "/page2") {
    response->set_content(
        "<html><body><p id='p'>Second page</p></body></html>");
    return response;
  }
  if (request.relative_url == "/local") {
    response->set_content("<html><body><p>3:00 PM PT</p></body></html>");
    return response;
  }
  if (request.relative_url == "/multiline") {
    response->set_content(
        "<html><body><p>Line 1<br>Line 2<br>Line 3<br>3:00 PM CET</p>"
        "</body></html>");
    return response;
  }
  if (request.relative_url == "/long") {
    response->set_content("<html><body><p>" + std::string(260, 'a') +
                          " 3:00 PM CET</p></body></html>");
    return response;
  }
  if (request.relative_url == "/editable") {
    response->set_content(
        "<html><body><input id='editable' type='text' value='3:00 PM CET' "
        "autofocus /></body></html>");
    return response;
  }
  if (request.relative_url == "/iframe_host") {
    const std::string port = request.GetURL().GetPort();
    response->set_content(
        base::StringPrintf("<html><body style='margin:0;'>"
                           "<iframe id='child' width='800' height='200' "
                           "src='http://subframe.test:%s/'></iframe>"
                           "</body></html>",
                           port.c_str()));
    return response;
  }
  response->set_content(kDefaultTestPageHtml);
  return response;
}

void PrepareFrameForSelection(content::WebContents* web_contents,
                              content::RenderFrameHost* frame) {
  web_contents->Focus();
  // `browser_tests` run parallel windows without guaranteed native key-window
  // focus on macOS/Windows; pin view focus so `HasFocus()` is deterministic.
  if (content::RenderWidgetHostView* view = frame->GetView()) {
    view->SetHasFocusForTesting(true);
  }
  content::WaitForHitTestData(frame);
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(web_contents);
}

void SelectAllAndWait(content::WebContents* web_contents) {
  TextSelectionWaiter waiter(web_contents);
  web_contents->SelectAll();
  EXPECT_FALSE(waiter.Wait().empty());
}

class TextSelectionActionTabHelperBrowserTest : public InProcessBrowserTest {
 public:
  TextSelectionActionTabHelperBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kTextSelectionActions);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    scoped_locale_.emplace(base::i18n::GetKnownLanguageTag("en-US"));
    scoped_tz_.emplace("America/Los_Angeles");
    clipboard_scope_.emplace();
    host_resolver()->AddRule("*", "127.0.0.1");
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&HandleTestPage));
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    clipboard_scope_.reset();
    scoped_tz_.reset();
    scoped_locale_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  tabs::TabInterface* active_tab() {
    return browser()->GetTabStripModel()->GetActiveTab();
  }

  content::WebContents* active_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  base::WeakPtr<RecordingSelectionActionPresenter> AttachRecordingPresenter(
      TextSelectionActionTabHelper* helper) {
    auto presenter = std::make_unique<RecordingSelectionActionPresenter>();
    base::WeakPtr<RecordingSelectionActionPresenter> weak_presenter =
        presenter->GetWeakPtr();
    helper->SetPresenterForTesting(std::move(presenter));
    return weak_presenter;
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<base::i18n::ScopedDefaultIcuLocale> scoped_locale_;
  std::optional<base::test::ScopedRestoreDefaultTimezone> scoped_tz_;
  std::optional<content::BrowserTestClipboardScope> clipboard_scope_;
};

IN_PROC_BROWSER_TEST_F(
    TextSelectionActionTabHelperBrowserTest,
    HighlightsForeignTimezoneInvokesPresenterCopiesAndSurvivesDiscard) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());

  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(active_tab());
  ASSERT_NE(helper, nullptr);
  base::WeakPtr<RecordingSelectionActionPresenter> presenter =
      AttachRecordingPresenter(helper);

  // Highlight "3:00 PM CET" inside "Join our standup at 3:00 PM CET tomorrow."
  DragSelectElement(active_contents()->GetPrimaryMainFrame(), "tz_target");

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 1 && presenter->is_showing();
  }));

  ASSERT_TRUE(helper->GetCurrentMatch().has_value());
  EXPECT_EQ(helper->GetCurrentMatch()->category(),
            SelectionCategory::kForeignTimezone);
  EXPECT_EQ(helper->GetCurrentMatch()->matched_text, u"3:00 PM CET");
  const auto* tz_data =
      std::get_if<ForeignTimezoneData>(&helper->GetCurrentMatch()->payload);
  ASSERT_NE(tz_data, nullptr);
  base::Time::Exploded utc_exploded = {};
  tz_data->utc_time.UTCExplode(&utc_exploded);
  EXPECT_EQ(utc_exploded.hour, 14);
  EXPECT_EQ(utc_exploded.minute, 0);
  EXPECT_EQ(utc_exploded.second, 0);
  EXPECT_EQ(tz_data->local_day_offset, 0);
  EXPECT_TRUE(helper->HasActiveEntityForSelection(u"  3:00 PM CET  "));
  EXPECT_FALSE(helper->HasActiveEntityForSelection(u"15:00 UTC"));

  EXPECT_FALSE(presenter->last_anchor_rect().IsEmpty());
  ASSERT_TRUE(presenter->last_action().has_value());

  // Executing the built action copies the local converted time to clipboard.
  ASSERT_NE(presenter->last_source_frame(), nullptr);
  presenter->last_action()->provider->ExecuteAction(
      *active_tab(), *presenter->last_source_frame(),
      *helper->GetCurrentMatch());
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string copied;
  ASSERT_TRUE(base::test::RunUntil([&]() {
    copied = ui::clipboard_test_util::ReadText(
        clipboard, ui::ClipboardBuffer::kCopyPaste, /*data_dst=*/nullptr);
    return !copied.empty();
  }));
  EXPECT_TRUE(copied == u"6:00\u202FAM PST" || copied == u"7:00\u202FAM PDT")
      << copied;
  EXPECT_EQ(presenter->last_action()->pill_label, copied + u" \u00B7 Copy");

  // Trimming the last character ("3:00 PM CE") still expands via surrounding
  // text to recover "3:00 PM CET".
  {
    TextSelectionWaiter waiter(active_contents());
    active_contents()->AdjustSelectionByCharacterOffset(
        /*start_adjust=*/0, /*end_adjust=*/-1, /*show_selection_menu=*/false);
    EXPECT_EQ(waiter.Wait(), u"3:00 PM CE");
  }
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 2 && presenter->is_showing();
  }));
  ASSERT_TRUE(helper->GetCurrentMatch().has_value());
  EXPECT_EQ(helper->GetCurrentMatch()->matched_text, u"3:00 PM CET");

  // Discarding the tab's WebContents recreates the helper bound to the new
  // WebContents without leaving dangling RenderWidgetHost observers.
  std::unique_ptr<content::WebContents> replacement =
      content::WebContents::Create(content::WebContents::CreateParams(
          active_contents()->GetBrowserContext()));
  std::unique_ptr<content::WebContents> discarded =
      browser()->GetTabStripModel()->DiscardWebContents(active_contents(),
                                                        std::move(replacement));
  discarded.reset();

  TextSelectionActionTabHelper* post_discard_helper =
      TextSelectionActionTabHelper::From(active_tab());
  ASSERT_NE(post_discard_helper, nullptr);
  EXPECT_FALSE(presenter);
  base::WeakPtr<RecordingSelectionActionPresenter> post_discard_presenter =
      AttachRecordingPresenter(post_discard_helper);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  DragSelectElement(active_contents()->GetPrimaryMainFrame(), "tz_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return post_discard_presenter->show_count() == 1 &&
           post_discard_presenter->is_showing();
  }));

  // Incognito tabs also attach TextSelectionActionTabHelper and classify
  // selections using an isolated off-the-record service.
  BrowserWindowInterface* incognito = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito->GetProfile()->IsOffTheRecord());
  EXPECT_NE(
      TextSelectionServiceFactory::GetForProfile(incognito->GetProfile()),
      TextSelectionServiceFactory::GetForProfile(browser()->GetProfile()));
  tabs::TabInterface* incognito_tab =
      incognito->GetTabStripModel()->GetActiveTab();
  TextSelectionActionTabHelper* incognito_helper =
      TextSelectionActionTabHelper::From(incognito_tab);
  ASSERT_NE(incognito_helper, nullptr);
  EXPECT_NE(incognito_helper, post_discard_helper);
  base::WeakPtr<RecordingSelectionActionPresenter> incognito_presenter =
      AttachRecordingPresenter(incognito_helper);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      incognito, embedded_test_server()->GetURL("example.com", "/")));
  content::WebContents* incognito_contents = incognito_tab->GetContents();
  PrepareFrameForSelection(incognito_contents,
                           incognito_contents->GetPrimaryMainFrame());
  DragSelectElement(incognito_contents->GetPrimaryMainFrame(), "tz_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return incognito_presenter->show_count() == 1 &&
           incognito_presenter->is_showing();
  }));
  ASSERT_TRUE(incognito_helper->GetCurrentMatch().has_value());
  EXPECT_EQ(incognito_helper->GetCurrentMatch()->matched_text, u"3:00 PM CET");
}

IN_PROC_BROWSER_TEST_F(TextSelectionActionTabHelperBrowserTest,
                       EnforcesEditableHostBlocklistNonHttpAndLocalGates) {
  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(active_tab());
  ASSERT_NE(helper, nullptr);
  base::WeakPtr<RecordingSelectionActionPresenter> presenter =
      AttachRecordingPresenter(helper);

  int classifications_finished = 0;
  base::CallbackListSubscription sub =
      helper->RegisterClassificationCompleteCallback(
          base::BindRepeating([](int* count) { ++(*count); },
                              base::Unretained(&classifications_finished)));

  // Editable input is skipped before classification even starts.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/editable")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return active_contents()->IsFocusedElementEditable(); }));
  SelectAllAndWait(active_contents());
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_EQ(classifications_finished, 0);
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());

  // Local timezone ("3:00 PM PT" in America/Los_Angeles) runs async
  // surrounding-text lookup + classification to completion and produces no
  // match.
  const int before_local = classifications_finished;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/local")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  SelectAllAndWait(active_contents());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return classifications_finished > before_local; }));
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());

  // Selection exceeding 3 lines is rejected early before classification starts.
  const int before_multiline = classifications_finished;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/multiline")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  SelectAllAndWait(active_contents());
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_EQ(classifications_finished, before_multiline);
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());

  // Selection exceeding 250 chars is rejected early before classification
  // starts.
  const int before_long = classifications_finished;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/long")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  SelectAllAndWait(active_contents());
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_EQ(classifications_finished, before_long);
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());

  // Intercept HTTPS requests for default-blocked hosts (`docs.google.com`,
  // `figma.com`) so HSTS preload upgrades never stall against the plain-HTTP
  // `EmbeddedTestServer`.
  {
    content::URLLoaderInterceptor blocked_host_interceptor(base::BindRepeating(
        [](content::URLLoaderInterceptor::RequestParams* params) {
          const GURL& url = params->url_request.url;
          if (url == GURL("https://docs.google.com/") ||
              url == GURL("https://figma.com/")) {
            content::URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
                kDefaultTestPageHtml, params->client.get());
            return true;
          }
          if (url == GURL("https://example.com/blocked_iframe_host")) {
            content::URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n",
                "<html><body style='margin:0;'>"
                "<iframe id='blocked_child' width='800' height='200' "
                "src='https://figma.com/'></iframe>"
                "</body></html>",
                params->client.get());
            return true;
          }
          if (url.SchemeIs(url::kHttpsScheme) &&
              (url.host() == "docs.google.com" || url.host() == "figma.com" ||
               url.host() == "example.com")) {
            content::URLLoaderInterceptor::WriteResponse(
                "HTTP/1.1 404 Not Found\nContent-Type: text/plain\n\n", "",
                params->client.get());
            return true;
          }
          return false;
        }));

    // Default blocked top-level host ("docs.google.com") is rejected
    // synchronously before classification starts.
    const int before_blocked = classifications_finished;
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                             GURL("https://docs.google.com/")));
    PrepareFrameForSelection(active_contents(),
                             active_contents()->GetPrimaryMainFrame());
    DragSelectElement(active_contents()->GetPrimaryMainFrame(), "tz_target");
    ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
    EXPECT_EQ(classifications_finished, before_blocked);
    EXPECT_FALSE(helper->IsClassificationInFlightForSelection(u"3:00 PM CET"));
    EXPECT_EQ(presenter->show_count(), 0);
    EXPECT_FALSE(helper->GetCurrentMatch().has_value());

    // Default blocked iframe ("figma.com") embedded in an allowed top-level
    // host is also rejected synchronously before classification starts.
    const int before_blocked_iframe = classifications_finished;
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), GURL("https://example.com/blocked_iframe_host")));
    content::RenderFrameHost* blocked_child =
        content::ChildFrameAt(active_contents()->GetPrimaryMainFrame(), 0);
    ASSERT_NE(blocked_child, nullptr);
    ASSERT_TRUE(blocked_child->IsCrossProcessSubframe());
    PrepareFrameForSelection(active_contents(), blocked_child);
    DragSelectElement(blocked_child, "tz_target");
    ASSERT_TRUE(content::ExecJs(blocked_child, "true"));
    EXPECT_EQ(classifications_finished, before_blocked_iframe);
    EXPECT_FALSE(helper->IsClassificationInFlightForSelection(u"3:00 PM CET"));
    EXPECT_EQ(presenter->show_count(), 0);
    EXPECT_FALSE(helper->GetCurrentMatch().has_value());
  }

  // Non-HTTP(S) scheme (`data:`) is rejected synchronously before
  // classification starts.
  const int before_data = classifications_finished;
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), GURL("data:text/html,<p>3:00 PM CET</p>")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  SelectAllAndWait(active_contents());
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_EQ(classifications_finished, before_data);
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());
}

IN_PROC_BROWSER_TEST_F(
    TextSelectionActionTabHelperBrowserTest,
    InputStateMachineDefersDragPreservesRightClickAndDismisses) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/")));
  PrepareFrameForSelection(active_contents(),
                           active_contents()->GetPrimaryMainFrame());
  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(active_tab());
  ASSERT_NE(helper, nullptr);
  base::WeakPtr<RecordingSelectionActionPresenter> presenter =
      AttachRecordingPresenter(helper);

  content::RenderFrameHost* main_frame =
      active_contents()->GetPrimaryMainFrame();
  content::RenderWidgetHost* rwh = main_frame->GetRenderWidgetHost();
  ASSERT_NE(rwh, nullptr);

  // Dragging across "3:00 PM CET" without releasing the left button triggers
  // OnTextSelectionChanged, which must stay deferred until mouse up.
  const ElementDragPoints pts = StartDragSelectElement(main_frame, "tz_target");
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_EQ(presenter->show_count(), 0);
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());

  // Release left mouse button -> deferred classification fires and shows pill.
  EndDragSelectElement(main_frame, pts);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 1 && presenter->is_showing();
  }));
  ASSERT_TRUE(helper->GetCurrentMatch().has_value());

  // Full Ctrl+C / Cmd+C (down + up) preserves the visible pill and match.
  constexpr bool kIsMac = BUILDFLAG(IS_MAC);
  content::SimulateKeyPressWithoutChar(
      active_contents(), ui::DomKey::FromCharacter('c'), ui::DomCode::US_C,
      ui::VKEY_C, /*control=*/!kIsMac, /*shift=*/false, /*alt=*/false,
      /*command=*/kIsMac);
  ASSERT_TRUE(content::ExecJs(active_contents(), "true"));
  EXPECT_TRUE(presenter->is_showing());
  EXPECT_EQ(presenter->show_count(), 1);
  EXPECT_TRUE(helper->GetCurrentMatch().has_value());

  // Escape dismisses the pill.
  content::SimulateKeyPressWithoutChar(
      active_contents(), ui::DomKey::ESCAPE, ui::DomCode::ESCAPE,
      ui::VKEY_ESCAPE, /*control=*/false, /*shift=*/false, /*alt=*/false,
      /*command=*/false);
  ASSERT_TRUE(base::test::RunUntil([&]() { return !presenter->is_showing(); }));

  // Re-select another timezone and verify mouse wheel scroll dismisses it.
  DragSelectElement(main_frame, "utc_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 2 && presenter->is_showing();
  }));

  // Complete both kPhaseBegan and kPhaseEnded wheel phases and wait for their
  // synthesized gesture scroll ACKs so scroll latching cannot race with the
  // next drag selection.
  {
    const gfx::Point wheel_point(static_cast<int>(pts.start_x),
                                 static_cast<int>(pts.center_y));
    content::InputEventAckWaiter scroll_begin_waiter(
        rwh, blink::WebInputEvent::Type::kGestureScrollBegin);
    content::SimulateMouseWheelEvent(active_contents(), wheel_point,
                                     gfx::Vector2d(0, -20),
                                     blink::WebMouseWheelEvent::kPhaseBegan);
    scroll_begin_waiter.Wait();

    content::InputEventAckWaiter scroll_end_waiter(
        rwh, blink::WebInputEvent::Type::kGestureScrollEnd);
    content::SimulateMouseWheelEvent(active_contents(), wheel_point,
                                     gfx::Vector2d(0, 0),
                                     blink::WebMouseWheelEvent::kPhaseEnded);
    scroll_end_waiter.Wait();
  }
  ASSERT_TRUE(base::test::RunUntil([&]() { return !presenter->is_showing(); }));

  // Re-show pill and verify visibility hidden dismisses it.
  DragSelectElement(main_frame, "tz_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 3 && presenter->is_showing();
  }));
  active_contents()->WasHidden();
  EXPECT_FALSE(presenter->is_showing());
  active_contents()->WasShown();
  active_contents()->Focus();

  // Re-show pill and verify losing focus dismisses a visible pill.
  DragSelectElement(main_frame, "utc_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 4 && presenter->is_showing();
  }));
  rwh->Blur();
  static_cast<content::WebContentsObserver*>(helper)->OnWebContentsLostFocus(
      rwh);
  EXPECT_FALSE(presenter->is_showing());
  rwh->Focus();
  rwh->FlushForTesting();

  // An abandoned drag (focus lost without mouseup) must reset `is_selecting_`
  // so a non-mouse selection update (without `kMouseUp`) still classifies.
  StartDragSelectElement(main_frame, "tz_target");
  rwh->Blur();
  static_cast<content::WebContentsObserver*>(helper)->OnWebContentsLostFocus(
      rwh);
  rwh->Focus();
  rwh->FlushForTesting();
  {
    TextSelectionWaiter waiter(active_contents());
    active_contents()->AdjustSelectionByCharacterOffset(
        /*start_adjust=*/0, /*end_adjust=*/-1, /*show_selection_menu=*/false);
    EXPECT_EQ(waiter.Wait(), u"3:00 PM CE");
  }
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 5 && presenter->is_showing();
  }));

  // Right mouse click over the selected text hides the pill so it does not
  // overlap the context menu while preserving `GetCurrentMatch()` for the menu
  // observer. Intercept ShowContextMenu so macOS does not enter AppKit's
  // synchronous modal NSMenu loop.
  {
    content::ContextMenuInterceptor context_menu_interceptor(
        main_frame,
        content::ContextMenuInterceptor::ShowBehavior::kPreventShow);
    const int right_click_x = static_cast<int>((pts.start_x + pts.end_x) / 2);
    content::SimulateMouseClickAt(
        active_contents(), blink::WebInputEvent::kNoModifiers,
        blink::WebPointerProperties::Button::kRight,
        gfx::Point(right_click_x, static_cast<int>(pts.center_y)));
    context_menu_interceptor.Wait();
    ASSERT_TRUE(
        base::test::RunUntil([&]() { return !presenter->is_showing(); }));
    EXPECT_TRUE(helper->GetCurrentMatch().has_value());
    EXPECT_EQ(helper->GetCurrentMatch()->matched_text, u"3:00 PM CET");
  }

  // When the widget view loses focus (e.g., background window or Omnibox
  // focus), classification still records the match without invoking `Show()`.
  {
    content::RenderWidgetHostView* view = main_frame->GetView();
    ASSERT_NE(view, nullptr);
    view->SetHasFocusForTesting(false);
    DragSelectElement(main_frame, "utc_target");
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return helper->HasActiveEntityForSelection(u"15:00 UTC"); }));
    EXPECT_FALSE(presenter->is_showing());
    EXPECT_EQ(presenter->show_count(), 5);
    view->SetHasFocusForTesting(std::nullopt);
  }

  // Navigating to a new page clears the active match.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("example.com", "/page2")));
  EXPECT_FALSE(helper->GetCurrentMatch().has_value());
}

IN_PROC_BROWSER_TEST_F(TextSelectionActionTabHelperBrowserTest,
                       CrossOriginIframeSelectionClearedOnFrameDeletion) {
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(),
      embedded_test_server()->GetURL("example.com", "/iframe_host")));
  content::RenderFrameHost* child_frame =
      content::ChildFrameAt(active_contents()->GetPrimaryMainFrame(), 0);
  ASSERT_NE(child_frame, nullptr);
  ASSERT_TRUE(child_frame->IsCrossProcessSubframe());
  PrepareFrameForSelection(active_contents(), child_frame);

  TextSelectionActionTabHelper* helper =
      TextSelectionActionTabHelper::From(active_tab());
  ASSERT_NE(helper, nullptr);
  base::WeakPtr<RecordingSelectionActionPresenter> presenter =
      AttachRecordingPresenter(helper);

  DragSelectElement(child_frame, "tz_target");
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return presenter->show_count() == 1 && presenter->is_showing();
  }));
  ASSERT_TRUE(helper->GetCurrentMatch().has_value());
  EXPECT_EQ(helper->GetCurrentMatch()->matched_text, u"3:00 PM CET");

  // Removing the iframe triggers RenderFrameDeleted and clears active UI/match.
  ASSERT_TRUE(content::ExecJs(active_contents(),
                              "document.getElementById('child').remove();"));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return !presenter->is_showing() && !helper->GetCurrentMatch().has_value();
  }));
}

IN_PROC_BROWSER_TEST_F(TextSelectionActionTabHelperBrowserTest,
                       NotAttachedInPopupOrGuestWindows) {
  BrowserWindowInterface* popup =
      CreateBrowserForPopup(browser()->GetProfile());
  tabs::TabInterface* popup_tab = popup->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(popup_tab, nullptr);
  EXPECT_EQ(TextSelectionActionTabHelper::From(popup_tab), nullptr);
#if !BUILDFLAG(IS_CHROMEOS)
  BrowserWindowInterface* guest = CreateGuestBrowser();
  tabs::TabInterface* guest_tab = guest->GetTabStripModel()->GetActiveTab();
  ASSERT_NE(guest_tab, nullptr);
  EXPECT_EQ(TextSelectionActionTabHelper::From(guest_tab), nullptr);
#endif  // !BUILDFLAG(IS_CHROMEOS)
}

class TextSelectionActionTabHelperDisabledBrowserTest
    : public InProcessBrowserTest {
 public:
  TextSelectionActionTabHelperDisabledBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(features::kTextSelectionActions);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(TextSelectionActionTabHelperDisabledBrowserTest,
                       NotAttachedWhenFeatureDisabled) {
  EXPECT_EQ(TextSelectionActionTabHelper::From(
                browser()->GetTabStripModel()->GetActiveTab()),
            nullptr);
}

}  // namespace
}  // namespace text_selection
