// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Include test fixture.
GEN_INCLUDE(['../testing/chromevox_e2e_test_base.js']);

/**
 * Test fixture for CaptionsHandler.
 */
ChromeVoxMV2CaptionsHandlerTest = class extends ChromeVoxE2ETest {
  getBrailleText() {
    return BrailleDisplayManager.instance.panStrategy_
        .getCurrentTextViewportContents();
  }

  advanceCaptions(steps) {
    for (let i = 0; i < steps; ++i) {
      CaptionsHandler.instance.next();
    }
  }
};

AX_TEST_F('ChromeVoxMV2CaptionsHandlerTest', 'Open', function() {
  let liveCaptionEnabledCount = 0;
  chrome.accessibilityPrivate.enableLiveCaption = () =>
      liveCaptionEnabledCount++;

  // Simulate the preference being false beforehand.
  SettingsManager.getBoolean = () => false;

  CaptionsHandler.open();
  assertEquals(1, liveCaptionEnabledCount);

  // Simulate the preference being true beforehand.
  SettingsManager.getBoolean = () => true;

  liveCaptionEnabledCount = 0;
  CaptionsHandler.open();
  assertEquals(0, liveCaptionEnabledCount);
});

AX_TEST_F('ChromeVoxMV2CaptionsHandlerTest', 'RangeObserver', async function() {
  const root =
      await this.runWithLoadedTree('<button>Hello</button><p>World</p>');
  const button = root.find({role: 'button'});
  const text = root.find({attributes: {name: 'World'}});

  assertTrue(Boolean(button));
  assertTrue(Boolean(text));

  // Case: Range changes when focus is in captions.
  CaptionsHandler.instance.onEnterCaptions_();
  assertTrue(CaptionsHandler.instance.inCaptions_);
  ChromeVoxRange.navigateTo(CursorRange.fromNode(text));
  assertFalse(CaptionsHandler.instance.inCaptions_);
});

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'NoAttributeChangedEvent',
    async function() {
      const desktop =
          await new Promise(resolve => this.runWithLoadedDesktop(resolve));

      let goCount = 0;
      Output.prototype.go = () => goCount++;

      CaptionsHandler.instance.inCaptions_ = true;
      ChromeVoxRange.instance.current_ = CursorRange.fromNode(desktop);

      const onAttributeChanged = () =>
          RangeAutomationHandler.instance.onAttributeChanged(
              new CustomAutomationEvent('name', desktop));

      onAttributeChanged();
      assertEquals(goCount, 0);
      onAttributeChanged();
      assertEquals(goCount, 0);
    });

