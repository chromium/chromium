// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/browser/ttc/debug/ttc_internals_ui.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/prefs/pref_service.h"
#include "components/ttc/app/public/debug_sink.h"
#include "components/webui/chrome_urls/pref_names.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/devtools/console_message.mojom.h"
#include "url/gurl.h"

namespace ttc {
namespace {

// Waits until the JS expression `condition` is true on the page. There is no
// time limit here: the test launcher's timeout catches real hangs.
[[nodiscard]] testing::AssertionResult WaitForJsCondition(
    content::WebContents* contents,
    std::string_view condition) {
  const content::EvalJsResult result = content::EvalJs(
      contents, base::StrCat({"(async () => {\n"
                              "  while (!(",
                              condition,
                              ")) {\n"
                              "    await new Promise(r => setTimeout(r, 50));\n"
                              "  }\n"
                              "  return true;\n"
                              "})()"}));
  if (result == true) {
    return testing::AssertionSuccess();
  }
  return testing::AssertionFailure()
         << "Waiting for `" << condition << "` failed: " << result;
}

// Returns the ids of the elements that have the `hidden` attribute but are
// rendered anyway, as buttons would be without the stylesheet's [hidden] rule.
std::string RenderedHiddenElements(content::WebContents* contents) {
  return content::EvalJs(contents, R"(
      [...document.querySelectorAll('[hidden]')]
          .filter(node => getComputedStyle(node).display !== 'none')
          .map(node => `#${node.id}`).join(' '))")
      .ExtractString();
}

class TtcInternalsBrowserTestBase : public PlatformBrowserTest {
 protected:
  content::WebContents* web_contents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }
  Profile* profile() { return chrome_test_utils::GetProfile(this); }

  void EnableInternalDebugPages() {
    g_browser_process->local_state()->SetBoolean(
        chrome_urls::kInternalOnlyUisEnabled, true);
  }

  // Whether the active tab shows the TTC internals page itself, rather than
  // e.g. Chrome's page for disabled internal debugging pages.
  bool ShowsTtcInternals() {
    return content::EvalJs(web_contents(),
                           "!!document.getElementById('timeline')")
        .ExtractBool();
  }
};

class TtcInternalsBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 protected:
  // Outlives the profile, for sessions recorded with it.
  base::SimpleTestTickClock clock_;

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ShowsEmptyStateWithoutSession) {
  content::WebContentsConsoleObserver console(web_contents());
  console.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('transport-chip').textContent === "
      "'No session'"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((async () => {
    // Let the first render frame run.
    await new Promise(r => requestAnimationFrame(() => setTimeout(r, 0)));
    // `hidden` must actually hide, whatever the element's display style.
    const shown = id => {
      const node = document.getElementById(id);
      return !node.hidden && node.getClientRects().length > 0;
    };
    // There is nothing to export.
    const exportDisabled =
        ['export-json', 'export-input-wav', 'export-output-wav'].every(
            id => document.getElementById(id).disabled);
    return [document.title, shown('empty-state'),
            shown('problems-badge'), shown('turns-empty'), shown('turns'),
            shown('transcript-empty'), shown('tool-calls-empty'),
            shown('tool-calls'), shown('events-empty'),
            shown('copy-session-id'), exportDisabled].join(',');
  })())"),
            "TTC internals,true,false,true,false,true,true,false,true,false,"
            "true");
  // Without a session the hidden elements include buttons.
  EXPECT_EQ(RenderedHiddenElements(web_contents()), "");
  EXPECT_TRUE(console.messages().empty()) << console.GetMessageAt(0u);
}

