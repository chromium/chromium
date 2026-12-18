// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {AppElement, ContentController, ContentPosition, SelectionController, SpeechController} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {calculateTextBounds, ContentPositionSource, ContentType, LetterSpacing, LineFocusController, LineFocusMovement, LineFocusStyle, LineSpacing, ReadAloudNode, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertLT, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished, whenCheck} from 'chrome-untrusted://webui-test/test_util.js';

import {applyContainerStyles, createWordSegment, emitEvent, getLineFocusPadding, setupAppTestEnvironment} from './common.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('AppLineFocus', () => {
  let app: AppElement;
  let contentController: ContentController;
  let selectionController: SelectionController;
  let speechController: SpeechController;
  let visualBrowserProxy: TestVisualBrowserProxy;

  setup(async () => {
    const result = await setupAppTestEnvironment();
    app = result.app;
    contentController = result.contentController;
    selectionController = result.selectionController;
    speechController = result.speechController;
    visualBrowserProxy = result.visualBrowserProxy;
  });

  teardown(() => {
    document.body.style.height = '';
    app.style.height = '';
  });

  async function setupScrollableStaticLineFocus(
      lines: string[], style: LineFocusStyle = LineFocusStyle.UNDERLINE):
      Promise<HTMLParagraphElement> {
    document.body.style.height = '400px';
    app.style.height = '400px';
    const paragraph = document.createElement('p');
    applyContainerStyles(paragraph);
    // These tests expect 30px lines, e.g. the scrollTop of 20 they wait for.
    paragraph.style.lineHeight = '30px';
    paragraph.textContent = lines.join('\n');
    app.$.container.replaceChildren(paragraph);
    contentController.setState(ContentType.HAS_CONTENT);
    await microtasksFinished();

    emitEvent(app, ToolbarEvent.LINE_FOCUS_STYLE, {detail: {data: style}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.STATIC}});
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    await microtasksFinished();
    return paragraph;
  }

  // Shows a paragraph of content to put the text cursor in.
  async function setUpCaretParagraph(): Promise<HTMLParagraphElement> {
    const paragraph = document.createElement('p');
    paragraph.textContent = 'Hakuna matata';
    app.$.container.replaceChildren(paragraph);
    contentController.setState(ContentType.HAS_CONTENT);
    await microtasksFinished();
    return paragraph;
  }

  test('connected callback adds line focus mouse listener', async () => {
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.CURSOR}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    let mouseMoveInToolbar = false;
    let mouseMove = false;
    LineFocusController.getInstance().onMouseMove = () => {
      mouseMove = true;
    };
    LineFocusController.getInstance().onMouseMoveInToolbar = () => {
      mouseMoveInToolbar = true;
    };

    app.$.containerScroller.dispatchEvent(
        new MouseEvent('mousemove', {clientY: 10}));

    assertTrue(mouseMove);
    assertFalse(mouseMoveInToolbar);
  });

  test('new content updates padding for line focus', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
        {detail: {data: LineFocusMovement.STATIC}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();
    assertEquals(0, getLineFocusPadding(app));

    app.updateContent();
    await whenCheck(app.$.container, () => getLineFocusPadding(app) !== 0);

    assertLT(0, getLineFocusPadding(app));
  });

  test(
      'new content does not update padding for line focus with line focus off',
      async () => {
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.STATIC}});
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
        await microtasksFinished();
        assertEquals(0, getLineFocusPadding(app));

        app.updateContent();
        await microtasksFinished();

        assertEquals(0, getLineFocusPadding(app));
      });

  test('line focus only shows on content', async () => {
    contentController.setState(ContentType.NO_CONTENT);
    await microtasksFinished();
    assertTrue(app.$.lineFocus.hasAttribute('hidden'));

    contentController.setState(ContentType.LOADING);
    await microtasksFinished();
    assertTrue(app.$.lineFocus.hasAttribute('hidden'));

    contentController.setState(ContentType.HAS_CONTENT);
    await microtasksFinished();
    assertFalse(app.$.lineFocus.hasAttribute('hidden'));
  });

  test(
      'onContentStateChange updates line focus style when enabled and ' +
          'has content',
      async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        await microtasksFinished();

        contentController.setState(ContentType.HAS_CONTENT);
        await microtasksFinished();

        assertEquals(
            'block', app.style.getPropertyValue('--line-focus-display'));
      });

  test(
      'onContentStateChange disables line focus style when no content',
      async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        await microtasksFinished();

        contentController.setState(ContentType.NO_CONTENT);
        await microtasksFinished();

        assertEquals(
            'none', app.style.getPropertyValue('--line-focus-display'));
      });

  test('onContentStateChange line focus showing if has content', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();

    contentController.setState(ContentType.HAS_CONTENT);
    await microtasksFinished();

    assertTrue(app.$.toolbar.isLineFocusShowing);
  });

  test(
      'onContentStateChange line focus not showing if off but has content',
      async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
        await microtasksFinished();

        contentController.setState(ContentType.HAS_CONTENT);
        await microtasksFinished();

        assertFalse(app.$.toolbar.isLineFocusShowing);
      });

  test(
      'onContentStateChange line focus not showing if no content', async () => {
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        await microtasksFinished();

        contentController.setState(ContentType.NO_CONTENT);
        await microtasksFinished();

        assertFalse(app.$.toolbar.isLineFocusShowing);
      });

  test('showLoading marks line focus showing if enabled', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    emitEvent(
        app, ToolbarEvent.LINE_FOCUS_STYLE,
        {detail: {data: LineFocusStyle.UNDERLINE}});
    await microtasksFinished();

    app.showLoading();
    await microtasksFinished();

    assertTrue(app.$.toolbar.isLineFocusShowing);
  });

  test('showLoading does not mark line focus showing if disabled', async () => {
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
    await microtasksFinished();

    app.showLoading();
    await microtasksFinished();

    assertFalse(app.$.toolbar.isLineFocusShowing);
  });

  test('container scroll notifies line focus of scroll', () => {
    let scrolled = false;
    let textLocationsChanged = false;
    LineFocusController.getInstance().onScroll = () => {
      scrolled = true;
    };
    LineFocusController.getInstance().onTextLocationsChange = () => {
      textLocationsChanged = true;
    };

    app.$.containerScroller.dispatchEvent(new Event('scroll'));

    assertTrue(scrolled);
    assertFalse(textLocationsChanged);
  });

  test('selection change notifies line focus of the text cursor', async () => {
    const paragraph = await setUpCaretParagraph();
    emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
    visualBrowserProxy.caretBrowsingEnabled = true;
    let caretRect: DOMRect|null = null;
    LineFocusController.getInstance().onCaretChange = (rect: DOMRect|null) => {
      caretRect = rect;
    };

    document.getSelection()!.collapse(paragraph.firstChild, 2);
    document.dispatchEvent(new Event('selectionchange'));

    assertTrue(!!caretRect);
  });

  test(
      'selection change ignores text cursor when line focus is off',
      async () => {
        const paragraph = await setUpCaretParagraph();
        visualBrowserProxy.caretBrowsingEnabled = true;
        let called = false;
        LineFocusController.getInstance().onCaretChange = () => {
          called = true;
        };

        document.getSelection()!.collapse(paragraph.firstChild, 2);
        document.dispatchEvent(new Event('selectionchange'));

        assertFalse(called);
      });

  test(
      'selection change ignores text cursor when caret browsing is off',
      async () => {
        const paragraph = await setUpCaretParagraph();
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        visualBrowserProxy.caretBrowsingEnabled = false;
        let called = false;
        LineFocusController.getInstance().onCaretChange = () => {
          called = true;
        };

        document.getSelection()!.collapse(paragraph.firstChild, 2);
        document.dispatchEvent(new Event('selectionchange'));

        assertFalse(called);
      });

  test('onNeedScrollForLineFocus scrolls', () => {
    const startingScrollTop = app.$.containerScroller.scrollTop;
    let scrollTo = 0;
    app.$.containerScroller.scrollTo = (options) => {
      scrollTo = (options as ScrollToOptions).top ?? 0;
    };

    const scrollDiff = 30;
    app.onNeedScrollForLineFocus(scrollDiff);

    assertEquals(startingScrollTop + scrollDiff, scrollTo);
  });

  test(
      'switching from static to cursor at top keeps first line focused',
      async () => {
        await setupScrollableStaticLineFocus(
            Array.from({length: 30}, (_, i) => `Line ${i}`),
            LineFocusStyle.SMALL_WINDOW);
        if (app.$.containerScroller.scrollTop !== 20) {
          const setupScrollEnd =
              eventToPromise('scrollend', app.$.containerScroller);
          app.$.containerScroller.scrollTop = 20;
          await setupScrollEnd;
        }

        assertLT(0, getLineFocusPadding(app));
        const staticY = Number.parseFloat(
            app.$.lineFocus.style.getPropertyValue('--line-focus-y'));

        const cursorScrollEnd =
            eventToPromise('scrollend', app.$.containerScroller);
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.CURSOR}});
        // The mouse is over the toolbar when switching modes from the menu.
        app.$.toolbar.dispatchEvent(
            new MouseEvent('mousemove', {clientY: 250}));
        await cursorScrollEnd;
        await microtasksFinished();

        assertEquals(0, getLineFocusPadding(app));
        const cursorY = Number.parseFloat(
            app.$.lineFocus.style.getPropertyValue('--line-focus-y'));
        const firstLineTop =
            calculateTextBounds(
                app.$.container, app.$.appFlexParent.clientHeight)
                .bounds[0]!.top;
        assertLT(cursorY, staticY);
        assertEquals(firstLineTop, cursorY);
      });

  suite('deferred hit testing', () => {
    let originalCaretPositionFromPoint: typeof document.caretPositionFromPoint;
    let caretCalls: number;
    let caretY: number|null;
    let caretPosition: CaretPosition|null;

    setup(async () => {
      originalCaretPositionFromPoint = document.caretPositionFromPoint;
      caretCalls = 0;
      caretY = null;
      caretPosition = null;
      document.caretPositionFromPoint = (x, y, options) => {
        caretCalls++;
        caretY = y;
        caretPosition =
            originalCaretPositionFromPoint.call(document, x, y, options);
        return caretPosition;
      };

      emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
      emitEvent(
          app, ToolbarEvent.LINE_FOCUS_STYLE,
          {detail: {data: LineFocusStyle.UNDERLINE}});
      await microtasksFinished();
    });

    teardown(() => {
      document.caretPositionFromPoint = originalCaretPositionFromPoint;
    });

    test(
        'mouse move updates styles but defers hit testing until play',
        async () => {
          let onLineFocusChangeCalls = 0;
          let onLineFocusPosition: CaretPosition|null = null;
          const originalOnLineFocusChange =
              speechController.onLineFocusChange.bind(speechController);
          speechController.onLineFocusChange =
              (position: CaretPosition|null) => {
                onLineFocusChangeCalls++;
                onLineFocusPosition = position;
                originalOnLineFocusChange(position);
              };

          app.onLineFocusContentPositionChange(10, 20, 50);

          assertEquals(
              '10px', app.$.lineFocus.style.getPropertyValue('--line-focus-y'));
          assertEquals(
              '20px',
              app.$.lineFocus.style.getPropertyValue('--line-focus-height'));
          assertEquals(0, caretCalls);
          assertEquals(0, onLineFocusChangeCalls);

          emitEvent(app, ToolbarEvent.PLAY_PAUSE);
          await microtasksFinished();

          assertEquals(1, caretCalls);
          assertEquals(50, caretY);
          assertEquals(1, onLineFocusChangeCalls);
          assertEquals(caretPosition, onLineFocusPosition);

          // Subsequent play toggles do not re-query caret position since the
          // pending focal point was already consumed.
          emitEvent(app, ToolbarEvent.PLAY_PAUSE);
          await microtasksFinished();
          assertEquals(1, caretCalls);
        });

    test('keydown play shortcut hit-tests pending position', async () => {
      app.onLineFocusContentPositionChange(10, 20, 85);
      assertEquals(0, caretCalls);

      document.dispatchEvent(new KeyboardEvent('keydown', {key: 'k'}));
      await microtasksFinished();

      assertEquals(1, caretCalls);
      assertEquals(85, caretY);
    });

    test('visual move updates pending hit test', async () => {
      app.onLineFocusContentPositionChange(10, 20, 50);
      // E.g. a font size change recenters the snapped line.
      app.onLineFocusVisualPositionChange(40, 20, 80);

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(1, caretCalls);
      assertEquals(80, caretY);
    });

    test(
        'non-empty selection after line focus clears pending hit test',
        async () => {
          contentController.setState(ContentType.HAS_CONTENT);
          await microtasksFinished();

          app.onLineFocusContentPositionChange(10, 20, 50);
          assertEquals(0, caretCalls);

          // Simulate a non-empty selection change.
          selectionController.hasSelection = () => true;
          selectionController.getCurrentSelectionStart =
              (): ContentPosition => {
                return {
                  node: document.body,
                  offset: 2,
                  source: ContentPositionSource.SELECTION,
                };
              };

          document.dispatchEvent(new Event('selectionchange'));
          await microtasksFinished();

          // Play starts from the selection, so the older line focus point is
          // dropped without a hit test.
          emitEvent(app, ToolbarEvent.PLAY_PAUSE);
          await microtasksFinished();

          assertEquals(0, caretCalls);
        });

    test(
        'empty selection after line focus does not clear pending hit test',
        async () => {
          contentController.setState(ContentType.HAS_CONTENT);
          await microtasksFinished();

          app.onLineFocusContentPositionChange(10, 20, 50);
          assertEquals(0, caretCalls);

          // Simulate a collapsed/empty selection change.
          selectionController.hasSelection = () => false;

          document.dispatchEvent(new Event('selectionchange'));
          await microtasksFinished();

          // Play still hit-tests the pending line focus position.
          emitEvent(app, ToolbarEvent.PLAY_PAUSE);
          await microtasksFinished();

          assertEquals(1, caretCalls);
        });

    test('line focus move after selection is hit-tested on play', async () => {
      contentController.setState(ContentType.HAS_CONTENT);
      await microtasksFinished();

      selectionController.hasSelection = () => true;
      selectionController.getCurrentSelectionStart = (): ContentPosition => {
        return {
          node: document.body,
          offset: 2,
          source: ContentPositionSource.SELECTION,
        };
      };
      document.dispatchEvent(new Event('selectionchange'));
      await microtasksFinished();

      // E.g. the panel scrolls to a selection made on the main page.
      app.onLineFocusContentPositionChange(10, 20, 50);
      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(1, caretCalls);
      assertEquals(50, caretY);
    });

    test('manual scroll defers hit testing until play', async () => {
      document.body.style.height = '400px';
      app.style.height = '400px';
      const paragraph = document.createElement('p');
      paragraph.style.whiteSpace = 'pre';
      paragraph.style.lineHeight = '30px';
      paragraph.textContent =
          Array.from({length: 30}, (_, i) => `Line ${i}`).join('\n');
      app.$.container.replaceChildren(paragraph);
      contentController.setState(ContentType.HAS_CONTENT);
      emitEvent(
          app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
          {detail: {data: LineFocusMovement.STATIC}});
      await microtasksFinished();

      const scrollEnd = eventToPromise('scrollend', app.$.containerScroller);
      app.$.containerScroller.scrollTop += 100;
      await scrollEnd;
      await microtasksFinished();
      assertEquals(0, caretCalls);

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();
      assertEquals(1, caretCalls);
    });

    test('settings changes do not hit test', async () => {
      emitEvent(app, ToolbarEvent.FONT_SIZE, {detail: {data: true}});
      emitEvent(
          app, ToolbarEvent.LINE_SPACING,
          {detail: {data: LineSpacing.kVeryLoose}});
      emitEvent(
          app, ToolbarEvent.LETTER_SPACING,
          {detail: {data: LetterSpacing.kVeryWide}});
      await microtasksFinished();

      assertEquals(0, caretCalls);
    });

    test(
        'visual move without a pending position does not hit test',
        async () => {
          // Drop the position set when line focus was turned on, e.g. after
          // pausing speech.
          speechController.onLineFocusChange(null);

          // E.g. a settings change recenters the focus window.
          app.onLineFocusVisualPositionChange(40, 20, 80);
          emitEvent(app, ToolbarEvent.PLAY_PAUSE);
          await microtasksFinished();

          assertEquals(0, caretCalls);
        });

    test('disabling line focus clears pending hit test', async () => {
      app.onLineFocusContentPositionChange(10, 20, 50);
      assertEquals(0, caretCalls);

      emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: false}});
      await microtasksFinished();

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(0, caretCalls);
    });

    test('showLoading clears pending hit test', async () => {
      app.onLineFocusContentPositionChange(10, 20, 50);
      assertEquals(0, caretCalls);

      app.showLoading();
      await microtasksFinished();

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(0, caretCalls);
    });

    test('pausing active speech does not perform hit test', async () => {
      app.onLineFocusContentPositionChange(10, 20, 50);
      speechController.isSpeechActive = () => true;

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(0, caretCalls);
    });
  });

  test(
      'switching from static to cursor on single line title focuses title',
      async () => {
        document.body.style.height = '400px';
        app.style.height = '400px';
        const heading = document.createElement('h1');
        heading.style.whiteSpace = 'pre';
        heading.textContent = 'Single line title';
        app.$.container.replaceChildren(heading);
        contentController.setState(ContentType.HAS_CONTENT);
        await microtasksFinished();

        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_STYLE,
            {detail: {data: LineFocusStyle.UNDERLINE}});
        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.STATIC}});
        emitEvent(app, ToolbarEvent.LINE_FOCUS_TOGGLE, {detail: {data: true}});
        await microtasksFinished();
        app.$.containerScroller.scrollTop =
            app.$.containerScroller.scrollHeight;

        emitEvent(
            app, ToolbarEvent.LINE_FOCUS_MOVEMENT,
            {detail: {data: LineFocusMovement.CURSOR}});
        await microtasksFinished();

        assertEquals(0, getLineFocusPadding(app));
        const cursorY = Number.parseFloat(
            app.$.lineFocus.style.getPropertyValue('--line-focus-y'));
        const titleBottom =
            calculateTextBounds(
                app.$.container, app.$.appFlexParent.clientHeight)
                .bounds[0]!.bottom;
        assertLT(Math.abs(titleBottom - cursorY), 1);
      });

  test(
      'static line focus deduplicates in-flight speech scrolls before scrollend',
      async () => {
        const lines =
            Array.from({length: 30}, (_, i) => `Line ${i} first second`);
        const paragraph = await setupScrollableStaticLineFocus(lines);

        // Any value other than the current scrollTop works, so that scrollend
        // fires.
        const startingScrollTop =
            app.$.containerScroller.scrollTop === 20 ? 30 : 20;
        const setupScrollEnd =
            eventToPromise('scrollend', app.$.containerScroller);
        app.$.containerScroller.scrollTop = startingScrollTop;
        await setupScrollEnd;

        const node = ReadAloudNode.create(paragraph);
        const line10Word1 = createWordSegment(node, lines[10]!, 'first');
        const line10Word2 = createWordSegment(node, lines[10]!, 'second');
        const line11Word1 = createWordSegment(node, lines[11]!, 'first');

        const scrollToTops: number[] = [];
        app.$.containerScroller.scrollTo =
            (options?: ScrollToOptions|number) => {
              assertTrue(typeof options === 'object');
              assertTrue(options.top !== undefined);
              scrollToTops.push(options.top);
            };

        app.onWordBoundary(line10Word1);
        assertEquals(1, scrollToTops.length);

        // A second word on the same line before scrollend is deduplicated.
        app.onWordBoundary(line10Word2);
        assertEquals(1, scrollToTops.length);

        // After scrollend, speaking the next line advances normally.
        app.$.containerScroller.dispatchEvent(new Event('scrollend'));
        app.onWordBoundary(line11Word1);
        assertEquals(2, scrollToTops.length);
      });
});
