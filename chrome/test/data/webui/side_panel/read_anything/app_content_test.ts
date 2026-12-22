// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import {loadTimeData} from '//resources/js/load_time_data.js';
import type {AppElement, BlockSelectionHighlighter, ContentController, LineFocusController, NodeStore, SpeechController, SpEmptyStateElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {AppStyleUpdater, BLOCK_HIGHLIGHT_SHOWN_CLASS, BLOCK_SELECTION_HIGHLIGHT_NAME, ContentType, LineSpacing, ReadabilityImageClassifier, ReadAloudNode, ReadAnythingWebUiOwner, ToolbarEvent, TranslationState} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertGT, assertStringContains, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {microtasksFinished, whenCheck} from 'chrome-untrusted://webui-test/test_util.js';

import {emitEvent, setContent, setupAppTestEnvironment, setupBasicSpeech} from './common.js';
import type {TestContentBrowserProxy} from './test_content_browser_proxy.js';
import type {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';
import type {TestReadAloudModel} from './test_read_aloud_model.js';
import type {TestVisualBrowserProxy} from './test_visual_browser_proxy.js';

suite('AppContent', () => {
  let app: AppElement;
  let blockSelectionHighlighter: BlockSelectionHighlighter;
  let contentBrowserProxy: TestContentBrowserProxy;
  let contentController: ContentController;
  let lineFocusController: LineFocusController;
  let metrics: TestMetricsBrowserProxy;
  let emptyState: SpEmptyStateElement;
  let speechController: SpeechController;
  let nodeStore: NodeStore;
  let readAloudModel: TestReadAloudModel;
  let visualBrowserProxy: TestVisualBrowserProxy;

  setup(async () => {
    const result = await setupAppTestEnvironment();
    app = result.app;
    blockSelectionHighlighter = result.blockSelectionHighlighter;
    contentBrowserProxy = result.contentBrowserProxy;
    contentController = result.contentController;
    lineFocusController = result.lineFocusController;
    metrics = result.metrics;
    speechController = result.speechController;
    nodeStore = result.nodeStore;
    readAloudModel = result.readAloudModel;
    visualBrowserProxy = result.visualBrowserProxy;
    emptyState =
        app.shadowRoot.querySelector<SpEmptyStateElement>('sp-empty-state')!;
    setupBasicSpeech(result.speech);
    CSS.highlights.clear();
  });

  teardown(() => {
    CSS.highlights.clear();
  });

  // Highlights a block in the content the way SelectionController does when
  // translated text is selected.
  function highlightBlock() {
    contentBrowserProxy.translatePdfEnabled = true;
    const block = document.createElement('p');
    block.textContent = 'You think you know me';
    app.$.container.appendChild(block);
    blockSelectionHighlighter.highlight(
        {
          anchorNode: app.$.container,
          anchorOffset: 0,
          focusNode: app.$.container,
          focusOffset: 1,
        },
        app.$.container);
    assertTrue(CSS.highlights.has(BLOCK_SELECTION_HIGHLIGHT_NAME));
  }

  function assertNoBlockHighlight() {
    assertFalse(CSS.highlights.has(BLOCK_SELECTION_HIGHLIGHT_NAME));
    assertFalse(
        app.$.container.classList.contains(BLOCK_HIGHLIGHT_SHOWN_CLASS));
  }

  test('connected callback shows spinner', () => {
    const spinner = 'throbber';

    assertStringContains(emptyState.darkImagePath, spinner);
    assertStringContains(emptyState.imagePath, spinner);
  });

  test('showLoading shows spinner', async () => {
    const spinner = 'throbber';

    app.showLoading();
    await microtasksFinished();

    assertStringContains(emptyState.darkImagePath, spinner);
    assertStringContains(emptyState.imagePath, spinner);
  });

  test('showLoading event triggers showLoading', async () => {
    const spinner = 'throbber';

    contentBrowserProxy.showLoading.callListeners();
    await microtasksFinished();

    assertStringContains(emptyState.darkImagePath, spinner);
    assertStringContains(emptyState.imagePath, spinner);
  });

  test('showLoading clears read aloud state', () => {
    const node = setContent('My name is Regina George', readAloudModel);
    app.$.container.appendChild(node);
    emitEvent(app, ToolbarEvent.PLAY_PAUSE);
    assertTrue(speechController.isSpeechActive());

    app.showLoading();

    assertFalse(speechController.isSpeechActive());
    assertFalse(speechController.isPausedFromButton());
    assertFalse(speechController.isTemporaryPause());
  });

  test('selection on loading screen does nothing', async () => {
    const range = new Range();
    range.setStartBefore(emptyState);
    range.setEndAfter(emptyState);
    const selection = document.getSelection();
    assertTrue(!!selection);
    selection.removeAllRanges();

    app.showLoading();
    await microtasksFinished();
    selection.addRange(range);
    await microtasksFinished();

    assertEquals('', document.getSelection()?.toString());
  });

  test('no content shows empty state', async () => {
    const emptyPath = 'empty_state.svg';

    contentController.setState(ContentType.NO_CONTENT);
    await microtasksFinished();

    assertStringContains(emptyState.darkImagePath, emptyPath);
    assertStringContains(emptyState.imagePath, emptyPath);
  });

  suite('awaiting translation', () => {
    const spinner = 'throbber';

    function getEmptyStateContainer(): HTMLElement {
      return app.shadowRoot.querySelector<HTMLElement>(
          '#empty-state-container')!;
    }

    function assertContentHiddenForTranslation() {
      const containerParent = app.$.containerParent;
      assertTrue(containerParent.classList.contains('awaiting-translation'));
      assertTrue(containerParent.hasAttribute('inert'));
      // The content keeps its layout so it can be translated.
      assertFalse(containerParent.hidden);
      assertFalse(getEmptyStateContainer().hidden);
      assertStringContains(emptyState.imagePath, spinner);
      assertStringContains(emptyState.darkImagePath, spinner);
      assertEquals(ContentType.LOADING, contentController.getState().type);
    }

    function assertContentShown() {
      const containerParent = app.$.containerParent;
      assertFalse(containerParent.classList.contains('awaiting-translation'));
      assertFalse(containerParent.hasAttribute('inert'));
      assertFalse(containerParent.hidden);
      assertTrue(getEmptyStateContainer().hidden);
      assertEquals(ContentType.HAS_CONTENT, contentController.getState().type);
    }

    test('hides content behind loading screen while awaiting', async () => {
      contentController.setState(ContentType.HAS_CONTENT);
      await microtasksFinished();
      assertContentShown();

      contentBrowserProxy.translationState = TranslationState.AWAITING;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      await microtasksFinished();

      assertContentHiddenForTranslation();
    });

    test('shows content once translation is done', async () => {
      contentController.setState(ContentType.HAS_CONTENT);
      contentBrowserProxy.translationState = TranslationState.AWAITING;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      await microtasksFinished();
      assertContentHiddenForTranslation();

      contentBrowserProxy.translationState = TranslationState.NONE;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      await microtasksFinished();

      assertContentShown();
    });

    test('content drawn while awaiting stays hidden', async () => {
      contentBrowserProxy.translationState = TranslationState.AWAITING;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      app.showLoading();
      await microtasksFinished();
      // With no content yet, the regular loading state is shown.
      assertTrue(app.$.containerParent.hidden);
      assertFalse(getEmptyStateContainer().hidden);
      assertStringContains(emptyState.imagePath, spinner);

      contentController.setState(ContentType.HAS_CONTENT);
      await microtasksFinished();

      assertContentHiddenForTranslation();
    });

    test('does not hide empty state when not awaiting', async () => {
      contentController.setState(ContentType.NO_CONTENT);
      await microtasksFinished();

      assertFalse(
          app.$.containerParent.classList.contains('awaiting-translation'));
      assertStringContains(emptyState.imagePath, 'empty_state.svg');
    });

    test('read aloud is not playable while awaiting', async () => {
      contentBrowserProxy.requiresDistillationVal = false;
      app.updateContent();
      await microtasksFinished();
      assertTrue(app.$.toolbar.isReadAloudPlayable);

      contentBrowserProxy.translationState = TranslationState.AWAITING;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      await microtasksFinished();
      assertFalse(app.$.toolbar.isReadAloudPlayable);

      contentBrowserProxy.translationState = TranslationState.NONE;
      contentBrowserProxy.onTranslationStateChanged.callListeners();
      await microtasksFinished();
      assertTrue(app.$.toolbar.isReadAloudPlayable);
    });
  });

  suite('updateContent', () => {
    test('playable if done with distillation', async () => {
      contentBrowserProxy.requiresDistillationVal = false;
      app.updateContent();
      await microtasksFinished();

      assertTrue(app.$.toolbar.isReadAloudPlayable);
    });

    test('not playable if still requires distillation', async () => {
      contentBrowserProxy.requiresDistillationVal = true;
      app.updateContent();
      await microtasksFinished();

      assertFalse(app.$.toolbar.isReadAloudPlayable);
    });

    test('clears content on receiving new content', async () => {
      const text = 'If there\'s a prize for rotten judgment';
      contentBrowserProxy.textContentMap = {2: text};
      contentBrowserProxy.rootId = 0;

      app.updateContent();
      await microtasksFinished();

      assertEquals('', app.$.container.innerHTML);
    });

    test('clears the block highlight', async () => {
      highlightBlock();

      app.updateContent();
      await microtasksFinished();

      assertNoBlockHighlight();
    });

    test('shows new content', async () => {
      const text = 'I guess I\'ve already won that';
      contentBrowserProxy.textContentMap = {2: text};

      app.updateContent();
      await microtasksFinished();

      assertTrue(contentController.hasContent());
      assertEquals(text, app.$.container.textContent);
    });

    test('updateContent event calls updateContent', async () => {
      const text = 'I guess I\'ve already won that';
      contentBrowserProxy.textContentMap = {2: text};

      contentBrowserProxy.updateContent.callListeners();
      await microtasksFinished();

      assertTrue(contentController.hasContent());
      assertEquals(text, app.$.container.textContent);
    });

    test('adds has-selection class when valid selection', async () => {
      // Create and append a nav element to test visibility
      const nav = document.createElement('nav');
      app.$.appFlexParent.appendChild(nav);

      contentBrowserProxy.hasValidSelectionVal = true;
      app.updateContent();
      await microtasksFinished();

      assertTrue(app.$.appFlexParent.classList.contains('has-selection'));
      // Verify that the nav element is visible (display is not 'none')
      assertTrue(window.getComputedStyle(nav).display !== 'none');
    });

    test('removes has-selection class when no valid selection', async () => {
      // Create and append a nav element to test visibility
      const nav = document.createElement('nav');
      app.$.appFlexParent.appendChild(nav);

      contentBrowserProxy.hasValidSelectionVal = false;
      app.updateContent();
      await microtasksFinished();

      assertFalse(app.$.appFlexParent.classList.contains('has-selection'));
      // Verify that the nav element is hidden by the CSS rule
      assertEquals('none', window.getComputedStyle(nav).display);
    });

    test('sets empty if no new content', async () => {
      const empty = 'empty';
      contentBrowserProxy.textContentMap = {2: ''};

      app.updateContent();
      await microtasksFinished();

      assertTrue(contentController.isEmpty());
      assertStringContains(emptyState.darkImagePath, empty);
      assertStringContains(emptyState.imagePath, empty);
    });

    test('sends distilled word count', async () => {
      const text = 'Honey we can see right through ya';
      contentBrowserProxy.textContentMap = {2: text};
      const expectedWordCount = 7;

      app.updateContent();

      const sentWordCount = await contentBrowserProxy.whenCalled('onDistilled');
      assertEquals(expectedWordCount, sentWordCount);
    });

    test('sends 0 if no new content', async () => {
      contentBrowserProxy.textContentMap = {2: ''};

      app.updateContent();

      const sentWordCount = await contentBrowserProxy.whenCalled('onDistilled');
      assertEquals(0, sentWordCount);
    });

    test(
        'sends rendered blocks after layout for readability selection',
        async () => {
          let blocksCalled = false;
          contentController.onRenderedTextBlocksAvailable = (container) => {
            assertEquals(app.$.container, container);
            blocksCalled = true;
          };

          app.updateContent();

          // Should NOT be called immediately because it's wrapped in
          // requestAnimationFrame
          assertFalse(blocksCalled, 'Should wait for requestAnimationFrame');

          // Wait for the animation frame to ensure layout is done.
          await new Promise(resolve => requestAnimationFrame(resolve));

          assertTrue(blocksCalled, 'Should be called after layout');
        });

    test(
        'rapid updateContent calls only send rendered blocks once',
        async () => {
          let callCount = 0;
          contentController.onRenderedTextBlocksAvailable = () => {
            callCount++;
          };

          app.updateContent();
          app.updateContent();
          app.updateContent();

          assertFalse(callCount > 0, 'Should wait for requestAnimationFrame');

          // Wait for the animation frame.
          await new Promise(resolve => requestAnimationFrame(resolve));

          assertEquals(1, callCount, 'Should only be called once');
        });

    test('cancels scheduled requestAnimationFrame on disconnect', async () => {
      let callCount = 0;
      contentController.onRenderedTextBlocksAvailable = () => {
        callCount++;
      };

      app.updateContent();
      assertFalse(callCount > 0, 'Should wait for requestAnimationFrame');

      app.disconnectedCallback();

      await new Promise(resolve => requestAnimationFrame(resolve));

      assertEquals(0, callCount, 'Should not be called after disconnect');
    });

    test('cancels scheduled requestAnimationFrame on showLoading', async () => {
      let callCount = 0;
      contentController.onRenderedTextBlocksAvailable = () => {
        callCount++;
      };

      app.updateContent();
      assertFalse(callCount > 0, 'Should wait for requestAnimationFrame');

      app.showLoading();

      await new Promise(resolve => requestAnimationFrame(resolve));

      assertEquals(0, callCount, 'Should not be called after showLoading');
    });

    test(
        'coalesces content changes into one text location update', async () => {
          let callCount = 0;
          lineFocusController.onTextLocationsChange = () => {
            callCount++;
          };

          app.onContentChange();
          app.onContentChange();
          app.onContentChange();
          assertEquals(0, callCount, 'Should wait for requestAnimationFrame');

          await new Promise(resolve => requestAnimationFrame(resolve));

          assertEquals(1, callCount, 'Should only be called once');
        });

    test('cancels text location update on showLoading', async () => {
      let callCount = 0;
      lineFocusController.onTextLocationsChange = () => {
        callCount++;
      };

      app.onContentChange();
      app.showLoading();

      await new Promise(resolve => requestAnimationFrame(resolve));

      assertEquals(0, callCount, 'Should not be called after showLoading');
    });

    test('cancels text location update on empty content', async () => {
      contentController.setState(ContentType.HAS_CONTENT);
      let callCount = 0;
      lineFocusController.onTextLocationsChange = () => {
        callCount++;
      };

      app.onContentChange();
      contentController.setEmpty();

      await new Promise(resolve => requestAnimationFrame(resolve));

      assertEquals(0, callCount, 'Should not be called after empty content');
    });

    test('cancels text location update on disconnect', async () => {
      let callCount = 0;
      lineFocusController.onTextLocationsChange = () => {
        callCount++;
      };

      app.onContentChange();
      app.disconnectedCallback();

      await new Promise(resolve => requestAnimationFrame(resolve));

      assertEquals(0, callCount, 'Should not be called after disconnect');
    });

    test(
        'cancels pending text location update on synchronous update',
        async () => {
          let callCount = 0;
          lineFocusController.onTextLocationsChange = () => {
            callCount++;
          };

          app.onContentChange();
          assertEquals(0, callCount, 'Should wait for requestAnimationFrame');

          emitEvent(
              app, ToolbarEvent.LINE_SPACING,
              {detail: {data: LineSpacing.kStandard}});
          assertEquals(1, callCount, 'Should update synchronously');

          await new Promise(resolve => requestAnimationFrame(resolve));

          assertEquals(
              1, callCount,
              'Should not run queued frame after synchronous update');
        });
  });

  suite('on links toggle', () => {
    const linkId = 44;
    const textId = 45;
    const linkText = 'Try to keep it hidden';
    const url = 'www.mountainview.gov';

    setup(() => {
      contentBrowserProxy.rootId = linkId;
      contentBrowserProxy.htmlTagMap = {[linkId]: 'a'};
      contentBrowserProxy.textContentMap = {[textId]: linkText};
      contentBrowserProxy.childrenMap = {[linkId]: [textId]};
      contentBrowserProxy.urlMap = {[linkId]: url};
    });

    test('shows links when enabled', async () => {
      const expectedHtml = '<a href="' + url + '">' + linkText + '</a>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      // The toggle flips the pref, so start disabled.
      visualBrowserProxy.linksEnabled = false;
      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();

      assertEquals(
          expectedHtml, app.$.container.innerHTML, app.$.container.innerHTML);
    });

    test('hides links when disabled', async () => {
      const expectedHtml =
          '<span data-link="' + url + '">' + linkText + '</span>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      visualBrowserProxy.linksEnabled = true;
      emitEvent(app, ToolbarEvent.LINKS);
      await microtasksFinished();

      assertEquals(
          expectedHtml, app.$.container.innerHTML, app.$.container.innerHTML);
    });
  });

  suite('on image toggle', () => {
    const altText = 'No man is worth the aggravation';
    const textNodeContent = 'Some text';

    setup(() => {
      contentBrowserProxy.rootId = 1;
      contentBrowserProxy.htmlTagMap = {1: 'div', 2: 'img'};
      contentBrowserProxy.altText = altText;
      contentBrowserProxy.childrenMap = {1: [2, 3]};
      contentBrowserProxy.textContentMap = {3: textNodeContent};
    });

    test('shows images when enabled', async () => {
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      // The toggle flips the pref, so start disabled.
      visualBrowserProxy.imagesEnabled = false;
      const expectedHtmlWithImage = '<div><canvas alt="' + altText +
          '" class="downloaded-image"></canvas>' + textNodeContent + '</div>';
      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();

      assertEquals(expectedHtmlWithImage, app.$.container.innerHTML);
    });

    test('hides images when disabled', async () => {
      const expectedHtml = '<div><canvas alt="' + altText +
          '" class="downloaded-image" style="display: none;"></canvas>' +
          textNodeContent + '</div>';
      app.updateContent();
      await microtasksFinished();
      assertTrue(contentController.hasContent());

      visualBrowserProxy.imagesEnabled = true;
      emitEvent(app, ToolbarEvent.IMAGES);
      await microtasksFinished();

      assertEquals(expectedHtml, app.$.container.innerHTML);
    });

    test(
        'toggles between empty state and figure caption with screen2x',
        async () => {
          const captionText = 'The Cave of Zeus located on Mount Ida in Crete';
          contentBrowserProxy.activeDistillationMethod =
              contentBrowserProxy.distillationTypeScreen2x;
          contentBrowserProxy.hasValidSelectionVal = false;
          contentBrowserProxy.rootId = 1;
          contentBrowserProxy.htmlTagMap = {
            1: 'article',
            2: 'figure',
            3: 'img',
            4: 'figcaption',
          };
          contentBrowserProxy.childrenMap = {1: [2], 2: [3, 4], 4: [5]};
          contentBrowserProxy.textContentMap = {5: captionText};
          visualBrowserProxy.imagesEnabled = false;

          app.updateContent();
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();

          assertTrue(contentController.isEmpty());
          assertTrue(app.$.containerParent.hidden);
          assertStringContains(emptyState.imagePath, 'empty_state.svg');

          // Each toggle flips the pref: off -> on.
          emitEvent(app, ToolbarEvent.IMAGES);
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();

          assertTrue(contentController.hasContent());
          assertFalse(app.$.containerParent.hidden);
          assertEquals(captionText, app.$.container.textContent);

          // on -> off.
          emitEvent(app, ToolbarEvent.IMAGES);
          await microtasksFinished();

          assertTrue(contentController.isEmpty());
          assertTrue(app.$.containerParent.hidden);
        });

    test(
        'toggles between empty state and figure caption with readability',
        async () => {
          const captionText = 'The Cave of Zeus located on Mount Ida in Crete';
          contentBrowserProxy.activeDistillationMethod =
              contentBrowserProxy.distillationTypeReadability;
          contentBrowserProxy.hasValidSelectionVal = false;
          contentBrowserProxy.htmlContent =
              '<article class="article-content"><figure>' +
              '<img src="zeus.jpg" alt="Zeus Sanctuary">' +
              `<figcaption>${captionText}</figcaption></figure></article>`;
          visualBrowserProxy.imagesEnabled = false;

          app.updateContent();
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();

          assertTrue(contentController.isEmpty());
          assertTrue(app.$.containerParent.hidden);
          assertStringContains(emptyState.imagePath, 'empty_state.svg');

          // Each toggle flips the pref: off -> on.
          emitEvent(app, ToolbarEvent.IMAGES);
          await new Promise(resolve => requestAnimationFrame(resolve));
          await microtasksFinished();

          assertTrue(contentController.hasContent());
          assertFalse(app.$.containerParent.hidden);
          assertEquals(captionText, app.$.container.textContent);

          // on -> off.
          emitEvent(app, ToolbarEvent.IMAGES);
          await microtasksFinished();

          assertTrue(contentController.isEmpty());
          assertTrue(app.$.containerParent.hidden);
        });
  });

  suite('full width image sizing with readability', () => {
    setup(() => {
      contentBrowserProxy.activeDistillationMethod =
          contentBrowserProxy.distillationTypeReadability;
      visualBrowserProxy.imagesEnabled = true;
      // The test page's body has no width of its own, so the panel is given an
      // explicit one. These tests are about how an image is sized relative to
      // the panel, so that width has to be both non-zero and known.
      app.style.width = '600px';
      app.style.height = '800px';
    });

    // Returns a data URL for an image with the given intrinsic size, so these
    // tests don't depend on a network resource loading.
    function imageDataUrl(width: number, height: number): string {
      const canvas = document.createElement('canvas');
      canvas.width = width;
      canvas.height = height;
      return canvas.toDataURL();
    }

    // Distills a figure with a caption, which the classifier always treats as
    // full width, and resolves once the image has been classified.
    async function distillFullWidthImage(
        width: number, height: number): Promise<HTMLImageElement> {
      contentBrowserProxy.htmlContent = '<figure><img src="' +
          imageDataUrl(width, height) +
          '"><figcaption>caption</figcaption></figure>';

      app.updateContent();
      await microtasksFinished();

      const img = app.$.container.querySelector('img')!;
      await whenCheck(app.$.container, () => {
        return img.classList.contains(
            ReadabilityImageClassifier.FULL_WIDTH_CLASS);
      });
      return img;
    }

    test('does not upscale an image narrower than the panel', async () => {
      const intrinsicWidth = 320;
      const img = await distillFullWidthImage(intrinsicWidth, 200);
      const figure = app.$.container.querySelector('figure')!;

      // There has to be room to upscale into, or this asserts nothing.
      assertGT(figure.clientWidth, intrinsicWidth);
      assertEquals(intrinsicWidth, img.naturalWidth);
      assertEquals(
          intrinsicWidth, Math.round(img.getBoundingClientRect().width));
    });

    test('fills the panel with an image wider than the panel', async () => {
      const img = await distillFullWidthImage(2000, 1000);
      const figure = app.$.container.querySelector('figure')!;

      // The image has to be wider than the panel, or this asserts nothing.
      assertGT(img.naturalWidth, figure.clientWidth);
      assertEquals(
          figure.clientWidth, Math.round(img.getBoundingClientRect().width));
    });
  });

  suite('pdf canvas image layout', () => {
    setup(() => {
      contentBrowserProxy.activeDistillationMethod =
          contentBrowserProxy.distillationTypeScreen2x;
      visualBrowserProxy.imagesEnabled = true;
      visualBrowserProxy.pdf = true;
      app.style.width = '600px';
      app.style.height = '800px';
    });

    async function distillParagraphWithCanvas(
        width: number, height: number,
        scale: number): Promise<HTMLCanvasElement> {
      contentBrowserProxy.rootId = 1;
      contentBrowserProxy.htmlTagMap = {1: 'p', 3: 'img'};
      contentBrowserProxy.childrenMap = {1: [2, 3]};
      contentBrowserProxy.textContentMap = {2: 'grass:'};
      contentBrowserProxy.imageBitmap = {
        data: new Uint8ClampedArray(width * height * 4),
        width,
        height,
        scale,
      };

      app.updateContent();
      await microtasksFinished();
      await contentController.onImageDownloaded(3);
      await microtasksFinished();

      const canvas = app.$.container.querySelector('canvas');
      assertTrue(!!canvas);
      return canvas;
    }

    test(
        'renders narrow zoomed PDF canvas on its own line without upscaling',
        async () => {
          const width = 351;
          const height = 467;
          const scale = 0.376;
          const canvas = await distillParagraphWithCanvas(width, height, scale);

          assertEquals('block', getComputedStyle(canvas).display);
          const p = app.$.container.querySelector('p')!;
          const textRange = document.createRange();
          textRange.selectNodeContents(p.firstChild!);
          const textRect = textRange.getBoundingClientRect();
          const canvasRect = canvas.getBoundingClientRect();

          assertTrue(
              canvasRect.top >= textRect.bottom - 1,
              `Expected canvas top (${canvasRect.top}) >= text bottom (${
                  textRect.bottom})`);
          assertEquals(Math.round(width * scale), Math.round(canvasRect.width));
          assertEquals(
              Math.round(height * scale), Math.round(canvasRect.height));
        });

    test('clamps wide zoomed PDF canvas preserving aspect ratio', async () => {
      const canvas = await distillParagraphWithCanvas(2000, 1000, 0.8);
      const p = app.$.container.querySelector('p')!;
      const canvasRect = canvas.getBoundingClientRect();

      assertGT(2000 * 0.8, p.clientWidth);
      assertEquals(p.clientWidth, Math.round(canvasRect.width));
      assertEquals(
          Math.round(canvasRect.width / 2), Math.round(canvasRect.height));
    });

    test('keeps small PDF icon canvas inline with text', async () => {
      const canvas = await distillParagraphWithCanvas(48, 48, 1);

      assertEquals('inline', getComputedStyle(canvas).display);
    });

    test(
        'hides and restores block PDF canvas when toggling images',
        async () => {
          const canvas = await distillParagraphWithCanvas(351, 467, 0.376);
          assertEquals('block', getComputedStyle(canvas).display);

          // on -> off.
          emitEvent(app, ToolbarEvent.IMAGES);
          await microtasksFinished();
          assertEquals('none', getComputedStyle(canvas).display);

          // off -> on.
          emitEvent(app, ToolbarEvent.IMAGES);
          await microtasksFinished();
          assertEquals('block', getComputedStyle(canvas).display);
        });
  });

  suite('on speech active change', () => {
    test('selection allowed by default', () => {
      assertEquals(
          'user-select-disabled-when-speech-active-false',
          app.$.container.className);
      assertEquals('auto', window.getComputedStyle(app.$.container).userSelect);
    });

    test('selection disallowed when speech active', async () => {
      setContent('Been there, done that', readAloudModel);

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(
          'user-select-disabled-when-speech-active-true',
          app.$.container.className);
      assertEquals('none', window.getComputedStyle(app.$.container).userSelect);
    });

    test('selection allowed after speech stops', async () => {
      setContent('Who do you think you\'re kidding?', readAloudModel);

      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();
      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      assertEquals(
          'user-select-disabled-when-speech-active-false',
          app.$.container.className);
      assertEquals('auto', window.getComputedStyle(app.$.container).userSelect);
    });

    test('toggles links with Readability', async () => {
      const url = 'https://www.google.com/';
      const text = 'the best link ever';
      contentBrowserProxy.activeDistillationMethod =
          contentBrowserProxy.distillationTypeReadability;
      contentBrowserProxy.htmlContent = `<a href="${url}">${text}</a>`;
      app.updateContent();
      await microtasksFinished();

      // By default, links are enabled.
      visualBrowserProxy.linksEnabled = true;

      let link = app.$.container.querySelector('a');
      assertTrue(!!link, '<a> should be present before speech');

      readAloudModel.setInitialized(true);
      readAloudModel.setCurrentTextContent(text);
      readAloudModel.setCurrentTextSegments([{
        node: ReadAloudNode.create(link.firstChild!),
        start: 0,
        length: text.length,
      }]);

      // When speech becomes active, the link should be converted to a `<span>`.
      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      link = app.$.container.querySelector('a');
      assertFalse(!!link, '<a> should be gone after speech starts');
      let span = app.$.container.querySelector<HTMLElement>('span[data-link]');
      assertTrue(!!span, '<span> should be present after speech starts');
      assertEquals(url, span.dataset['link']);

      // Stop speech, which should show the link again.
      emitEvent(app, ToolbarEvent.PLAY_PAUSE);
      await microtasksFinished();

      link = app.$.container.querySelector('a');
      assertTrue(!!link, '<a> should be back after speech stops');
      span = app.$.container.querySelector('span[data-link]');
      assertFalse(!!span, '<span> should be gone after speech stops');
      assertEquals(url, link.href);
    });
  });

  test('playing from selection clears selection', () => {
    const p = document.createElement('p');
    p.innerText = 'He\'s the earth and heaven to ya';
    document.body.appendChild(p);
    const selection = app.getSelection();
    assertTrue(!!selection);
    const range = new Range();
    range.setStartBefore(p);
    range.setEndAfter(p);
    selection.addRange(range);
    assertEquals(p.innerText, selection.toString());

    app.onPlayingFromSelection();

    assertEquals('', selection.toString());
  });

  test('playing from selection clears the block highlight', () => {
    highlightBlock();

    app.onPlayingFromSelection();

    assertNoBlockHighlight();
  });

  test('on selection resets plays from new selection', async () => {
    const text1 = 'Not like you- ';
    const text2 = ' you lost your nerve, you lost the game.';

    const p1 = document.createElement('p');
    p1.innerText = text1;
    app.$.container.appendChild(p1);
    const node1 = p1.firstChild!;
    const id1 = 2;
    nodeStore.setDomNode(node1, id1);

    const p2 = document.createElement('p');
    p2.innerText = text2;
    app.$.container.appendChild(p2);
    const node2 = p2.firstChild!;
    const id2 = 3;
    nodeStore.setDomNode(node2, id2);

    const segments =
        [{node: ReadAloudNode.create(node1), start: 0, length: text1.length}];
    readAloudModel.setCurrentTextSegments(segments);
    readAloudModel.setCurrentTextContent(text1);
    readAloudModel.init(ReadAloudNode.create(document.body));

    // Start speech to initialize read aloud state.
    emitEvent(app, ToolbarEvent.PLAY_PAUSE);
    assertTrue(speechController.isSpeechTreeInitialized());
    await microtasksFinished();

    // Create a selection.
    const selection = app.getSelection();
    assertTrue(!!selection);
    const range = document.createRange();
    range.setStart(node1, 1);
    range.setEnd(node2, 3);
    selection.removeAllRanges();
    selection.addRange(range);
    document.dispatchEvent(new Event('selectionchange'));
    await microtasksFinished();

    // After a selection, the read aloud state should still be set to true.
    // This differs from the V8 selection approach.
    assertTrue(speechController.isSpeechTreeInitialized());
  });

  suite('Immersive Mode app content styling', () => {
    let appStyleUpdater: AppStyleUpdater;

    setup(() => {
      appStyleUpdater = new AppStyleUpdater(app);
    });

    test(
        'onContainerScroll adds fade class to scroller when IM is enabled',
        async () => {
          const fontSize = 16;
          const text = 'This is a sample text.';

          app.$.container.style.fontSize = `${fontSize}px`;
          app.$.container.style.height = '2000px';
          appStyleUpdater.setFontSize();
          contentBrowserProxy.textContentMap = {2: text};
          app.updateContent();
          await microtasksFinished();

          assertFalse(app.$.containerScroller.classList.contains('fade'));

          app.$.containerScroller.scrollTop = fontSize + 1;
          app.$.containerScroller.dispatchEvent(new Event('scroll'));
          await whenCheck(
              app.$.containerScroller,
              () => app.$.containerScroller.classList.contains('fade'));
          assertTrue(app.$.containerScroller.classList.contains('fade'));

          app.$.containerScroller.scrollTop = fontSize - 1;
          app.$.containerScroller.dispatchEvent(new Event('scroll'));
          await whenCheck(
              app.$.containerScroller,
              () => !app.$.containerScroller.classList.contains('fade'));
          assertFalse(app.$.containerScroller.classList.contains('fade'));
        });

    test('applies immersive classes correctly to appFlexParent', async () => {
      const flexParent = app.$.appFlexParent;

      assertTrue(flexParent.classList.contains('immersive'));
      assertFalse(flexParent.classList.contains('full-page'));

      app.isImmersiveMode = () => true;
      app.requestUpdate();
      await microtasksFinished();

      assertTrue(flexParent.classList.contains('immersive'));
      assertTrue(flexParent.classList.contains('full-page'));
    });

    suite('Immersive Scrollbar Hover', () => {
      let scroller: HTMLElement;
      setup(() => {
        scroller = app.$.containerScroller;
        visualBrowserProxy.onWebUiOwnerReceived.callListeners(
            ReadAnythingWebUiOwner.kImmersiveOverlay);
      });

      test('mousemove toggles hover class', () => {
        assertTrue(!!scroller);
        scroller.getBoundingClientRect = () => {
          return {
            left: 0,
            right: 100,
            top: 0,
            bottom: 100,
            width: 100,
            height: 100,
            x: 0,
            y: 0,
            toJSON: () => {},
          };
        };
        scroller.style.setProperty('--immersive-scrollbar-width', '14px');

        // Mouse over center (x=50), shouldn't trigger hover (needs to be >= 86)
        scroller.dispatchEvent(new MouseEvent('mousemove', {clientX: 50}));
        assertFalse(scroller.classList.contains('scrollbar-hovered'));

        // Mouse over right edge (x=90), should trigger hover
        scroller.dispatchEvent(new MouseEvent('mousemove', {clientX: 90}));
        assertTrue(scroller.classList.contains('scrollbar-hovered'));

        // Mouse moves back to center, should remove hover
        scroller.dispatchEvent(new MouseEvent('mousemove', {clientX: 80}));
        assertFalse(scroller.classList.contains('scrollbar-hovered'));
      });

      test('mouseleave removes hover class', () => {
        scroller.classList.add('scrollbar-hovered');
        scroller.dispatchEvent(new MouseEvent('mouseleave'));

        assertFalse(scroller.classList.contains('scrollbar-hovered'));
      });

      test('mousemove does nothing if not in full page immersive mode', () => {
        visualBrowserProxy.onWebUiOwnerReceived.callListeners(
            ReadAnythingWebUiOwner.kSidePanel);
        scroller.getBoundingClientRect = () => {
          return {
            left: 0,
            right: 100,
            top: 0,
            bottom: 100,
            width: 100,
            height: 100,
            x: 0,
            y: 0,
            toJSON: () => {},
          };
        };
        scroller.style.setProperty('--immersive-scrollbar-width', '14px');

        // Even if we hover the right edge, the class shouldn't be added
        scroller.dispatchEvent(new MouseEvent('mousemove', {clientX: 90}));
        assertFalse(scroller.classList.contains('scrollbar-hovered'));
      });
    });
  });

  suite('footnote navigation', () => {
    test('onMainFrameSameDocumentNavigation scrolls to target', async () => {
      const targetId = 12;
      const textId = 13;
      const documentUrl = 'https://www.example.com/page.html';
      const targetUrl = 'https://www.example.com/page.html#footnote-1';

      contentBrowserProxy.rootId = 1;
      contentBrowserProxy.childrenMap = {1: [targetId], [targetId]: [textId]};
      contentBrowserProxy.htmlTagMap = {1: 'div', [targetId]: 'p'};
      contentBrowserProxy
          .textContentMap = {[textId]: 'Footnote Target Content'};
      contentBrowserProxy.htmlIdMap = {[targetId]: 'footnote-1'};
      contentBrowserProxy.documentUrl = documentUrl;

      app.updateContent();
      await microtasksFinished();

      // Find the target element and mock its scrollIntoView
      const targetElement =
          app.$.container.querySelector<HTMLElement>('#footnote-1');
      assertTrue(!!targetElement);
      let scrollIntoViewCalled = false;
      let scrollOptions: ScrollIntoViewOptions|undefined;
      targetElement.scrollIntoView = (options) => {
        scrollIntoViewCalled = true;
        scrollOptions = options as ScrollIntoViewOptions;
      };

      // Trigger same document navigation
      contentBrowserProxy.onMainFrameSameDocumentNavigation.callListeners(
          targetUrl);

      assertTrue(scrollIntoViewCalled);
      assertTrue(!!scrollOptions);
      assertEquals('smooth', scrollOptions.behavior);
    });
  });

  suite('visibility and logging', () => {
    test(
        'setIsShown controls logger hidden state independently of webUiOwner',
        () => {
          metrics.reset();

          // Changing webUiOwner to kController alone does not hide the logger.
          visualBrowserProxy.onWebUiOwnerReceived.callListeners(
              ReadAnythingWebUiOwner.kController);
          contentBrowserProxy.textContentMap = {2: 'Hello world'};
          app.updateContent();
          assertGT(metrics.getCallCount('recordCount'), 0);

          // Hiding Reading Mode defers page structure logging even while
          // kSidePanel still owns the WebUI.
          metrics.reset();
          visualBrowserProxy.onWebUiOwnerReceived.callListeners(
              ReadAnythingWebUiOwner.kSidePanel);
          visualBrowserProxy.setIsShown.callListeners(false);
          contentBrowserProxy.textContentMap = {2: 'Updated while hidden'};
          app.updateContent();
          assertEquals(0, metrics.getCallCount('recordCount'));

          // Showing Reading Mode flushes the deferred page structure logging.
          visualBrowserProxy.setIsShown.callListeners(true);
          assertGT(metrics.getCallCount('recordCount'), 0);
        });

    test('beforeprint records print metric only in immersive mode', () => {
      metrics.reset();

      visualBrowserProxy.onWebUiOwnerReceived.callListeners(
          ReadAnythingWebUiOwner.kSidePanel);
      window.dispatchEvent(new Event('beforeprint'));
      assertEquals(0, metrics.getCallCount('recordBoolean'));

      visualBrowserProxy.onWebUiOwnerReceived.callListeners(
          ReadAnythingWebUiOwner.kImmersiveOverlay);
      window.dispatchEvent(new Event('beforeprint'));
      assertEquals(1, metrics.getCallCount('recordBoolean'));
      const booleanCalls = metrics.getArgs('recordBoolean');
      assertEquals(
          'Accessibility.ReadAnything.ImmersivePrintInitiated',
          booleanCalls[0][0]);
      assertEquals(true, booleanCalls[0][1]);
    });
  });

  test('onTabTitleChanged updates document.title with fallback', () => {
    const originalTitle = document.title;
    try {
      visualBrowserProxy.tabTitle = 'My $100 Article';
      visualBrowserProxy.onTabTitleChanged.callListeners();
      assertEquals(
          loadTimeData.getStringF('readAnythingPageTitle', 'My $100 Article'),
          document.title);

      visualBrowserProxy.tabTitle = '';
      visualBrowserProxy.onTabTitleChanged.callListeners();
      assertEquals(
          loadTimeData.getString('readAnythingTabTitle'), document.title);
    } finally {
      document.title = originalTitle;
    }
  });
});