// Renders a recorded session end to end: the page catches up via
// RequestState() and then follows live updates.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, RendersLiveSession) {
  content::WebContentsConsoleObserver console(web_contents());
  console.SetFilter(base::BindRepeating(
      [](const content::WebContentsConsoleObserver::Message& message) {
        return message.log_level == blink::mojom::ConsoleMessageLevel::kError;
      }));

  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  ASSERT_TRUE(service);
  // Time stands still, so that no time-based problem (e.g. stalled playback)
  // joins the expected one while the test waits.
  service->SetTickClockForTesting(&clock_);
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  ASSERT_TRUE(session);
  session->OnCaptureFormat({.sample_rate = 48000, .channels = 1});
  session->OnTransportStateChanged(true);
  session->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-dev"});

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(ShowsTtcInternals());

  const std::vector<int16_t> loud(1600, 3000);
  for (int i = 0; i < 5; ++i) {
    session->OnMicLevel(0.1f);
    session->OnClientFrame(DebugSink::AudioInput{.pcm = loud});
  }
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = true, .text = "hello there"});
  // Two seconds of server audio.
  const std::vector<int16_t> reply(2400, 1000);
  for (int i = 0; i < 20; ++i) {
    session->OnServerFrame(
        DebugSink::AudioOutput{.sequence_number = i, .pcm = reply});
  }
  // A tool call that "succeeds" in a background tab, within the same turn.
  const std::string args = R"({"url":"https://google.com"})";
  session->OnServerFrame(DebugSink::ToolCall{
      .call_id = "call-1", .name = "navigate", .arguments_json = args});
  session->OnToolDispatched("call-1", "navigate", args);
  session->OnToolTarget(
      "call-1",
      TtcDebugSession::TabSnapshot{.tab_id = 3,
                                   .url = "https://example.com/",
                                   .title = "Example",
                                   .visible = false,
                                   .active_in_window = false},
      /*verifying=*/true);
  session->OnToolSucceeded("call-1", std::nullopt);
  session->OnToolEffect("call-1", /*verified=*/false,
                        "committed in a tab that isn't visible");
  session->OnServerFrame(DebugSink::TurnComplete());

  // Wait for the UI to render the live updates: the Send stage is only ok
  // once the page has the audio that was sent after it opened.
  ASSERT_TRUE(WaitForJsCondition(web_contents(), R"(
      document.querySelectorAll('.stage').length === 6 &&
      [...document.querySelectorAll('.stage.ok .name')].some(
          name => name.textContent === 'Send') &&
      document.querySelector('#turns tbody tr') !== null &&
      document.getElementById('transcript').textContent.includes(
          'hello there') &&
      document.getElementById('session-id').textContent.includes('srv-dev') &&
      document.querySelector(
          '#problems .problem.sev-error[data-key="tool_no_effect:1"]') !==
          null &&
      document.querySelector('#tool-calls tbody tr') !== null &&
      document.getElementById('problems-badge').textContent.includes(
          '1 error'))"));

  // The counters show what was sent and received.
  EXPECT_EQ(content::EvalJs(web_contents(), R"(
      [...document.querySelectorAll('#counters span')]
          .map(span => span.textContent)
          .filter(text => /^(Chunks sent|Audio chunks received): /.test(text))
          .join(', '))"),
            "Chunks sent: 5, Audio chunks received: 20");

  // The turn's "Reply" button fetches exactly the received audio. The two
  // seconds of reply audio (96 KB) are large enough for GetAudio() to return
  // them in shared memory. The page records what it fetched before it
  // touches audio output, so this doesn't need an audio device.
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const buttons = document.querySelectorAll('#turns tbody button');
    if (buttons.length !== 2 || buttons[1].disabled) {
      return 'missing buttons';
    }
    buttons[1].click();
    return 'clicked';
  })())"),
            "clicked");
  ASSERT_TRUE(WaitForJsCondition(web_contents(), "!!window.ttcLastPlayback"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const p = window.ttcLastPlayback;
    return [p.samples, p.sampleRate, p.first].join(',');
  })())"),
            "48000,24000,1000");

  // A problem links to its tool call, which expands to show the details.
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const problem = document.querySelector(
        '#problems .problem[data-key="tool_no_effect:1"]');
    const link = [...problem.querySelectorAll('button')].find(
        b => b.textContent.includes('tool call #1'));
    if (!link) {
      return 'no tool call link';
    }
    link.click();
    const details = document.querySelector('#tool-calls tr.expanded');
    return details ? details.textContent.includes('not visible') : 'no details';
  })())"),
            true);

  // Ending the session keeps it on the page.
  service->EndSession(session);
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('transport-chip').textContent === "
      "'Session ended'"));
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "document.querySelector('#turns tbody tr') !== "
                            "null"),
            true);

  EXPECT_TRUE(console.messages().empty()) << console.GetMessageAt(0u);
}