AX_TEST_F('ChromeVoxMV2CaptionsHandlerTest', 'MergeLines', function() {
  // Use braille captions as a fake braille display.
  BrailleCaptionsBackground.setActive(true);

  let getBrailleText =
      function() {
    return BrailleDisplayManager.instance.panStrategy_
        .getCurrentTextViewportContents();
  }

  // Simulates the text on live caption bubble.
  let lines = ['line1'];

  // First line shows up automatically.
  CaptionsHandler.instance.mergeLines_(lines);
  assertEquals('line1', getBrailleText());

  // First line gets updated but braille display will not.
  lines[0] += [' word2'];
  CaptionsHandler.instance.mergeLines_(lines);
  assertEquals('line1', getBrailleText());

  // Pan right and the next part of the first line shows up.
  CaptionsHandler.instance.next();
  assertEquals(' word2', getBrailleText());

  // First line is added and a 2nd line is created. No braille output yet.
  lines[0] += [' word3'];
  lines.push('line2');
  CaptionsHandler.instance.mergeLines_(lines);
  assertEquals(' word2', getBrailleText());

  // Pan right. And new word shows up.
  CaptionsHandler.instance.next();
  assertEquals(' word3', getBrailleText());

  // Pan right. And output is moved the 2nd line.
  CaptionsHandler.instance.next();
  assertEquals('line2', getBrailleText());

  // Adding more lines to make buffer almost overflow. Braille output is not
  // changed.
  for (let i = lines.length; i <= CaptionsHandler.MAX_LINES; ++i) {
    lines.push('line' + i);
  }
  CaptionsHandler.instance.mergeLines_(lines);
  assertEquals('line2', getBrailleText());

  // Push over the limit. The next line shows up on braille when buffer is
  // overflown.
  lines.push('line101');
  lines.push('line102');
  CaptionsHandler.instance.mergeLines_(lines);
  assertEquals('line3', getBrailleText());

  // Dropping input lines as caption lines scroll away.
  lines.splice(0, 10);
  CaptionsHandler.instance.mergeLines_(lines);

  // Output and buffer is not affected since first line in `lines` is in buffer.
  assertEquals('line3', getBrailleText());
  CaptionsHandler.instance.next();
  assertEquals('line4', getBrailleText());

  // Reset buffer if first line in `lines` could not be found in the buffer.
  lines = ['complete new'];
  CaptionsHandler.instance.mergeLines_(lines);

  // Output is updated in this case.
  assertEquals('complete new', getBrailleText());
});

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesExceedsMaxLines', function() {
      BrailleCaptionsBackground.setActive(true);

      const lines = [];
      for (let i = 1; i <= CaptionsHandler.MAX_LINES; ++i) {
        lines.push('line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line1', this.getBrailleText());

      // Advance output past the oldest buffered lines.
      this.advanceCaptions(9);
      assertEquals('line10', this.getBrailleText());

      // Grow past MAX_LINES without removing old lines (as happens with
      // LiveCaptionScrollable). Output tracking must not reset.
      lines.push('line101');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line10', this.getBrailleText());

      lines[lines.length - 1] += ' word2';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line10', this.getBrailleText());

      for (let i = 102; i <= 105; ++i) {
        lines.push('line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line10', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('line11', this.getBrailleText());

      // Growing past the current output line's MAX_LINES window advances
      // cleanly to the oldest remaining line and keeps tracking subsequent
      // updates.
      for (let i = 106; i <= 112; ++i) {
        lines.push('line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line13', this.getBrailleText());

      this.advanceCaptions(7);
      assertEquals('line20', this.getBrailleText());
      lines.push('line113');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line20', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('line21', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesFrontTruncation', function() {
      BrailleCaptionsBackground.setActive(true);

      // Grow to 251 lines and simulate CommitPartialText() front truncation to
      // 250 lines. Tracking stays aligned on the current output line.
      const lines = [];
      for (let i = 1; i <= 251; ++i) {
        lines.push('line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line152', this.getBrailleText());

      this.advanceCaptions(8);
      assertEquals('line160', this.getBrailleText());
      lines.splice(0, 1);
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line160', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('line161', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesClearToEmpty', function() {
      BrailleCaptionsBackground.setActive(true);

      // Clearing from a 1-line buffer resets cleanly without throwing, and
      // navigation on an empty buffer is a safe no-op.
      CaptionsHandler.instance.mergeLines_(['single']);
      assertEquals('single', this.getBrailleText());
      CaptionsHandler.instance.mergeLines_([]);
      assertEquals(0, CaptionsHandler.instance.captionLines_.length);
      CaptionsHandler.instance.next();
      CaptionsHandler.instance.previous();
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesJoinMidStreamPastMaxLines',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Joining mid-stream from an empty buffer when captions already exceed
      // MAX_LINES starts at the oldest line in the trailing MAX_LINES window.
      const lines = [];
      for (let i = 1; i <= 120; ++i) {
        lines.push('fresh' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('fresh21', this.getBrailleText());

      // Partial-line start/end tracking is preserved when growing past
      // MAX_LINES.
      this.advanceCaptions(99);
      assertEquals('fresh120', this.getBrailleText());
      lines[lines.length - 1] += ' more';
      lines.push('fresh121');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('fresh120', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals(' more', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('fresh121', this.getBrailleText());

      CaptionsHandler.instance.mergeLines_(['complete new']);
      assertEquals('complete new', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesRepeatedLinesBelowMaxLines',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Repeated lines below MAX_LINES must not duplicate buffer contents or
      // disturb output tracking.
      let lines = [];
      for (let i = 1; i <= 50; ++i) {
        lines.push(i === 1 || i === 30 ? 'Okay.' : 'line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('Okay.', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('line2', this.getBrailleText());

      lines[lines.length - 1] += ' word2';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line2', this.getBrailleText());
      assertEquals(50, CaptionsHandler.instance.captionLines_.length);

      lines[lines.length - 1] += ' word3';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line2', this.getBrailleText());
      assertEquals(50, CaptionsHandler.instance.captionLines_.length);
      CaptionsHandler.instance.next();
      assertEquals('line3', this.getBrailleText());

      // A short non-scrollable window repeating an earlier 2-line phrase must
      // align at the end of history rather than truncating earlier lines.
      lines = ['Yes.', 'Okay.'];
      for (let i = 3; i <= 19; ++i) {
        lines.push('hist' + i);
      }
      lines.push('Yes.');
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(14);
      assertEquals('hist15', this.getBrailleText());
      CaptionsHandler.instance.mergeLines_(['Yes.', 'Okay.']);
      assertEquals('hist15', this.getBrailleText());
      assertEquals(21, CaptionsHandler.instance.captionLines_.length);

      // A short-buffer tie within MAX_TAIL_DIFF_LINES prefers the most recent
      // matching line rather than truncating back to the earlier match.
      CaptionsHandler.instance.mergeLines_(['a', 'Yes.', 'b', 'Yes.']);
      CaptionsHandler.instance.mergeLines_(['Yes.', 'Okay.']);
      assertEquals(5, CaptionsHandler.instance.captionLines_.length);
      assertEquals('a', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesRepeatedLinesPastMaxLines',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Repeated lines at the start of the MAX_LINES window must not cause
      // position drift or resets when growing past MAX_LINES.
      let lines = ['first'];
      for (let i = 2; i <= CaptionsHandler.MAX_LINES; ++i) {
        lines.push(i === 2 || i === 50 ? 'Yeah.' : 'u' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('first', this.getBrailleText());

      this.advanceCaptions(79);
      assertEquals('u80', this.getBrailleText());

      lines.push('u101');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('u80', this.getBrailleText());

      lines[lines.length - 1] += ' word2';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('u80', this.getBrailleText());

      lines[lines.length - 1] += ' word3';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('u80', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('u81', this.getBrailleText());

      // All-identical repeated lines growing past MAX_LINES prefer minimal
      // eviction instead of shifting out the active output line.
      lines = [];
      for (let i = 0; i < 150; ++i) {
        lines.push('[Music]');
      }
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(20);
      assertEquals(20, CaptionsHandler.instance.lastOutput_.lineIndex);
      lines.push('hello');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals(19, CaptionsHandler.instance.lastOutput_.lineIndex);
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesUnrelatedStreamResets',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Unrelated streams sharing a line in the middle must reset tracking
      // instead of falsely aligning.
      let lines = [];
      for (let i = 0; i < 50; ++i) {
        lines.push(i === 10 ? 'Okay.' : 'vidA' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(5);
      assertEquals('vidA5', this.getBrailleText());

      const vidB = ['Okay.'];
      for (let i = 2; i <= 50; ++i) {
        vidB.push('vidB' + i);
      }
      CaptionsHandler.instance.mergeLines_(vidB);
      assertEquals('Okay.', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('vidB2', this.getBrailleText());

      // Unrelated >MAX_LINES stream containing 2 matching lines from an evicted
      // buffer must reset cleanly rather than falsely aligning.
      lines = ['first'];
      for (let i = 2; i <= CaptionsHandler.MAX_LINES + 1; ++i) {
        lines.push(i === 2 || i === 50 ? 'Yeah.' : 'u' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(78);
      assertEquals('u80', this.getBrailleText());

      const vidC = [];
      for (let i = 1; i <= 120; ++i) {
        if (i === 30) {
          vidC.push('Yeah.');
        } else if (i === 31) {
          vidC.push('u3');
        } else {
          vidC.push('vidC' + i);
        }
      }
      CaptionsHandler.instance.mergeLines_(vidC);
      assertEquals('vidC21', this.getBrailleText());

      // Resetting an evicted buffer clears `hasEvicted_`, so a subsequent
      // unrelated stream whose overlap starts at curStart >= 1 still resets.
      CaptionsHandler.instance.mergeLines_(['Yes.', 'Okay.', 'partial']);
      assertEquals('Yes.', this.getBrailleText());
      CaptionsHandler.instance.mergeLines_(['intro', 'Yes.', 'Okay.', 'next']);
      assertEquals('intro', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesPartialTextContraction',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Partial-text contraction above MAX_LINES (105 -> 104 lines) must not
      // reset tracking even though older lines were already evicted.
      let lines = [];
      for (let i = 1; i <= 105; ++i) {
        lines.push('line' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(5);
      assertEquals('line11', this.getBrailleText());

      lines.pop();
      lines[lines.length - 1] = 'line104 revised';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line11', this.getBrailleText());
      assertEquals(99, CaptionsHandler.instance.captionLines_.length);
      CaptionsHandler.instance.next();
      assertEquals('line12', this.getBrailleText());
      CaptionsHandler.instance.previous();
      assertEquals('line11', this.getBrailleText());

      lines.push('line105');
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('line11', this.getBrailleText());
      assertEquals(100, CaptionsHandler.instance.captionLines_.length);

      // Contracting from 101 lines back to 100 lines keeps tracking aligned.
      lines = ['first'];
      for (let i = 2; i <= CaptionsHandler.MAX_LINES + 1; ++i) {
        lines.push('c' + i);
      }
      CaptionsHandler.instance.mergeLines_(lines);
      this.advanceCaptions(79);
      assertEquals('c81', this.getBrailleText());

      lines.pop();
      lines[lines.length - 1] = 'c100 revised';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('c81', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('c82', this.getBrailleText());

      // Contracting past the currently displayed last line clamps output to the
      // new last line without throwing on subsequent navigation.
      this.advanceCaptions(18);
      assertEquals('c100 revised', this.getBrailleText());

      lines.pop();
      lines[lines.length - 1] = 'c99 revised';
      CaptionsHandler.instance.mergeLines_(lines);
      assertEquals('c99 revised', this.getBrailleText());

      CaptionsHandler.instance.next();
      assertEquals('c99 revised', this.getBrailleText());
      CaptionsHandler.instance.previous();
      assertEquals('c98', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesActiveLineShrinksInPlace',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Active line shrinking in-place clamps lastOutput_.end so subsequent
      // growth is reachable via next(), and re-outputs if start >= length.
      CaptionsHandler.instance.mergeLines_(
          ['base', 'this is a long partial caption']);
      CaptionsHandler.instance.next();
      assertEquals('this is a long partial caption', this.getBrailleText());

      CaptionsHandler.instance.mergeLines_(['base', 'this is short']);
      CaptionsHandler.instance.mergeLines_(['base', 'this is short and new']);
      CaptionsHandler.instance.next();
      assertEquals(' and new', this.getBrailleText());

      // Now lastOutput_.start is 13; shrinking below 13 re-outputs the line.
      CaptionsHandler.instance.mergeLines_(['base', 'tiny']);
      assertEquals('tiny', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'MergeLinesLongPartialRewrap',
    function() {
      BrailleCaptionsBackground.setActive(true);

      // Non-scrollable mode: 8 committed lines followed by a 6-line partial
      // utterance that re-wraps must preserve reading position.
      const base = [];
      for (let i = 1; i <= 8; ++i) {
        base.push('committed' + i);
      }
      const partialA = [];
      const partialB = [];
      for (let i = 1; i <= 6; ++i) {
        partialA.push('partialA' + i);
        partialB.push('partialB' + i);
      }
      CaptionsHandler.instance.mergeLines_([...base, ...partialA]);
      this.advanceCaptions(3);
      assertEquals('committed4', this.getBrailleText());

      CaptionsHandler.instance.mergeLines_([...base, ...partialB]);
      assertEquals('committed4', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('committed5', this.getBrailleText());

      // Scrollable mode (>MAX_LINES): 110 committed lines + 6-line partial
      // re-wrap must not jump back to the oldest buffered line.
      const scrollable = [];
      for (let i = 1; i <= 110; ++i) {
        scrollable.push('scroll' + i);
      }
      CaptionsHandler.instance.mergeLines_([...scrollable, ...partialA]);
      assertEquals('scroll17', this.getBrailleText());
      this.advanceCaptions(30);
      assertEquals('scroll47', this.getBrailleText());

      CaptionsHandler.instance.mergeLines_([...scrollable, ...partialB]);
      assertEquals('scroll47', this.getBrailleText());
      CaptionsHandler.instance.next();
      assertEquals('scroll48', this.getBrailleText());
    });

AX_TEST_F(
    'ChromeVoxMV2CaptionsHandlerTest', 'CoalescesLabelUpdates',
    async function() {
      BrailleCaptionsBackground.setActive(true);

      let childrenGetterCalls = 0;
      let currentNames = ['line1', 'line2'];
      const listeners = {};
      const fakeLabel = {
        get children() {
          childrenGetterCalls++;
          return currentNames.map(name => ({name}));
        },
        addEventListener(type, listener) {
          listeners[type] = listener;
        },
        removeEventListener(type, listener) {
          if (listeners[type] === listener) {
            delete listeners[type];
          }
        },
      };

      CaptionsHandler.instance.startObserveCaptions_(fakeLabel);
      assertEquals('line1', this.getBrailleText());
      // Hoisted getter reads `children` once per updateCaptions_() call.
      assertEquals(1, childrenGetterCalls);

      // Burst of 50 TEXT_CHANGED/CHILDREN_CHANGED events coalesces into a
      // single updateCaptions_() call.
      childrenGetterCalls = 0;
      currentNames = ['line1', 'line2', 'line3'];
      for (let i = 0; i < 25; ++i) {
        listeners[chrome.automation.EventType.TEXT_CHANGED]();
        listeners[chrome.automation.EventType.CHILDREN_CHANGED]();
      }
      await new Promise(resolve => setTimeout(resolve, 0));
      assertEquals(1, childrenGetterCalls);
      assertEquals(3, CaptionsHandler.instance.captionLines_.length);

      // A second burst firing only CHILDREN_CHANGED still schedules and runs
      // (verifying `pendingUpdateTimerId_` was cleared and standalone
      // CHILDREN_CHANGED handling works).
      childrenGetterCalls = 0;
      currentNames = ['line1', 'line2', 'line3', 'line4'];
      for (let i = 0; i < 10; ++i) {
        listeners[chrome.automation.EventType.CHILDREN_CHANGED]();
      }
      await new Promise(resolve => setTimeout(resolve, 0));
      assertEquals(1, childrenGetterCalls);
      assertEquals(4, CaptionsHandler.instance.captionLines_.length);

      // Navigating via next() or previous() flushes a queued update
      // synchronously so Braille panning never reads stale lines.
      this.advanceCaptions(3);
      assertEquals('line4', this.getBrailleText());
      childrenGetterCalls = 0;
      currentNames = ['line1', 'line2', 'line3', 'line4 more'];
      listeners[chrome.automation.EventType.TEXT_CHANGED]();
      CaptionsHandler.instance.next();
      assertEquals(1, childrenGetterCalls);
      assertEquals(' more', this.getBrailleText());
      await new Promise(resolve => setTimeout(resolve, 0));
      assertEquals(1, childrenGetterCalls);

      childrenGetterCalls = 0;
      currentNames = ['line1', 'line2', 'line3', 'line4 more', 'line5'];
      listeners[chrome.automation.EventType.CHILDREN_CHANGED]();
      CaptionsHandler.instance.previous();
      assertEquals(1, childrenGetterCalls);
      assertEquals(5, CaptionsHandler.instance.captionLines_.length);
      assertEquals('line4 more', this.getBrailleText());
      await new Promise(resolve => setTimeout(resolve, 0));
      assertEquals(1, childrenGetterCalls);

      // Stopping observation removes both listeners with matching identity and
      // cancels any queued timer even if observation restarts before the tick.
      listeners[chrome.automation.EventType.TEXT_CHANGED]();
      CaptionsHandler.instance.stopObserveCaptions_();
      assertEquals(0, Object.keys(listeners).length);
      assertEquals(0, CaptionsHandler.instance.captionLines_.length);

      CaptionsHandler.instance.startObserveCaptions_(fakeLabel);
      childrenGetterCalls = 0;
      await new Promise(resolve => setTimeout(resolve, 0));
      assertEquals(0, childrenGetterCalls);

      CaptionsHandler.instance.stopObserveCaptions_();
      assertEquals(0, Object.keys(listeners).length);
    });