// Records a short session with a turn, a tool call and problems, so that
// every card has content.
void RecordSampleSession(TtcDebugSession& session) {
  session.OnTransportStateChanged(true);
  session.OnServerFrame(DebugSink::SessionStatus{
      .server_session_id = "srv-layout-0123456789abcdef0123456789abcdef"});
  const std::vector<int16_t> loud(1600, 3000);
  for (int i = 0; i < 5; ++i) {
    session.OnMicLevel(0.1f);
    session.OnClientFrame(DebugSink::AudioInput{.pcm = loud});
  }
  session.OnServerFrame(DebugSink::Transcript{
      .is_input = true,
      .text = "please open google.com and then find the weather"});
  const std::string args =
      R"({"url":"https://www.google.com/search?q=a-very-long-query-value"})";
  session.OnServerFrame(DebugSink::ToolCall{
      .call_id = "call-1", .name = "navigate", .arguments_json = args});
  session.OnToolDispatched("call-1", "navigate", args);
  session.OnToolTarget("call-1",
                       TtcDebugSession::TabSnapshot{
                           .tab_id = 3,
                           .url = "https://example.com/a/rather/long/path",
                           .title = "Example page with a long title",
                           .visible = false,
                           .active_in_window = false},
                       /*verifying=*/true);
  session.OnToolFailed("call-1", "kTriggeredNavigationBlocked", "blocked",
                       std::nullopt);
  session.OnServerFrame(DebugSink::TurnComplete());
}

// The mouse wheel scrolls the page; the timeline is zoomed and panned with
// its buttons.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, TimelineZoomsWithButtonsOnly) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  RecordSampleSession(*session);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  // The session has arrived once its transcript is shown.
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(), "document.querySelector('#transcript .line') !== null"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const label = () => document.getElementById('zoom-label').textContent;
    const results = [label()];
    const wheel = new WheelEvent(
        'wheel', {deltaY: 120, bubbles: true, cancelable: true});
    document.getElementById('timeline').dispatchEvent(wheel);
    results.push(wheel.defaultPrevented, label());
    document.getElementById('zoom-in').click();
    results.push(label());
    document.getElementById('zoom-out').click();
    document.getElementById('zoom-out').click();
    results.push(label());
    // A short live session fits in the view: nothing to pan to.
    results.push(document.getElementById('pan-left').disabled,
                 document.getElementById('pan-right').disabled);
    // Fit shows the whole (short) session: a span of a few seconds, with
    // nothing to pan to.
    document.getElementById('zoom-fit').click();
    results.push(/^\d+(\.\d)? s$/.test(label()) && label() !== '45 s',
                 document.getElementById('pan-left').disabled,
                 document.getElementById('pan-right').disabled);
    return results.join(',');
  })())"),
            "30 s,false,30 s,20 s,45 s,true,true,true,true,true");
  service->EndSession(session);
}

// Panning, the scrollbar and the axis stay within the session: the view
// never starts before 0:00 or ends after the session.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, TimelineStaysWithinSession) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  service->SetTickClockForTesting(&clock_);
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  session->OnTransportStateChanged(true);
  clock_.Advance(base::Seconds(120));
  session->OnMicLevel(0.1f);
  service->EndSession(session);
  // Time goes on after the end; the page still shows the session as it ended.
  clock_.Advance(base::Seconds(600));
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('transport-chip').textContent === "
      "'Session ended'"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((async () => {
    const $ = id => document.getElementById(id);
    const frame = () => new Promise(r => requestAnimationFrame(r));
    const bar = $('timeline-scrollbar');
    const view = () => [Number(bar.getAttribute('aria-valuenow')),
                        Number(bar.getAttribute('aria-valuemax'))];
    const results = [];
    // An ended session shows its end: nothing later to pan to.
    await frame();
    let [now, max] = view();
    results.push(now === max && max === 90000, $('pan-right').disabled);
    // Panning earlier stops at 0:00.
    for (let i = 0; i < 10 && !$('pan-left').disabled; ++i) {
      $('pan-left').click();
    }
    await frame();
    [now, max] = view();
    results.push(now, $('pan-left').disabled, $('pan-right').disabled);
    // Clicking the track right of the thumb pages later.
    const rect = bar.getBoundingClientRect();
    bar.dispatchEvent(new PointerEvent('pointerdown', {
      bubbles: true, button: 0, clientX: rect.right - 2,
      clientY: rect.top + rect.height / 2}));
    await frame();
    [now, max] = view();
    results.push(now);
    // The End key goes back to the end.
    bar.dispatchEvent(new KeyboardEvent('keydown', {key: 'End', bubbles: true}));
    await frame();
    [now, max] = view();
    results.push(now === max, $('pan-right').disabled);
    return results.join(',');
  })())"),
            "true,true,0,true,false,30000,true,true");
}

// No card spills out of its box, from wide desktop windows down to phone
// widths. Wide tables scroll inside their card instead. Checks overflow and
// computed styles rather than pixel sizes, which depend on fonts and DPI.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, LayoutFitsNarrowPages) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  RecordSampleSession(*session);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(web_contents(), R"(
      document.querySelector('#turns tbody tr') !== null &&
      document.querySelector('#tool-calls tbody tr') !== null)"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((async () => {
    const frame = () => new Promise(r => requestAnimationFrame(r));
    const page = document.getElementById('page');
    const columns = document.querySelector('.columns');
    const problems = [];
    // Show a tool call's details, which span the shown columns.
    document.querySelector('#tool-calls tr.summary').click();
    const toolCalls = document.getElementById('tool-calls');
    for (const width of [1400, 1000, 820, 600, 400]) {
      page.style.width = `${width}px`;
      await frame();
      await frame();
      for (const card of document.querySelectorAll('.card')) {
        if (card.scrollWidth > card.clientWidth + 1) {
          problems.push(`${width}: #${card.id || card.className} overflows ` +
                        `(${card.scrollWidth} > ${card.clientWidth})`);
        }
      }
      // Cells stay on one line (columns are never squeezed into wrapping).
      for (const cell of document.querySelectorAll(
               '#turns td, #tool-calls tr.summary td')) {
        if (getComputedStyle(cell).whiteSpace !== 'nowrap') {
          problems.push(`${width}: ${cell.closest('table').id} cells wrap`);
          break;
        }
      }
      // Every shown column has room for its header, so headers never run
      // into each other.
      for (const th of document.querySelectorAll('#turns th, #tool-calls th')) {
        if (th.getClientRects().length === 0) {
          continue;
        }
        if (th.clientWidth < 32 || th.scrollWidth > th.clientWidth + 1) {
          problems.push(`${width}: ${th.closest('table').id} column ` +
                        `"${th.textContent}" is too narrow ` +
                        `(${th.scrollWidth} > ${th.clientWidth})`);
        }
      }
      // The details row adds no columns: the last header ends at the table's
      // edge.
      const shown = [...toolCalls.querySelectorAll('th')].filter(
          th => th.getClientRects().length > 0);
      if (shown.at(-1).getBoundingClientRect().right <
          toolCalls.getBoundingClientRect().right - 1) {
        problems.push(`${width}: tool-calls has columns without a header`);
      }
      // Turns and Transcript sit side by side on wide pages only.
      const columnCount =
          getComputedStyle(columns).gridTemplateColumns.split(' ').length;
      if (width <= 1000 && columnCount !== 1) {
        problems.push(`${width}: turns and transcript not stacked`);
      }
      if (width >= 1400 && columnCount !== 2) {
        problems.push(`${width}: turns and transcript stacked`);
      }
    }
    return problems.join('\n') || 'ok';
  })())"),
            "ok");
  service->EndSession(session);
}

// Text before and after a tool call gets separate transcript lines, with the
// tool call in between, even when the same side speaks in the same turn. So
// does text before and after the end of a turn.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, TranscriptSeparatesTurns) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = true, .text = "Open google.com"});
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = false, .text = "Opening it now."});
  session->OnServerFrame(
      DebugSink::ToolCall{.call_id = "call-1",
                          .name = "navigate",
                          .arguments_json = R"({"url":"https://google.com"})"});
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = false, .text = "Done."});
  session->OnServerFrame(DebugSink::TurnComplete());
  session->OnServerFrame(
      DebugSink::Transcript{.is_input = false, .text = "Anything else?"});
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.querySelectorAll('#transcript .line').length >= 5"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const lines = () => [...document.querySelectorAll('#transcript .line')];
    return lines().map(line =>
        line.querySelector('.who').textContent + ': ' +
        line.lastElementChild.textContent.replace(/\s+/g, ' ').trim())
        .join('|');
  })())"),
            "You: Open google.com|"
            "TTC: Opening it now.|"
            R"(Tool call: navigate {"url":"https://google.com"} pending|)"
            "TTC: Done.|"
            "TTC: Anything else?");
  service->EndSession(session);
}

// Checkboxes are centered on their text, controls share one height, and card
// headers center their contents. Checks computed styles rather than pixel
// positions, which depend on fonts and DPI.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ControlsAreAligned) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  RecordSampleSession(*session);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(), "document.querySelector('#problems .problem') !== null"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    const controlHeight = getComputedStyle(document.documentElement)
                              .getPropertyValue('--control-height')
                              .trim();
    const problems = [];
    if (!controlHeight) {
      problems.push('--control-height is not set');
    }
    const describe = node =>
        node.id ? `#${node.id}` : `"${node.textContent.trim()}"`;
    for (const label of document.querySelectorAll('label')) {
      if (!label.querySelector('input[type=checkbox]')) {
        continue;
      }
      const style = getComputedStyle(label);
      if (!style.display.endsWith('flex') || style.alignItems !== 'center') {
        problems.push(`${describe(label)} doesn't center its checkbox`);
      }
      if (style.minHeight !== controlHeight) {
        problems.push(`${describe(label)} is ${style.minHeight} high`);
      }
    }
    for (const button of document.querySelectorAll(
             '.timeline-controls button, header button:not(.chip)')) {
      const style = getComputedStyle(button);
      if (style.minHeight !== controlHeight) {
        problems.push(`${describe(button)} is ${style.minHeight} high`);
      }
      if (style.alignItems !== 'center') {
        problems.push(`${describe(button)} doesn't center its contents`);
      }
    }
    for (const node of document.querySelectorAll(
             '.card-header, .timeline-controls')) {
      if (getComputedStyle(node).alignItems !== 'center') {
        problems.push(`${node.className} doesn't center its contents`);
      }
    }
    return problems.join('\n') || 'ok';
  })())"),
            "ok");
  EXPECT_EQ(RenderedHiddenElements(web_contents()), "");
  service->EndSession(session);
}

// A new error flashes the badge. The updates that follow render the header
// again, and must not cut the flash short.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, NewErrorFlashesBadge) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  // Only errors that arrive after the page has the session flash.
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(), "!document.getElementById('problems-badge').hidden"));
  session->OnError("boom");
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('problems-badge').textContent.includes("
      "'1 error')"));
  // The next update has the new transport state.
  session->OnTransportStateChanged(true);
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('transport-chip').textContent === "
      "'Connected'"));
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "document.getElementById('problems-badge')"
                            ".matches('.chip.error.flash')"),
            true);
  service->EndSession(session);
}

// A session that starts after the page opened replaces what the page shows.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, FollowsNewSessions) {
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* first = service->BeginSession(/*journal=*/nullptr);
  first->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-first"});
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('session-id').textContent.includes("
      "'srv-first')"));
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "[document.getElementById('empty-state').hidden, "
                            "document.getElementById('copy-session-id').hidden]"
                            ".join()"),
            "true,false");
  // With a session there is something to export.
  EXPECT_EQ(content::EvalJs(web_contents(),
                            "document.getElementById('export-json').disabled"),
            false);

  // Ending it and starting another reaches the page through OnSessionChanged().
  service->EndSession(first);
  TtcDebugSession* second = service->BeginSession(/*journal=*/nullptr);
  second->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-second"});
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(),
      "document.getElementById('session-id').textContent.includes("
      "'srv-second')"));
  EXPECT_EQ(
      content::EvalJs(web_contents(),
                      "document.getElementById('session-id').textContent"),
      "server session srv-second");
  service->EndSession(second);
}

// The Events list leaves out frequent events, can hide server frames, and
// highlights events that mean data was lost.
IN_PROC_BROWSER_TEST_F(TtcInternalsBrowserTest, ListsEvents) {
  TtcDebugToolsService* service = TtcDebugToolsService::Get(profile());
  TtcDebugSession* session = service->BeginSession(/*journal=*/nullptr);
  session->OnTransportStateChanged(true);
  session->OnMicLevel(0.1f);
  session->OnServerFrame(
      DebugSink::SessionStatus{.server_session_id = "srv-events"});
  session->OnFrameDropped();
  session->OnWarning("SpeakerMuted");
  // Raises an error problem, whose event is labelled "error: <title>".
  session->OnError("boom");
  ASSERT_TRUE(std::ranges::any_of(
      session->events(), [](const TtcDebugSession::TimelineEvent& event) {
        return event.kind == TtcDebugSession::EventKind::kMicLevel;
      }));

  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  ASSERT_TRUE(WaitForJsCondition(
      web_contents(), "document.querySelector('#events .error') !== null"));
  EXPECT_EQ(content::EvalJs(web_contents(), R"((() => {
    // Each line is "<time>  <kind> <label>".
    const lines = () => [...document.querySelectorAll('#events > div')];
    const kind = line => line.textContent.trim().split(/\s+/)[1];
    const kinds = () => lines().map(kind);
    const problems = [];
    if (kinds().includes('mic_level')) {
      problems.push('mic levels are listed');
    }
    if (!kinds().includes('server_frame')) {
      problems.push('server frames are not listed');
    }
    const dropped = lines().find(line => kind(line) === 'frame_dropped');
    if (!dropped) {
      problems.push('the dropped frame is not listed');
    } else if (!dropped.classList.contains('error')) {
      problems.push('the dropped frame is not highlighted');
    }
    const issue = lines().find(line => kind(line) === 'issue');
    if (!issue) {
      problems.push('the error problem is not listed');
    } else if (!issue.classList.contains('error')) {
      problems.push('the error problem is not highlighted');
    }
    const warning = lines().find(line => kind(line) === 'session_warning');
    if (!warning) {
      problems.push('the session warning is not listed');
    } else if (warning.className) {
      problems.push('the session warning is highlighted');
    }
    if (lines().some(line => kind(line) === 'server_frame' &&
                             line.classList.contains('error'))) {
      problems.push('a server frame is highlighted');
    }
    const checkbox = document.getElementById('show-frames');
    checkbox.click();
    if (kinds().includes('server_frame')) {
      problems.push('server frames are listed while hidden');
    }
    if (!kinds().includes('frame_dropped')) {
      problems.push('hiding server frames hides other events');
    }
    checkbox.click();
    if (!kinds().includes('server_frame')) {
      problems.push('server frames are not listed again');
    }
    return problems.join('\n') || 'ok';
  })())"),
            "ok");
  service->EndSession(session);
}

class TtcInternalsDisabledDebugPagesBrowserTest
    : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsDisabledDebugPagesBrowserTest() {
    feature_list_.InitWithFeatures({kTtc, kTtcDebugTools}, {});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

// Like every internal debugging page, chrome://ttc-internals needs internal
// debugging pages to be enabled in chrome://chrome-urls.
IN_PROC_BROWSER_TEST_F(TtcInternalsDisabledDebugPagesBrowserTest,
                       ShowsDisabledPage) {
  // Chrome shows its page for disabled internal debugging pages instead, but
  // keeps the URL.
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_FALSE(ShowsTtcInternals());

  EnableInternalDebugPages();
  ASSERT_TRUE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(ShowsTtcInternals());
}

class TtcInternalsFlagOffBrowserTest : public TtcInternalsBrowserTestBase {
 public:
  TtcInternalsFlagOffBrowserTest() {
    feature_list_.InitWithFeatures({kTtc}, {kTtcDebugTools});
  }

  void SetUpOnMainThread() override {
    TtcInternalsBrowserTestBase::SetUpOnMainThread();
    EnableInternalDebugPages();
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(TtcInternalsFlagOffBrowserTest, PageDoesNotExist) {
  EXPECT_FALSE(TtcDebugToolsService::Get(profile()));
  // chrome:// URLs without a registered, enabled WebUI show an error page.
  EXPECT_FALSE(content::NavigateToURL(web_contents(), GURL(kTtcInternalsURL)));
  EXPECT_TRUE(web_contents()->GetPrimaryMainFrame()->IsErrorDocument());
}

}  // namespace
}  // namespace ttc
