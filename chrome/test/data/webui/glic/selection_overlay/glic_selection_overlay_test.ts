// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from '//resources/js/load_time_data.js';
import type {BigBuffer} from '//resources/mojo/mojo/public/mojom/base/big_buffer.mojom-webui.js';
import {GenericAssociatedInterface, GenericAssociatedInterfaceRemote} from '//resources/mojo/mojo/public/mojom/base/generic_pending_associated_receiver.mojom-webui.js';
import type {BitmapMappedFromTrustedProcess} from '//resources/mojo/skia/public/mojom/bitmap.mojom-webui.js';
import type {RectF} from '//resources/mojo/ui/gfx/geometry/mojom/geometry.mojom-webui.js';
import {browserProxyFactory, PromptEndpointId, ScreenshotBitmapBrowserProxyImpl, SelectionOverlayBaseHandler, SelectionOverlayBaseHandlerImpl, SelectionOverlayPageHandlerRemote, SuggestedActionIcon, VoiceInputSessionCallbackRouter} from 'chrome-untrusted://glic/selection_overlay.js';
import type {ExplainFulfillmentInterface, GlicSelectionOverlayElement, InlineFulfillmentHostElement, PromptEndpointInfo, SelectionOverlayPageRemote, SuggestedAction, SuggestedActionsListenerRemote, VoiceInputClientRemote, VoiceInputSessionPendingReceiver} from 'chrome-untrusted://glic/selection_overlay.js';
import {assertEquals, assertFalse, assertLE, assertNotEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {TestMock} from 'chrome-untrusted://webui-test/test_mock.js';
import {microtasksFinished, whenAttributeIs} from 'chrome-untrusted://webui-test/test_util.js';

function waitAfterNextRender(): Promise<void> {
  return new Promise(resolve => {
    requestAnimationFrame(() => setTimeout(resolve, 0));
  });
}

function createSuggestedAction(id: string, title: string): SuggestedAction {
  return {
    id,
    title,
    icon: SuggestedActionIcon.kNone,
    action: {handoff: {}},
  };
}

suite('GlicSelectionOverlay', () => {
  let overlay: GlicSelectionOverlayElement;
  let handler: TestMock<SelectionOverlayPageHandlerRemote>&
      SelectionOverlayPageHandlerRemote;
  let page: SelectionOverlayPageRemote;

  interface TestVoiceInputSession {
    router: VoiceInputSessionCallbackRouter;
    client: VoiceInputClientRemote;
    stopCount: number;
    disconnected: boolean;
  }

  let voiceSessions: TestVoiceInputSession[];

  setup(async () => {
    voiceSessions = [];
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      enableSelectionOverlayPromptBox: true,
      enableShimmer: false,
      pageScrollbarWidth: 0,
    });

    handler = TestMock.fromClass(SelectionOverlayPageHandlerRemote);
    handler.setResultMapperFor(
        'startVoiceInput',
        (sessionReceiver: VoiceInputSessionPendingReceiver,
         client: VoiceInputClientRemote) => {
          const router = new VoiceInputSessionCallbackRouter();
          const testSession: TestVoiceInputSession = {
            router,
            client,
            stopCount: 0,
            disconnected: false,
          };
          router.stop.addListener(() => {
            testSession.stopCount++;
          });
          router.onConnectionError.addListener(() => {
            testSession.disconnected = true;
          });
          router.$.bindHandle(sessionReceiver.handle);
          voiceSessions.push(testSession);
        });
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    page = remote;
    SelectionOverlayBaseHandler.setInstance(
        new SelectionOverlayBaseHandlerImpl());

    overlay = document.createElement('glic-selection-overlay');
    document.body.appendChild(overlay);
    overlay.showFloatingPrompt = true;
    await overlay.updateComplete;
  });

  // Input before the screenshot is shown is ignored, so a click can't draw a
  // region or, as here, dismiss the overlay.
  test('IgnoresClicksUntilScreenshotIsRendered', async () => {
    overlay.enableSelectionOverlayPromptBox = false;
    overlay.activeRegionId = REGION_ID;
    await overlay.updateComplete;
    function click() {
      const init = {
        bubbles: true,
        composed: true,
        isPrimary: true,
        button: 0,
        clientX: 10,
        clientY: 10,
      };
      overlay.dispatchEvent(new PointerEvent('pointerdown', init));
      document.dispatchEvent(new PointerEvent('pointerup', init));
    }

    click();
    assertEquals(0, handler.getCallCount('dismissOverlay'));

    overlay.isScreenshotRendered = true;
    await overlay.updateComplete;
    click();
    assertEquals(1, handler.getCallCount('dismissOverlay'));
  });

  // A prewarmed overlay is on screen while the screenshot is still being
  // captured, so it draws nothing over the page until the screenshot is shown.
  test('HidesOverlayElementsUntilScreenshotIsRendered', async () => {
    const flashScrim = overlay.$.initialFlashScrim;
    const selectionElements =
        overlay.shadowRoot.querySelector<HTMLElement>('#selectionElements')!;
    assertEquals('hidden', getComputedStyle(flashScrim).visibility);
    assertEquals('hidden', getComputedStyle(selectionElements).visibility);

    overlay.isScreenshotRendered = true;
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(flashScrim).visibility);
    assertEquals('visible', getComputedStyle(selectionElements).visibility);
  });

  test('ClickingSearchboxPillFocusesPromptInput', () => {
    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    assertTrue(!!pill);
    assertTrue(!!input);

    // Ensure input does not start focused for this assertion.
    input.blur();
    assertNotEquals(input, overlay.shadowRoot.activeElement);

    pill.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertTrue(overlay.showFloatingPrompt);
    pill.click();

    assertEquals(input, overlay.shadowRoot.activeElement);
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('ClickingEndpointIconFocusesPromptInput', () => {
    const endpointIcon =
        overlay.shadowRoot.querySelector<HTMLElement>('#endpointIcon')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    assertTrue(!!endpointIcon);
    assertTrue(!!input);

    input.blur();
    assertNotEquals(input, overlay.shadowRoot.activeElement);

    endpointIcon.dispatchEvent(
        new PointerEvent('pointerdown', {bubbles: true, composed: true}));
    assertTrue(overlay.showFloatingPrompt);
    endpointIcon.click();

    assertEquals(input, overlay.shadowRoot.activeElement);
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  async function receivePageContext() {
    page.pageContextReceived();
    await page.$.flushForTesting();
    await overlay.updateComplete;
  }

  test('ClickingSubmitButtonSubmitsWithoutFocusingInput', async () => {
    await receivePageContext();
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;
    input.value = 'Explain this region';
    input.dispatchEvent(new Event('input', {bubbles: true}));
    await overlay.updateComplete;

    input.blur();
    assertNotEquals(input, overlay.shadowRoot.activeElement);

    submitButton.click();

    assertEquals(1, handler.getCallCount('submitPrompt'));
    assertEquals('Explain this region', handler.getArgs('submitPrompt')[0]);
    assertNotEquals(input, overlay.shadowRoot.activeElement);
  });

  test('SubmitDisabledUntilPageContextReceived', async () => {
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;
    input.value = 'Explain this region';
    input.dispatchEvent(new Event('input', {bubbles: true}));
    await overlay.updateComplete;

    assertFalse(submitButton.hidden);
    assertTrue(submitButton.hasAttribute('disabled'));
    assertEquals(
        loadTimeData.getString('fetchingPageContent'), submitButton.title);
    // The tooltip needs hover.
    assertEquals('auto', getComputedStyle(submitButton).pointerEvents);
    submitButton.click();
    input.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    assertEquals(0, handler.getCallCount('submitPrompt'));

    await receivePageContext();

    assertFalse(submitButton.hasAttribute('disabled'));
    assertEquals(loadTimeData.getString('submitPrompt'), submitButton.title);
    input.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    assertEquals(1, handler.getCallCount('submitPrompt'));
    assertEquals('Explain this region', handler.getArgs('submitPrompt')[0]);
  });

  function twoEndpoints(): PromptEndpointInfo[] {
    return [
      {
        id: PromptEndpointId.kGemini,
        name: 'Gemini',
        placeholder: 'Ask Gemini',
      },
      {
        id: PromptEndpointId.kGoogleSearch,
        name: 'Google Search',
        placeholder: 'Ask Google',
      },
    ];
  }

  async function setEndpoints(
      endpoints: PromptEndpointInfo[], defaultId: PromptEndpointId) {
    page.setPromptEndpoints(endpoints, defaultId);
    await page.$.flushForTesting();
    await overlay.updateComplete;
  }

  // Give the overlay a real selection so `floatingPromptResizeObserver_`
  // keeps `showFloatingPrompt` true across async frames when endpoints change
  // the prompt row width.
  async function selectRegionForPrompt() {
    page.setPostRegionSelections([{
      id: REGION_ID,
      shape: {rect: {x: 0.5, y: 0.5, width: 0.2, height: 0.2}},
    }]);
    await page.$.flushForTesting();
    await waitAfterNextRender();
    assertTrue(overlay.showFloatingPrompt);
  }

  test('SetPromptEndpointsRespectsLastUsedDefault', async () => {
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const endpointIcon =
        overlay.shadowRoot.querySelector<HTMLElement>('#endpointIcon')!;
    const endpointIconImage =
        endpointIcon.querySelector<HTMLElement>('.endpoint-icon-image')!;
    assertEquals('true', endpointIcon.getAttribute('aria-hidden'));
    assertFalse(endpointIcon.hasAttribute('role'));
    assertFalse(endpointIcon.hasAttribute('title'));
    assertFalse(endpointIcon.hasAttribute('aria-label'));
    assertFalse(input.hasAttribute('aria-description'));
    assertTrue(endpointIconImage.classList.contains('gemini'));
    assertEquals(
        0,
        overlay.shadowRoot.querySelectorAll('.endpoint-switcher-button')
            .length);

    await setEndpoints(twoEndpoints(), PromptEndpointId.kGoogleSearch);

    const tooltip = loadTimeData.getString('switchProviderTooltip');
    assertEquals('Ask Google', input.placeholder);
    assertEquals('Ask Google', input.getAttribute('aria-label'));
    assertEquals(tooltip, input.getAttribute('aria-description'));
    assertEquals('true', endpointIcon.getAttribute('aria-hidden'));
    assertFalse(endpointIcon.hasAttribute('role'));
    assertFalse(endpointIcon.hasAttribute('title'));
    assertFalse(endpointIcon.hasAttribute('aria-label'));
    assertTrue(endpointIconImage.classList.contains('google-search'));
    assertFalse(endpointIconImage.classList.contains('gemini'));

    const switcherButtons = overlay.shadowRoot.querySelectorAll<HTMLElement>(
        '.endpoint-switcher-button');
    assertEquals(1, switcherButtons.length);
    assertEquals('Gemini', switcherButtons[0]!.getAttribute('title'));
    assertEquals('Gemini', switcherButtons[0]!.getAttribute('aria-label'));
    assertTrue(
        switcherButtons[0]!.querySelector<HTMLElement>('.endpoint-icon-image')!
            .classList.contains('gemini'));
  });

  test('TabAndShiftTabCycleEndpointsRequerySuggestionsAndSubmit', async () => {
    await receivePageContext();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    input.focus();
    input.value = 'What is this?';
    input.dispatchEvent(new Event('input', {bubbles: true}));
    await overlay.updateComplete;

    // IME composition Tab must not hijack candidate selection.
    const composingTab = new KeyboardEvent('keydown', {
      key: 'Tab',
      bubbles: true,
      cancelable: true,
      isComposing: true,
    });
    input.dispatchEvent(composingTab);
    assertFalse(composingTab.defaultPrevented);
    assertEquals('Ask Gemini', input.placeholder);

    // Modified Tab (Ctrl/Alt/Meta) must not hijack browser shortcuts.
    for (const modifier of ['ctrlKey', 'altKey', 'metaKey'] as const) {
      const modifiedTab = new KeyboardEvent('keydown', {
        key: 'Tab',
        [modifier]: true,
        bubbles: true,
        cancelable: true,
      });
      input.dispatchEvent(modifiedTab);
      assertFalse(modifiedTab.defaultPrevented);
      assertEquals('Ask Gemini', input.placeholder);
    }

    const initialSuggestionCalls = handler.getCallCount('getSuggestedActions');

    // Tab cycles forward: Gemini -> Google Search.
    const tabEvent = new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true});
    input.dispatchEvent(tabEvent);
    await overlay.updateComplete;
    assertTrue(tabEvent.defaultPrevented);
    assertEquals('Ask Google', input.placeholder);
    assertEquals('What is this?', input.value);
    assertEquals(
        'Google Search',
        overlay.shadowRoot.querySelector('#endpointLiveRegion')
            ?.textContent?.trim());
    assertEquals(1, handler.getCallCount('setActivePromptEndpoint'));
    assertEquals(
        PromptEndpointId.kGoogleSearch,
        handler.getArgs('setActivePromptEndpoint')[0]);
    assertEquals(
        initialSuggestionCalls + 1,
        handler.getCallCount('getSuggestedActions'));

    // Shift+Tab cycles backward: Google Search -> Gemini -> Google Search.
    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', shiftKey: true, bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Gemini', input.placeholder);
    assertEquals(
        PromptEndpointId.kGemini,
        handler.getArgs('setActivePromptEndpoint').at(-1));

    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', shiftKey: true, bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Google', input.placeholder);
    assertEquals(
        PromptEndpointId.kGoogleSearch,
        handler.getArgs('setActivePromptEndpoint').at(-1));

    // Tab wraps back to Gemini, then Tab to Google Search and submit.
    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Google', input.placeholder);
    assertEquals(
        PromptEndpointId.kGoogleSearch,
        handler.getArgs('setActivePromptEndpoint').at(-1));

    input.dispatchEvent(
        new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
    assertEquals(1, handler.getCallCount('submitPrompt'));
    assertEquals('What is this?', handler.getArgs('submitPrompt')[0]);
  });

  test('ClickingEndpointIconDoesNotSwitchEndpoints', async () => {
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const endpointIcon =
        overlay.shadowRoot.querySelector<HTMLElement>('#endpointIcon')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    input.blur();
    assertNotEquals(input, overlay.shadowRoot.activeElement);

    endpointIcon.click();
    await overlay.updateComplete;

    assertEquals('Ask Gemini', input.placeholder);
    assertEquals(0, handler.getCallCount('setActivePromptEndpoint'));
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  async function withReducedMotion(
      reducedMotion: boolean, fn: () => Promise<void>) {
    const origMatchMedia = window.matchMedia.bind(window);
    window.matchMedia = (query: string) => {
      if (query === '(prefers-reduced-motion: reduce)') {
        return {matches: reducedMotion} as MediaQueryList;
      }
      return origMatchMedia(query);
    };
    try {
      await fn();
    } finally {
      window.matchMedia = origMatchMedia;
    }
  }

  async function finishAllOverlayAnimations() {
    const animations = overlay.shadowRoot.getAnimations();
    animations.forEach(a => a.finish());
    await Promise.all(animations.map(a => a.finished));
    await waitAfterNextRender();
  }

  test('ClickingEndpointSwitcherButtonSwitchesAndFocusesInput', async () => {
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    input.value = 'Keep this text';

    let switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
        '.endpoint-switcher-button')!;
    assertTrue(!!switcherButton);
    assertEquals('Google Search', switcherButton.getAttribute('aria-label'));

    const mousedownEvent =
        new MouseEvent('mousedown', {bubbles: true, cancelable: true});
    switcherButton.dispatchEvent(mousedownEvent);
    assertTrue(mousedownEvent.defaultPrevented);

    // Move focus away from the input before clicking to verify observable
    // focus restoration back to `#promptInput`.
    switcherButton.focus();
    assertEquals(switcherButton, overlay.shadowRoot.activeElement);

    const initialSuggestionCalls = handler.getCallCount('getSuggestedActions');
    switcherButton.click();
    await overlay.updateComplete;

    assertEquals('Ask Google', input.placeholder);
    assertEquals('Keep this text', input.value);
    assertEquals(
        'Google Search',
        overlay.shadowRoot.querySelector('#endpointLiveRegion')
            ?.textContent?.trim());
    assertEquals(1, handler.getCallCount('setActivePromptEndpoint'));
    assertEquals(
        PromptEndpointId.kGoogleSearch,
        handler.getArgs('setActivePromptEndpoint')[0]);
    assertEquals(
        initialSuggestionCalls + 1,
        handler.getCallCount('getSuggestedActions'));
    assertEquals(input, overlay.shadowRoot.activeElement);

    // The circle button now represents Gemini; clicking switches back and
    // restores focus.
    switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
        '.endpoint-switcher-button')!;
    assertEquals('Gemini', switcherButton.getAttribute('aria-label'));
    switcherButton.focus();
    assertEquals(switcherButton, overlay.shadowRoot.activeElement);

    switcherButton.click();
    await overlay.updateComplete;

    assertEquals('Ask Gemini', input.placeholder);
    assertEquals(2, handler.getCallCount('setActivePromptEndpoint'));
    assertEquals(
        PromptEndpointId.kGemini,
        handler.getArgs('setActivePromptEndpoint')[1]);
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  test('ClickingNonAdjacentEndpointSwitcherButtonJumpsDirectly', async () => {
    await selectRegionForPrompt();
    const threeEndpoints: PromptEndpointInfo[] = [
      ...twoEndpoints(),
      {
        id: PromptEndpointId.kGemini,
        name: 'Third Endpoint',
        placeholder: 'Ask Third',
      },
    ];
    await setEndpoints(threeEndpoints, PromptEndpointId.kGemini);
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;

    let buttons = Array.from(overlay.shadowRoot.querySelectorAll<HTMLElement>(
        '.endpoint-switcher-button'));
    assertEquals(
        'Google Search,Third Endpoint',
        buttons.map(b => b.getAttribute('aria-label')).join());

    buttons[1]!.click();
    await overlay.updateComplete;

    assertEquals('Ask Third', input.placeholder);
    buttons = Array.from(overlay.shadowRoot.querySelectorAll<HTMLElement>(
        '.endpoint-switcher-button'));
    assertEquals(
        'Gemini,Google Search',
        buttons.map(b => b.getAttribute('aria-label')).join());
  });

  test('EscapeOnEndpointSwitcherButtonDismissesOverlay', async () => {
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
        '.endpoint-switcher-button')!;
    assertTrue(!!switcherButton);

    switcherButton.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
    assertEquals(1, handler.getCallCount('dismissOverlay'));
  });

  test('EndpointSwitchAnimatesSlideInAndCleansUp', async () => {
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
        '.endpoint-switcher-button')!;
    const initialPillRect = pill.getBoundingClientRect();
    const initialButtonRect = switcherButton.getBoundingClientRect();
    assertTrue(initialPillRect.width > 0);
    assertTrue(initialButtonRect.left >= initialPillRect.right);

    await withReducedMotion(false, async () => {
      switcherButton.click();
      await overlay.updateComplete;
      await Promise.resolve();

      const pillAnimations = pill.getAnimations();
      assertEquals(1, pillAnimations.length);
      const capAnim = pillAnimations[0]!;
      capAnim.pause();

      assertTrue(!!overlay.shadowRoot.querySelector('.searchbox-pill-ghost'));
      assertTrue(!!overlay.shadowRoot.querySelector('.searchbox-pill-spacer'));
      // Ghost must never duplicate element IDs.
      assertEquals(
          1, overlay.shadowRoot.querySelectorAll('#promptInput').length);
      assertEquals(
          1, overlay.shadowRoot.querySelectorAll('#endpointLiveRegion').length);

      // At t=0 the pill starts at the circle button's position on the right.
      capAnim.currentTime = 0;
      const startRect = pill.getBoundingClientRect();
      assertTrue(Math.abs(startRect.left - initialButtonRect.left) <= 2);
      assertTrue(Math.abs(startRect.width - initialButtonRect.width) <= 2);

      // Mid-animation the pill has slid partway left and expanded.
      capAnim.currentTime = 100;
      const midRect = pill.getBoundingClientRect();
      assertTrue(midRect.left < startRect.left);
      assertTrue(midRect.left > initialPillRect.left);
      assertTrue(midRect.width > startRect.width);
      assertTrue(midRect.width < initialPillRect.width);

      await finishAllOverlayAnimations();

      assertEquals(
          null, overlay.shadowRoot.querySelector('.searchbox-pill-ghost'));
      assertEquals(
          null, overlay.shadowRoot.querySelector('.searchbox-pill-spacer'));
      assertEquals('', pill.style.position);
    });
  });

  test('EndpointSwitchAnimatesSlideInFromLeftInRtl', async () => {
    overlay.dir = 'rtl';
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
        '.endpoint-switcher-button')!;
    const initialPillRect = pill.getBoundingClientRect();
    const initialButtonRect = switcherButton.getBoundingClientRect();
    assertTrue(initialButtonRect.right <= initialPillRect.left);

    await withReducedMotion(false, async () => {
      switcherButton.click();
      await overlay.updateComplete;
      await Promise.resolve();

      const pillAnimations = pill.getAnimations();
      assertEquals(1, pillAnimations.length);
      const capAnim = pillAnimations[0]!;
      capAnim.pause();

      // At t=0 the pill starts at the circle button on the left in RTL.
      capAnim.currentTime = 0;
      const startRect = pill.getBoundingClientRect();
      assertTrue(Math.abs(startRect.right - initialButtonRect.right) <= 2);
      assertTrue(Math.abs(startRect.width - initialButtonRect.width) <= 2);

      // Mid-animation the pill expands rightward toward its resting right edge.
      capAnim.currentTime = 100;
      const midRect = pill.getBoundingClientRect();
      assertTrue(midRect.right > startRect.right);
      assertTrue(midRect.right < initialPillRect.right);
      assertTrue(midRect.width > startRect.width);
      assertTrue(midRect.width < initialPillRect.width);

      await finishAllOverlayAnimations();

      assertEquals(
          null, overlay.shadowRoot.querySelector('.searchbox-pill-ghost'));
      assertEquals(
          null, overlay.shadowRoot.querySelector('.searchbox-pill-spacer'));
      assertEquals('', pill.style.position);
    });
  });

  test('EndpointSwitchAnimatesCircleButtonsWithThreeEndpoints', async () => {
    await selectRegionForPrompt();
    const threeEndpoints: PromptEndpointInfo[] = [
      ...twoEndpoints(),
      {
        id: PromptEndpointId.kGemini,
        name: 'Third Endpoint',
        placeholder: 'Ask Third',
      },
    ];
    await setEndpoints(threeEndpoints, PromptEndpointId.kGemini);

    await withReducedMotion(false, async () => {
      const buttonsBefore = overlay.shadowRoot.querySelectorAll<HTMLElement>(
          '.endpoint-switcher-button');
      assertEquals(2, buttonsBefore.length);
      // Click Google Search: Third Endpoint FLIP-slides toward the start edge
      // with no delay, while Gemini enters from the far end with a delay.
      buttonsBefore[0]!.click();
      await overlay.updateComplete;
      await Promise.resolve();

      const buttonsAfter =
          Array.from(overlay.shadowRoot.querySelectorAll<HTMLElement>(
              '.endpoint-switcher-button'));
      assertEquals(
          'Third Endpoint,Gemini',
          buttonsAfter.map(b => b.getAttribute('aria-label')).join());

      const flipAnims = buttonsAfter[0]!.getAnimations();
      const enterAnims = buttonsAfter[1]!.getAnimations();
      assertEquals(1, flipAnims.length);
      assertEquals(1, enterAnims.length);
      assertEquals(0, flipAnims[0]!.effect!.getTiming().delay);
      assertTrue(Number(enterAnims[0]!.effect!.getTiming().delay) > 0);

      await finishAllOverlayAnimations();

      assertEquals(
          0,
          overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost').length);
      assertEquals(
          0,
          overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer').length);
    });
  });

  test(
      'RapidEndpointSwitchCancelsInFlightAnimationWithoutLeaking', async () => {
        await selectRegionForPrompt();
        await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
        const pill =
            overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
        const input =
            overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;

        await withReducedMotion(false, async () => {
          input.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
          await overlay.updateComplete;
          await Promise.resolve();
          assertEquals(
              1,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost')
                  .length);
          assertEquals(
              1,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer')
                  .length);

          // Interrupt the in-flight animation with a second Tab switch.
          input.dispatchEvent(new KeyboardEvent(
              'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
          await overlay.updateComplete;
          await Promise.resolve();
          assertEquals(
              1,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost')
                  .length);
          assertEquals(
              1,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer')
                  .length);

          await finishAllOverlayAnimations();

          assertEquals('Ask Gemini', input.placeholder);
          assertEquals(
              0,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost')
                  .length);
          assertEquals(
              0,
              overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer')
                  .length);
          assertEquals('', pill.style.position);
        });
      });

  test('EndpointSwitchSkipsAnimationWithReducedMotion', async () => {
    await selectRegionForPrompt();
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;

    await withReducedMotion(true, async () => {
      input.dispatchEvent(new KeyboardEvent(
          'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
      await overlay.updateComplete;
      await Promise.resolve();

      assertEquals('Ask Google', input.placeholder);
      assertEquals(
          0,
          overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost').length);
      assertEquals(
          0,
          overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer').length);
      assertEquals(0, pill.getAnimations().length);
    });
  });

  test('EndpointSwitchAnimationCleansUpOnTeardown', async () => {
    await withReducedMotion(false, async () => {
      async function startInFlightSwitch() {
        await selectRegionForPrompt();
        await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
        const switcherButton = overlay.shadowRoot.querySelector<HTMLElement>(
            '.endpoint-switcher-button')!;
        switcherButton.click();
        await overlay.updateComplete;
        await Promise.resolve();
        assertEquals(
            1,
            overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost')
                .length);
        assertEquals(
            1,
            overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer')
                .length);
      }

      const assertCleanedUp = () => {
        assertEquals(
            0,
            overlay.shadowRoot.querySelectorAll('.searchbox-pill-ghost')
                .length);
        assertEquals(
            0,
            overlay.shadowRoot.querySelectorAll('.searchbox-pill-spacer')
                .length);
        const pill =
            overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill');
        if (pill) {
          assertEquals('', pill.style.position);
        }
      };

      // 1. Endpoint list update from browser cancels in-flight animation.
      await startInFlightSwitch();
      await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
      assertCleanedUp();

      // 2. Hiding the floating prompt cancels in-flight animation.
      await startInFlightSwitch();
      overlay.showFloatingPrompt = false;
      await overlay.updateComplete;
      assertCleanedUp();
      overlay.showFloatingPrompt = true;
      await overlay.updateComplete;

      // 3. Disabling the prompt box cancels in-flight animation.
      await startInFlightSwitch();
      overlay.enableSelectionOverlayPromptBox = false;
      await overlay.updateComplete;
      assertCleanedUp();
      overlay.enableSelectionOverlayPromptBox = true;
      await overlay.updateComplete;

      // 4. Disconnecting the overlay element cancels in-flight animation.
      await startInFlightSwitch();
      overlay.remove();
      assertCleanedUp();
    });
  });

  test('TabAndShiftTabCycleDirectionWithThreeEndpoints', async () => {
    const threeEndpoints: PromptEndpointInfo[] = [
      ...twoEndpoints(),
      {
        id: PromptEndpointId.kGemini,
        name: 'Third Endpoint',
        placeholder: 'Ask Third',
      },
    ];
    await setEndpoints(threeEndpoints, PromptEndpointId.kGemini);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    input.focus();
    assertEquals('Ask Gemini', input.placeholder);

    // Forward cycling: 0 -> 1 -> 2 -> 0.
    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Google', input.placeholder);

    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Third', input.placeholder);

    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Gemini', input.placeholder);

    // Backward cycling: 0 -> 2 -> 1 -> 0.
    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', shiftKey: true, bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Third', input.placeholder);

    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', shiftKey: true, bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Google', input.placeholder);

    input.dispatchEvent(new KeyboardEvent(
        'keydown',
        {key: 'Tab', shiftKey: true, bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Ask Gemini', input.placeholder);
  });

  test('SetPromptEndpointsUpdatesLiveRegionWithoutStealingFocus', async () => {
    // Give the overlay a real selection so `floatingPromptResizeObserver_`
    // keeps `showFloatingPrompt` true across async frames (`flushForTesting`).
    page.setPostRegionSelections([{
      id: REGION_ID,
      shape: {rect: {x: 0.5, y: 0.5, width: 0.2, height: 0.2}},
    }]);
    await page.$.flushForTesting();
    await waitAfterNextRender();
    assertTrue(overlay.showFloatingPrompt);

    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);

    const liveRegion =
        overlay.shadowRoot.querySelector<HTMLElement>('#endpointLiveRegion')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    assertEquals('', liveRegion.textContent?.trim());

    // Switch to Google Search via Tab -> announces "Google Search".
    input.focus();
    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Google Search', liveRegion.textContent?.trim());

    // Populate and focus an action chip after the `Tab`-triggered refetch
    // clears `suggestedActions`, then simulate `AdoptSession()` pinning
    // endpoints back to Gemini. Live region should announce "Gemini" and focus
    // must remain on the chip.
    overlay.suggestedActions = [createSuggestedAction('1', 'First chip')];
    await overlay.updateComplete;
    await waitAfterNextRender();
    assertTrue(overlay.showFloatingPrompt);
    const chip = overlay.shadowRoot.querySelector<HTMLElement>('.action-chip')!;
    chip.focus();
    assertEquals(chip, overlay.shadowRoot.activeElement);
    await setEndpoints([twoEndpoints()[0]!], PromptEndpointId.kGemini);
    assertEquals('Gemini', liveRegion.textContent?.trim());
    assertEquals(chip, overlay.shadowRoot.activeElement);

    // Re-sending endpoints with the same active endpoint clears stale text so
    // the next cycle announcement is not suppressed.
    await setEndpoints(twoEndpoints(), PromptEndpointId.kGemini);
    assertEquals('', liveRegion.textContent?.trim());
    assertEquals(chip, overlay.shadowRoot.activeElement);

    input.focus();
    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true}));
    await overlay.updateComplete;
    assertEquals('Google Search', liveRegion.textContent?.trim());
  });

  test('ArrowKeysNavigateBetweenInputAndActionChips', async () => {
    overlay.suggestedActions = [
      createSuggestedAction('1', 'First chip'),
      createSuggestedAction('2', 'Second chip'),
    ];
    overlay.promptAboveSelection = false;
    await overlay.updateComplete;

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const chips = Array.from(
        overlay.shadowRoot.querySelectorAll<HTMLElement>('.action-chip'));
    input.focus();
    assertEquals(input, overlay.shadowRoot.activeElement);

    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowDown', bubbles: true, cancelable: true}));
    assertEquals(chips[0], overlay.shadowRoot.activeElement);

    chips[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowDown', bubbles: true, cancelable: true}));
    assertEquals(chips[1], overlay.shadowRoot.activeElement);

    chips[1]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowUp', bubbles: true, cancelable: true}));
    assertEquals(chips[0], overlay.shadowRoot.activeElement);

    chips[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowUp', bubbles: true, cancelable: true}));
    assertEquals(input, overlay.shadowRoot.activeElement);

    // Modifier keys on arrow events must not hijack text selection / shortcuts.
    for (const modifier of ['shiftKey', 'ctrlKey', 'altKey', 'metaKey'] as
         const) {
      const event = new KeyboardEvent('keydown', {
        key: 'ArrowDown',
        [modifier]: true,
        bubbles: true,
        cancelable: true,
      });
      input.dispatchEvent(event);
      assertFalse(event.defaultPrevented);
      assertEquals(input, overlay.shadowRoot.activeElement);
    }

    // When the prompt box is positioned above the selection, arrow directions
    // flip (ArrowUp moves from input into chips; ArrowDown moves back).
    overlay.promptAboveSelection = true;
    await overlay.updateComplete;
    input.focus();

    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowUp', bubbles: true, cancelable: true}));
    assertEquals(chips[0], overlay.shadowRoot.activeElement);

    chips[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowUp', bubbles: true, cancelable: true}));
    assertEquals(chips[1], overlay.shadowRoot.activeElement);

    chips[1]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowDown', bubbles: true, cancelable: true}));
    assertEquals(chips[0], overlay.shadowRoot.activeElement);

    chips[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'ArrowDown', bubbles: true, cancelable: true}));
    assertEquals(input, overlay.shadowRoot.activeElement);

    // Modifier keys on arrow events targeting action chips must be ignored.
    chips[0]!.focus();
    for (const modifier of ['shiftKey', 'ctrlKey', 'altKey', 'metaKey'] as
         const) {
      const event = new KeyboardEvent('keydown', {
        key: 'ArrowDown',
        [modifier]: true,
        bubbles: true,
        cancelable: true,
      });
      chips[0]!.dispatchEvent(event);
      assertFalse(event.defaultPrevented);
      assertEquals(chips[0], overlay.shadowRoot.activeElement);
    }

    // Escape on an action chip dismisses the overlay.
    chips[0]!.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, cancelable: true}));
    assertEquals(1, handler.getCallCount('dismissOverlay'));
  });

  test('ArrowKeysIgnoredOnActionChipsWithoutPromptBox', async () => {
    overlay.enableSelectionOverlayPromptBox = false;
    overlay.enableSelectionOverlayPrompt = true;
    overlay.suggestedActions = [
      createSuggestedAction('1', 'First chip'),
      createSuggestedAction('2', 'Second chip'),
    ];
    overlay.promptAboveSelection = false;
    await overlay.updateComplete;

    const chips = Array.from(
        overlay.shadowRoot.querySelectorAll<HTMLElement>('.action-chip'));
    chips[0]!.focus();
    const upEvent = new KeyboardEvent(
        'keydown', {key: 'ArrowUp', bubbles: true, cancelable: true});
    chips[0]!.dispatchEvent(upEvent);
    assertFalse(upEvent.defaultPrevented);
    assertEquals(chips[0], overlay.shadowRoot.activeElement);
  });

  test('SingleEndpointTabDoesNotPreventDefault', async () => {
    await setEndpoints([twoEndpoints()[0]!], PromptEndpointId.kGemini);
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const endpointIcon =
        overlay.shadowRoot.querySelector<HTMLElement>('#endpointIcon')!;
    assertEquals('true', endpointIcon.getAttribute('aria-hidden'));
    assertFalse(endpointIcon.hasAttribute('role'));
    assertFalse(endpointIcon.hasAttribute('title'));
    assertFalse(input.hasAttribute('aria-description'));
    assertFalse(input.hasAttribute('aria-keyshortcuts'));
    assertEquals(
        0,
        overlay.shadowRoot.querySelectorAll('.endpoint-switcher-button')
            .length);

    input.focus();
    const tabEvent = new KeyboardEvent(
        'keydown', {key: 'Tab', bubbles: true, cancelable: true});
    input.dispatchEvent(tabEvent);
    assertFalse(tabEvent.defaultPrevented);

    await setEndpoints(twoEndpoints(), PromptEndpointId.kGoogleSearch);
    assertEquals('true', endpointIcon.getAttribute('aria-hidden'));
    assertFalse(endpointIcon.hasAttribute('role'));
    assertEquals(
        1,
        overlay.shadowRoot.querySelectorAll('.endpoint-switcher-button')
            .length);
    assertEquals('Tab Shift+Tab', input.getAttribute('aria-keyshortcuts'));
  });

  async function setSelection() {
    page.setPostRegionSelections([{
      id: REGION_ID,
      shape: {rect: {x: 0.2, y: 0.2, width: 0.2, height: 0.2}},
    }]);
    await page.$.flushForTesting();
    await microtasksFinished();
  }

  async function setVoiceInputAvailable(available: boolean) {
    if (available && !overlay.activeSelection) {
      await setSelection();
    }
    page.setVoiceInputAvailable(available);
    await page.$.flushForTesting();
    await overlay.updateComplete;
  }

  function lastVoiceSession(): TestVoiceInputSession {
    assertTrue(voiceSessions.length > 0);
    return voiceSessions[voiceSessions.length - 1]!;
  }

  async function sendVoiceTranscript(
      transcript: string, session: TestVoiceInputSession = lastVoiceSession()) {
    session.client.onTranscribed(transcript);
    await microtasksFinished();
  }

  async function sendVoiceCancelled(
      session: TestVoiceInputSession = lastVoiceSession()) {
    session.client.onCancelled();
    await microtasksFinished();
  }

  test('VoiceInputButtonVisibility', async () => {
    assertEquals(null, overlay.shadowRoot.querySelector('#voiceInputButton'));
    assertEquals(
        null, overlay.shadowRoot.querySelector('#stopVoiceInputButton'));

    await setVoiceInputAvailable(true);
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;
    assertTrue(!!voiceButton);
    assertTrue(!!stopButton);
    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);

    await setVoiceInputAvailable(false);
    assertEquals(null, overlay.shadowRoot.querySelector('#voiceInputButton'));
    assertEquals(
        null, overlay.shadowRoot.querySelector('#stopVoiceInputButton'));
  });

  test('VoiceInputStopInsertsTranscriptWithoutSubmitting', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;

    voiceButton.click();
    await overlay.updateComplete;

    assertEquals(1, handler.getCallCount('startVoiceInput'));
    assertTrue(voiceButton.hidden);
    assertFalse(stopButton.hidden);
    assertFalse(submitButton.hidden);
    assertTrue(input.readOnly);
    assertEquals(
        loadTimeData.getString('voiceInputListening'), input.placeholder);

    stopButton.click();
    await microtasksFinished();
    assertEquals(1, lastVoiceSession().stopCount);
    assertTrue(stopButton.hasAttribute('disabled'));
    assertTrue(submitButton.hasAttribute('disabled'));

    await sendVoiceTranscript('Explain this chart');

    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertFalse(input.readOnly);
    assertEquals('Explain this chart', input.value);
    assertEquals(0, handler.getCallCount('submitPrompt'));

    // Starting and stopping again appends cleanly to existing input text.
    voiceButton.click();
    await overlay.updateComplete;
    stopButton.click();
    await microtasksFinished();
    assertEquals(1, lastVoiceSession().stopCount);
    await sendVoiceTranscript('in detail');

    assertEquals('Explain this chart in detail', input.value);
    assertEquals(0, handler.getCallCount('submitPrompt'));
  });

  test('VoiceInputEnterSubmitsWithoutInsertingIntoInput', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.click();
    await waitAfterNextRender();
    stopButton.focus();

    stopButton.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Enter', bubbles: true, composed: true}));
    await waitAfterNextRender();

    assertEquals(1, lastVoiceSession().stopCount);
    await sendVoiceTranscript('What is shown here');

    assertEquals('', input.value);
    assertEquals(1, handler.getCallCount('submitPrompt'));
    assertEquals('What is shown here', handler.getArgs('submitPrompt')[0]);
    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
  });

  test('VoiceInputSubmitButtonSubmitsWithoutInsertingIntoInput', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;

    voiceButton.click();
    await overlay.updateComplete;

    submitButton.click();
    await microtasksFinished();
    assertEquals(1, lastVoiceSession().stopCount);

    await sendVoiceTranscript('Summarize this section');

    assertEquals('', input.value);
    assertEquals(1, handler.getCallCount('submitPrompt'));
    assertEquals('Summarize this section', handler.getArgs('submitPrompt')[0]);
  });

  test('VoiceInputSubmitDisabledUntilPageContextReceived', async () => {
    await setVoiceInputAvailable(true);

    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;

    voiceButton.click();
    await overlay.updateComplete;

    assertFalse(submitButton.hidden);
    assertTrue(submitButton.hasAttribute('disabled'));
    submitButton.click();
    document.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Enter', bubbles: true, composed: true}));
    await microtasksFinished();
    assertEquals(0, lastVoiceSession().stopCount);

    await receivePageContext();
    assertFalse(submitButton.hasAttribute('disabled'));
    document.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Enter', bubbles: true, composed: true}));
    await microtasksFinished();
    assertEquals(1, lastVoiceSession().stopCount);
  });

  test('VoiceInputEscapeCancelsWithoutDismissingOverlay', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.click();
    await overlay.updateComplete;
    const firstSession = lastVoiceSession();

    input.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, composed: true}));
    await microtasksFinished();

    assertTrue(firstSession.disconnected);
    assertEquals(0, handler.getCallCount('dismissOverlay'));
    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertEquals('', input.value);

    // Pressing Escape while finalizing also disconnects the session without
    // inserting or submitting, even if a stale transcription arrives
    // afterwards.
    voiceButton.click();
    await overlay.updateComplete;
    const secondSession = lastVoiceSession();
    stopButton.click();
    await microtasksFinished();

    document.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, composed: true}));
    await microtasksFinished();
    assertTrue(secondSession.disconnected);
    assertEquals(0, handler.getCallCount('dismissOverlay'));

    await sendVoiceTranscript('Should be ignored', secondSession);
    assertEquals('', input.value);
    assertEquals(0, handler.getCallCount('submitPrompt'));
  });

  test('VoiceInputCancelledFromBrowserExitsVoiceMode', async () => {
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.click();
    await overlay.updateComplete;
    assertTrue(voiceButton.hidden);

    await sendVoiceCancelled();

    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertFalse(input.readOnly);
    assertEquals('', input.value);
    assertEquals(0, handler.getCallCount('submitPrompt'));
  });

  test('VoiceInputIgnoresStaleCallbacksFromSupersededSession', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    // Start session 1, finalize it, then cancel via Escape.
    voiceButton.click();
    await overlay.updateComplete;
    const firstSession = lastVoiceSession();
    stopButton.click();
    await microtasksFinished();
    assertEquals(1, firstSession.stopCount);
    document.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, composed: true}));
    await microtasksFinished();
    assertTrue(firstSession.disconnected);

    // Immediately start session 2 with its own Mojo pipes.
    voiceButton.click();
    await overlay.updateComplete;
    const secondSession = lastVoiceSession();
    assertNotEquals(firstSession, secondSession);
    assertTrue(voiceButton.hidden);
    assertFalse(stopButton.hidden);

    // Stale cancellation and transcript callbacks on session 1's client pipe
    // must not reset or mutate active session 2.
    await sendVoiceCancelled(firstSession);
    assertTrue(voiceButton.hidden);
    assertFalse(stopButton.hidden);

    await sendVoiceTranscript('stale transcript', firstSession);
    assertTrue(voiceButton.hidden);
    assertFalse(stopButton.hidden);
    assertEquals('', input.value);

    // Stopping and completing session 2 applies normally.
    stopButton.click();
    await microtasksFinished();
    assertEquals(1, secondSession.stopCount);
    await sendVoiceTranscript('fresh transcript', secondSession);
    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertEquals('fresh transcript', input.value);
  });

  test('VoiceInputEmptyOrUnreadySubmitRestoresFocusToPromptInput', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;

    // Empty transcript on SUBMIT returns focus to `#promptInput`.
    voiceButton.click();
    await waitAfterNextRender();
    submitButton.focus();
    submitButton.click();
    await waitAfterNextRender();
    await sendVoiceTranscript('   ');

    assertEquals(0, handler.getCallCount('submitPrompt'));
    assertFalse(voiceButton.hidden);
    assertEquals(input, overlay.shadowRoot.activeElement);

    // Losing pageContextReceived before SUBMIT finishes also restores focus.
    voiceButton.click();
    await waitAfterNextRender();
    submitButton.focus();
    submitButton.click();
    await waitAfterNextRender();
    overlay.pageContextReceived = false;
    await overlay.updateComplete;
    await sendVoiceTranscript('spoken prompt');

    assertEquals(0, handler.getCallCount('submitPrompt'));
    assertFalse(voiceButton.hidden);
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  test('VoiceInputCancelledWhenSuggestedActionClicked', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    // Clicking a handoff chip resets voice input UI and leaves session-pipe
    // teardown to `executeSuggestedAction()` on the browser side.
    overlay.suggestedActions = [createSuggestedAction('1', 'Ask Gemini')];
    await overlay.updateComplete;

    voiceButton.click();
    await overlay.updateComplete;
    const handoffSession = lastVoiceSession();
    assertTrue(voiceButton.hidden);

    overlay.shadowRoot.querySelector<HTMLElement>('.action-chip')!.click();
    await microtasksFinished();

    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertEquals(1, handler.getCallCount('executeSuggestedAction'));
    assertFalse(handoffSession.disconnected);

    // Clicking an inline-fulfillment chip immediately disconnects the voice
    // session pipe before async card loading completes.
    const fakeCard = 'fake_card.js';
    let resolveCard!: () => void;
    const host = overlay.shadowRoot.querySelector<InlineFulfillmentHostElement>(
        '#inlineFulfillmentHost')!;
    host.loaders = new Map([[
      fakeCard,
      () => {
        return new Promise(resolve => {
          resolveCard = () => {
            resolve({
              create: () => {
                return {
                  element: document.createElement('div'),
                  interfaceName: GenericAssociatedInterface.$interfaceName,
                  remote: new GenericAssociatedInterfaceRemote(),
                };
              },
            });
          };
        });
      },
    ]]);
    overlay.suggestedActions = [{
      id: '2',
      title: 'Explain',
      icon: SuggestedActionIcon.kNone,
      action: {inlineFulfillment: {resourceName: fakeCard}},
    }];
    await overlay.updateComplete;

    voiceButton.click();
    await overlay.updateComplete;
    const inlineSession = lastVoiceSession();
    assertTrue(voiceButton.hidden);

    overlay.shadowRoot.querySelector<HTMLElement>('.action-chip')!.click();
    await microtasksFinished();

    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertTrue(inlineSession.disconnected);
    assertEquals(1, handler.getCallCount('executeSuggestedAction'));

    resolveCard();
    await microtasksFinished();
    assertEquals(2, handler.getCallCount('executeSuggestedAction'));
  });

  test('VoiceInputClientDisconnectResetsVoiceMode', async () => {
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.click();
    await waitAfterNextRender();
    assertTrue(voiceButton.hidden);
    assertEquals(stopButton, overlay.shadowRoot.activeElement);

    // Dropping the browser-side `VoiceInputClient` pipe without calling
    // `onCancelled()` still resets the WebUI and restores prompt focus.
    lastVoiceSession().client.$.close();
    await microtasksFinished();

    assertFalse(voiceButton.hidden);
    assertTrue(stopButton.hidden);
    assertFalse(input.readOnly);
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  test('VoiceInputFocusMovesToStopButtonAndRestoresOnCancel', async () => {
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.focus();
    voiceButton.click();
    await waitAfterNextRender();
    assertEquals(stopButton, overlay.shadowRoot.activeElement);

    // Cancelling via Escape while `#stopVoiceInputButton` is focused restores
    // focus to `#promptInput`.
    stopButton.dispatchEvent(new KeyboardEvent(
        'keydown', {key: 'Escape', bubbles: true, composed: true}));
    await microtasksFinished();
    assertEquals(input, overlay.shadowRoot.activeElement);

    // Cancelling from the browser while `#stopVoiceInputButton` is focused also
    // restores focus to `#promptInput`.
    voiceButton.click();
    await waitAfterNextRender();
    assertEquals(stopButton, overlay.shadowRoot.activeElement);
    await sendVoiceCancelled();
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  test('VoiceInputFocusMovesToPromptOnFinish', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;
    const submitButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#submitPromptButton')!;

    // Clicking `#stopVoiceInputButton` while focused moves focus to
    // `#promptInput` before the button becomes disabled in FINALIZING.
    voiceButton.click();
    await waitAfterNextRender();
    assertEquals(stopButton, overlay.shadowRoot.activeElement);
    stopButton.click();
    await overlay.updateComplete;
    assertEquals(input, overlay.shadowRoot.activeElement);
    await sendVoiceCancelled();

    // Clicking `#submitPromptButton` while focused also moves focus to
    // `#promptInput` before the button becomes disabled in FINALIZING.
    voiceButton.click();
    await waitAfterNextRender();
    submitButton.focus();
    assertEquals(submitButton, overlay.shadowRoot.activeElement);
    submitButton.click();
    await overlay.updateComplete;
    assertEquals(input, overlay.shadowRoot.activeElement);
    await sendVoiceCancelled();
  });

  test('VoiceInputUnavailableMidSessionResetsAndHidesButton', async () => {
    await setVoiceInputAvailable(true);

    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;
    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const stopButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#stopVoiceInputButton')!;

    voiceButton.click();
    await waitAfterNextRender();
    const session = lastVoiceSession();
    assertTrue(voiceButton.hidden);
    assertFalse(stopButton.hidden);
    assertTrue(input.readOnly);
    assertEquals(stopButton, overlay.shadowRoot.activeElement);

    await setVoiceInputAvailable(false);
    await microtasksFinished();

    assertTrue(session.disconnected);
    assertEquals(null, overlay.shadowRoot.querySelector('#voiceInputButton'));
    assertEquals(
        null, overlay.shadowRoot.querySelector('#stopVoiceInputButton'));
    assertFalse(input.readOnly);
    assertEquals(input, overlay.shadowRoot.activeElement);
  });

  test('VoiceInputEnterIgnoredOnOtherControlsAndWithModifiers', async () => {
    await receivePageContext();
    await setVoiceInputAvailable(true);
    overlay.suggestedActions = [createSuggestedAction('1', 'Ask Gemini')];
    await overlay.updateComplete;

    const voiceButton =
        overlay.shadowRoot.querySelector<HTMLElement>('#voiceInputButton')!;
    const chip = overlay.shadowRoot.querySelector<HTMLElement>('.action-chip')!;

    voiceButton.click();
    await waitAfterNextRender();
    const session = lastVoiceSession();

    // Modified Enter presses (e.g. Ctrl+Enter) must be ignored.
    const modifiedEnter = new KeyboardEvent('keydown', {
      key: 'Enter',
      ctrlKey: true,
      bubbles: true,
      cancelable: true,
      composed: true,
    });
    document.dispatchEvent(modifiedEnter);
    await microtasksFinished();
    assertFalse(modifiedEnter.defaultPrevented);
    assertEquals(0, session.stopCount);

    // Pressing Enter on another interactive control (e.g. an action chip) must
    // activate that control rather than stopping/submitting voice dictation.
    chip.focus();
    const chipEnter = new KeyboardEvent(
        'keydown',
        {key: 'Enter', bubbles: true, cancelable: true, composed: true});
    chip.dispatchEvent(chipEnter);
    await microtasksFinished();
    assertEquals(0, session.stopCount);
    assertEquals(1, handler.getCallCount('executeSuggestedAction'));
  });

  test('SuggestionsOrderBelowAndAboveInputBox', async () => {
    overlay.suggestedActions = [
      createSuggestedAction('1', 'First suggestion'),
      createSuggestedAction('2', 'Second suggestion'),
    ];
    overlay.promptAboveSelection = false;
    await overlay.updateComplete;

    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const chips = Array.from(
        overlay.shadowRoot.querySelectorAll<HTMLElement>('.action-chip'));
    assertEquals(2, chips.length);

    let pillRect = pill.getBoundingClientRect();
    let chip0Rect = chips[0]!.getBoundingClientRect();
    let chip1Rect = chips[1]!.getBoundingClientRect();

    // When input box is below selection, suggestions appear below the input box
    // with the first suggestion closest to the input box.
    assertLE(pillRect.bottom, chip0Rect.top);
    assertLE(chip0Rect.bottom, chip1Rect.top);

    overlay.promptAboveSelection = true;
    await overlay.updateComplete;

    pillRect = pill.getBoundingClientRect();
    chip0Rect = chips[0]!.getBoundingClientRect();
    chip1Rect = chips[1]!.getBoundingClientRect();

    // When input box is above selection, suggestions appear above the input box
    // with the first suggestion closest to the input box (and last at the top).
    assertLE(chip1Rect.bottom, chip0Rect.top);
    assertLE(chip0Rect.bottom, pillRect.top);
  });

  test('SuggestionChipWidthAndSingleLineEllipsis', async () => {
    overlay.suggestedActions = [
      createSuggestedAction('1', 'Short'),
      createSuggestedAction(
          '2',
          'A longer suggestion title that is truncated with an ellipsis on a single line'),
    ];
    await overlay.updateComplete;

    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const chips = Array.from(
        overlay.shadowRoot.querySelectorAll<HTMLElement>('.action-chip'));
    assertEquals(2, chips.length);

    const pillRect = pill.getBoundingClientRect();
    const chip0Rect = chips[0]!.getBoundingClientRect();
    const chip1Rect = chips[1]!.getBoundingClientRect();

    // No chip can exceed the width of the input box.
    assertLE(chip0Rect.width, pillRect.width);
    assertEquals(pillRect.width, chip1Rect.width);

    // Both chips remain a single line (32px tall), with long text ellipsised.
    assertEquals(32, Math.round(chip0Rect.height));
    assertEquals(32, Math.round(chip1Rect.height));

    const label1 = chips[1]!.querySelector<HTMLElement>('.chip-label')!;
    assertEquals('ellipsis', getComputedStyle(label1).textOverflow);
    assertTrue(label1.scrollWidth > label1.clientWidth);
  });

  test('SearchboxPillUsesThemeColors', () => {
    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    const input =
        overlay.shadowRoot.querySelector<HTMLInputElement>('#promptInput')!;

    document.documentElement.style.setProperty(
        '--cr-fallback-color-surface', 'rgb(31, 31, 31)');
    document.documentElement.style.setProperty(
        '--cr-primary-text-color', 'rgb(227, 227, 227)');

    assertEquals('rgb(31, 31, 31)', getComputedStyle(pill).backgroundColor);
    assertEquals('rgb(227, 227, 227)', getComputedStyle(input).color);

    document.documentElement.style.removeProperty(
        '--cr-fallback-color-surface');
    document.documentElement.style.removeProperty('--cr-primary-text-color');
  });

  test('ResizeObserverHidingPromptWithoutSelectionDoesNotLoop', async () => {
    assertTrue(overlay.showFloatingPrompt);
    // Wait for the initial ResizeObserver pass (which defers hiding to the
    // next frame to avoid a ResizeObserver loop error) and the deferred hide.
    await waitAfterNextRender();
    await waitAfterNextRender();
    assertFalse(overlay.showFloatingPrompt);
  });
});

function fakeScreenshotBitmap(
    width: number, height: number): BitmapMappedFromTrustedProcess {
  return {
    imageInfo: {
      width,
      height,
      colorType: 0,
      alphaType: 0,
      colorTransferFunction: [],
      colorToXyzMatrix: [],
    },
    pixelData: {bytes: Array(4 * width * height).fill(0)} as BigBuffer,
    uNUSEDRowBytes: BigInt(0),
  };
}

const LEFT_BUTTON = 0;
const RIGHT_BUTTON = 2;

function pointerEvent(
    type: string, x: number, y: number, button: number,
    pointerType: string = 'mouse', pointerId: number = 1,
    isPrimary: boolean = true): PointerEvent {
  return new PointerEvent(type, {
    pointerId,
    pointerType,
    bubbles: true,
    composed: true,
    button,
    clientX: x,
    clientY: y,
    isPrimary,
  });
}

// Region ids are tokens: 32 hex digits.
const REGION_ID = '0123456789ABCDEF0123456789ABCDEF';
const REGION_ID_2 = 'FEDCBA9876543210FEDCBA9876543210';

suite('GlicSelectionOverlayClick', () => {
  let overlay: GlicSelectionOverlayElement;
  let handler: TestMock<SelectionOverlayPageHandlerRemote>&
      SelectionOverlayPageHandlerRemote;
  let page: SelectionOverlayPageRemote;

  // Converts a point given as a fraction of the overlay to client coordinates.
  function toClient(x: number, y: number): {x: number, y: number} {
    const rect = overlay.getBoundingRect();
    return {x: rect.left + x * rect.width, y: rect.top + y * rect.height};
  }

  async function click(x: number, y: number, button: number = LEFT_BUTTON) {
    const point = toClient(x, y);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', point.x, point.y, button));
    overlay.dispatchEvent(pointerEvent('pointerup', point.x, point.y, button));
    await microtasksFinished();
  }

  async function dragPath(
      points: Array<{x: number, y: number}>, button: number = LEFT_BUTTON,
      pointerType: string = 'mouse') {
    assertTrue(points.length >= 2);
    const first = toClient(points[0]!.x, points[0]!.y);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', first.x, first.y, button, pointerType));
    let last = first;
    for (let i = 1; i < points.length; i++) {
      last = toClient(points[i]!.x, points[i]!.y);
      overlay.dispatchEvent(
          pointerEvent('pointermove', last.x, last.y, button, pointerType));
      // Pointer moves are handled once per frame.
      await waitAfterNextRender();
    }
    overlay.dispatchEvent(
        pointerEvent('pointerup', last.x, last.y, button, pointerType));
    await microtasksFinished();
  }

  async function drag(
      fromX: number, fromY: number, toX: number, toY: number,
      button: number = LEFT_BUTTON) {
    await dragPath([{x: fromX, y: fromY}, {x: toX, y: toY}], button);
  }

  // Answers as the browser does once it holds the regions with `ids`.
  async function setRegions(ids: string[]) {
    page.setPostRegionSelections(ids.map((id, i) => {
      return {
        id,
        shape: {rect: {x: 0.1 + 0.4 * i, y: 0.2, width: 0.2, height: 0.2}},
      };
    }));
    await page.$.flushForTesting();
    await microtasksFinished();
  }

  async function setRegion(id: string) {
    await setRegions([id]);
  }

  async function showOverlay(
      enablePromptBox: boolean,
      {lineSelection = false, lineSelectionForTouch = false} = {}) {
    loadTimeData.overrideValues({
      enableSelectionOverlayPromptBox: enablePromptBox,
      enableShimmer: false,
      lineSelection,
      lineSelectionForTouch,
      pageScrollbarWidth: 0,
    });
    overlay = document.createElement('glic-selection-overlay');
    // The overlay fills its parent. Give it the viewport, as in the browser,
    // or its size keeps changing and drags land in the wrong place.
    overlay.style.position = 'fixed';
    overlay.style.inset = '0';
    document.body.appendChild(overlay);
    page.screenshotReceived(fakeScreenshotBitmap(100, 100));
    await page.$.flushForTesting();
    while (overlay.getBoundingRect().width === 0 ||
           overlay.getBoundingRect().height === 0) {
      await waitAfterNextRender();
    }
    // Wait for `SelectionOverlayBaseLitElement`'s ResizeObserver-scheduled
    // `handleResize` rAF and `PostSelectionRendererElement`'s deferred resize
    // rAF to settle so `selectionOverlayRect` does not change mid-test.
    await waitAfterNextRender();
    await waitAfterNextRender();
    await waitAfterNextRender();
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(SelectionOverlayPageHandlerRemote);
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    page = remote;
    SelectionOverlayBaseHandler.setInstance(
        new SelectionOverlayBaseHandlerImpl());
    ScreenshotBitmapBrowserProxyImpl.setInstance(
        new ScreenshotBitmapBrowserProxyImpl());
  });

  test('ClickWithoutRegionDoesNothing', async () => {
    await showOverlay(/*enablePromptBox=*/ true);

    await click(0.5, 0.5);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('ClickWithRegionDoesNotDismiss', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    await setRegion(REGION_ID);
    assertTrue(overlay.showFloatingPrompt);

    await click(0.8, 0.8);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
    assertTrue(overlay.showFloatingPrompt);

    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;
    await click(0.8, 0.8);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
    assertTrue(overlay.showFloatingPrompt);
  });

  test('LeftDragReplacesRegion', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    page.setSidePanelOpen(true);
    page.setInteractionOptions({
      hideHandles: true,
      skipIntroAnimation: true,
    });
    await setRegion(REGION_ID);
    assertTrue(overlay.hideHandles);

    await drag(0.5, 0.5, 0.7, 0.7);

    assertFalse(overlay.hideHandles);
    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertEquals(REGION_ID, handler.getArgs('adjustRegion')[0][0].id);
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('RightDragAddsRegionWithSidePanelOpen', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    page.setSidePanelOpen(true);
    await setRegion(REGION_ID);

    await drag(0.5, 0.5, 0.7, 0.7, RIGHT_BUTTON);

    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertNotEquals(REGION_ID, handler.getArgs('adjustRegion')[0][0].id);
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('RightDragIgnoredWithSidePanelClosed', async () => {
    await showOverlay(/*enablePromptBox=*/ true);

    await drag(0.1, 0.1, 0.3, 0.3, RIGHT_BUTTON);
    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));

    await setRegion(REGION_ID);
    await drag(0.5, 0.5, 0.7, 0.7, RIGHT_BUTTON);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('RightClickWithRegionDoesNothing', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    page.setSidePanelOpen(true);
    await setRegion(REGION_ID);

    await click(0.8, 0.8, RIGHT_BUTTON);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('ContextMenuBlockedWithPromptBox', async () => {
    await showOverlay(/*enablePromptBox=*/ true);

    const event =
        new MouseEvent('contextmenu', {bubbles: true, cancelable: true});
    overlay.dispatchEvent(event);

    assertTrue(event.defaultPrevented);
  });

  test('DragWithRegionAndSidePanelClosedDoesNotDismiss', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    await setRegion(REGION_ID);

    await drag(0.5, 0.5, 0.7, 0.7);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
    assertTrue(overlay.showFloatingPrompt);
  });

  test('ClickWithRegionWithoutPromptBoxDismisses', async () => {
    await showOverlay(/*enablePromptBox=*/ false);
    await setRegion(REGION_ID);

    await click(0.8, 0.8);

    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertEquals(1, handler.getCallCount('dismissOverlay'));
  });

  test(
      'DragWithRegionAndSidePanelClosedWithoutPromptBoxDismisses', async () => {
        await showOverlay(/*enablePromptBox=*/ false);
        await setRegion(REGION_ID);

        await drag(0.5, 0.5, 0.7, 0.7);

        assertEquals(0, handler.getCallCount('adjustRegion'));
        assertEquals(1, handler.getCallCount('dismissOverlay'));
      });

  test('CursorDefaultWithRegionAndSidePanelClosed', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    overlay.$.selectionOverlay.dispatchEvent(new PointerEvent('pointerenter'));
    await overlay.updateComplete;

    assertEquals(
        'crosshair', getComputedStyle(overlay.$.selectionOverlay).cursor);
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    await drag(0.1, 0.1, 0.3, 0.3);
    await waitAfterNextRender();
    overlay.$.selectionOverlay.dispatchEvent(new PointerEvent('pointerenter'));
    await overlay.updateComplete;
    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertEquals(
        'default', getComputedStyle(overlay.$.selectionOverlay).cursor);
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;
    assertEquals(
        'crosshair', getComputedStyle(overlay.$.selectionOverlay).cursor);
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    page.setSidePanelOpen(false);
    await page.$.flushForTesting();
    await overlay.updateComplete;
    assertEquals(
        'default', getComputedStyle(overlay.$.selectionOverlay).cursor);
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);
  });

  test('DragAddsRegionWithoutPromptBox', async () => {
    await showOverlay(/*enablePromptBox=*/ false);
    page.setSidePanelOpen(true);
    await setRegion(REGION_ID);

    await drag(0.5, 0.5, 0.7, 0.7);

    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertNotEquals(REGION_ID, handler.getArgs('adjustRegion')[0][0].id);
  });

  test('ClickSelectsAreaWithoutPromptBox', async () => {
    await showOverlay(/*enablePromptBox=*/ false);

    await click(0.5, 0.5);

    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertEquals(0, handler.getCallCount('dismissOverlay'));
  });

  test('MultipleRegionsHidePromptAndSuggestions', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    await setRegion(REGION_ID);
    overlay.showFloatingPrompt = true;
    overlay.suggestedActions = [{title: 'Explain'} as SuggestedAction];

    await setRegions([REGION_ID, REGION_ID_2]);

    assertFalse(overlay.showFloatingPrompt);
    assertEquals(0, overlay.suggestedActions.length);
  });

  test('NoSuggestionsFetchedWithMultipleRegions', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    page.setSidePanelOpen(true);
    await setRegions([REGION_ID, REGION_ID_2]);
    const fetches = handler.getCallCount('getSuggestedActions');

    await drag(0.5, 0.5, 0.7, 0.7);

    assertEquals(fetches, handler.getCallCount('getSuggestedActions'));
    assertFalse(overlay.showFloatingPrompt);
  });

  test('BackToOneRegionFetchesSuggestions', async () => {
    await showOverlay(/*enablePromptBox=*/ true);
    await setRegions([REGION_ID, REGION_ID_2]);
    const fetches = handler.getCallCount('getSuggestedActions');

    await setRegion(REGION_ID);

    assertEquals(fetches + 1, handler.getCallCount('getSuggestedActions'));
  });

  test('TouchAndPenDragSelectPolylineWhenEnabled', async () => {
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;

    assertEquals(
        'none', getComputedStyle(overlay.$.selectionOverlay).touchAction);

    const path = [
      {x: 0.1, y: 0.1},
      {x: 0.2, y: 0.25},
      {x: 0.35, y: 0.3},
      {x: 0.4, y: 0.15},
    ];

    // Touch drag produces a polyline.
    await dragPath(path, LEFT_BUTTON, 'touch');
    assertEquals(1, handler.getCallCount('adjustRegion'));
    const touchTarget = handler.getArgs('adjustRegion')[0][0];
    assertTrue(!!touchTarget.shape.polyline);
    assertTrue(touchTarget.shape.polyline.length > 2);
    assertFalse(!!touchTarget.shape.rect);

    // Pen drag produces a polyline.
    await dragPath(path, LEFT_BUTTON, 'pen');
    assertEquals(2, handler.getCallCount('adjustRegion'));
    const penTarget = handler.getArgs('adjustRegion')[1][0];
    assertTrue(!!penTarget.shape.polyline);
    assertTrue(penTarget.shape.polyline.length > 2);
    assertFalse(!!penTarget.shape.rect);

    // Mouse drag on the same overlay still produces a rectangle.
    await dragPath(path, LEFT_BUTTON, 'mouse');
    assertEquals(3, handler.getCallCount('adjustRegion'));
    const mouseTarget = handler.getArgs('adjustRegion')[2][0];
    assertTrue(!!mouseTarget.shape.rect);
    assertFalse(!!mouseTarget.shape.polyline);
  });

  test('TouchDragSelectsRectWhenFlagDisabled', async () => {
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: false});

    await dragPath(
        [
          {x: 0.1, y: 0.1},
          {x: 0.2, y: 0.25},
          {x: 0.35, y: 0.3},
          {x: 0.4, y: 0.15},
        ],
        LEFT_BUTTON, 'touch');

    assertEquals(1, handler.getCallCount('adjustRegion'));
    const target = handler.getArgs('adjustRegion')[0][0];
    assertTrue(!!target.shape.rect);
    assertFalse(!!target.shape.polyline);
  });

  test('TouchTapAndShortDragCancelWithoutPromptBox', async () => {
    await showOverlay(
        /*enablePromptBox=*/ false,
        {lineSelection: false, lineSelectionForTouch: true});

    // Touch tap cancels instead of creating a rectangular tap region.
    const tap = toClient(0.5, 0.5);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', tap.x, tap.y, LEFT_BUTTON, 'touch'));
    overlay.dispatchEvent(
        pointerEvent('pointerup', tap.x, tap.y, LEFT_BUTTON, 'touch'));
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('adjustRegion'));

    // Short touch drag with <= 2 recorded points cancels instead of falling
    // back to a rectangle.
    await dragPath([{x: 0.2, y: 0.2}, {x: 0.3, y: 0.3}], LEFT_BUTTON, 'touch');
    assertEquals(0, handler.getCallCount('adjustRegion'));

    // Mouse click still creates a rectangular tap region.
    await click(0.5, 0.5);
    assertEquals(1, handler.getCallCount('adjustRegion'));
    const target = handler.getArgs('adjustRegion')[0][0];
    assertTrue(!!target.shape.rect);
    assertFalse(!!target.shape.polyline);
  });

  test('ClickClearsHideHandlesButCancelledTouchTapDoesNot', async () => {
    await showOverlay(
        /*enablePromptBox=*/ false,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    page.setInteractionOptions({
      hideHandles: true,
      skipIntroAnimation: true,
    });
    await setRegion(REGION_ID);
    assertTrue(overlay.hideHandles);

    // Cancelled touch tap keeps resize handles hidden on the existing region.
    const tap = toClient(0.5, 0.5);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', tap.x, tap.y, LEFT_BUTTON, 'touch'));
    overlay.dispatchEvent(
        pointerEvent('pointerup', tap.x, tap.y, LEFT_BUTTON, 'touch'));
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('adjustRegion'));
    assertTrue(overlay.hideHandles);

    // Mouse click creates a new region and unhides resize handles.
    await click(0.5, 0.5);
    assertEquals(1, handler.getCallCount('adjustRegion'));
    assertFalse(overlay.hideHandles);
  });

  test('MultiPointerEventsDoNotCorruptOrCancelActivePolyline', async () => {
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;

    // 1. Two-finger touch: secondary touch moves and lifts during finger 1's
    // drag without injecting points or prematurely committing the polyline.
    const p0 = toClient(0.1, 0.1);
    const p1 = toClient(0.2, 0.2);
    const p2 = toClient(0.3, 0.25);
    const p3 = toClient(0.35, 0.15);
    const far = toClient(0.9, 0.9);

    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch', 1, true));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch', 1, true));
    await waitAfterNextRender();

    // Interleave a secondary finger (pointerId 2, isPrimary false).
    overlay.dispatchEvent(pointerEvent(
        'pointerdown', far.x, far.y, LEFT_BUTTON, 'touch', 2, false));
    overlay.dispatchEvent(pointerEvent(
        'pointermove', far.x, far.y, LEFT_BUTTON, 'touch', 2, false));
    await waitAfterNextRender();
    overlay.dispatchEvent(pointerEvent(
        'pointerup', far.x, far.y, LEFT_BUTTON, 'touch', 2, false));
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('adjustRegion'));

    // Complete finger 1's polyline drag.
    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'touch', 1, true));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointermove', p3.x, p3.y, LEFT_BUTTON, 'touch', 1, true));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointerup', p3.x, p3.y, LEFT_BUTTON, 'touch', 1, true));
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('adjustRegion'));
    const touchPolyline = handler.getArgs('adjustRegion')[0][0].shape.polyline;
    assertTrue(!!touchPolyline);
    assertTrue(touchPolyline.length > 2);
    assertFalse(touchPolyline.some((pt: {x: number, y: number}) => pt.x > 0.8));

    // 2. Pen drag + resting palm (both have isPrimary = true per pointerType):
    // palm pointerdown and palm-rejection pointercancel must not throw or
    // cancel the active pen stroke.
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'pen', 1, true));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'pen', 1, true));
    await waitAfterNextRender();
    // Queue a pen rAF, then fire palm pointerdown + pointercancel in the same
    // frame before the rAF runs.
    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'pen', 1, true));
    overlay.dispatchEvent(pointerEvent(
        'pointerdown', far.x, far.y, LEFT_BUTTON, 'touch', 2, true));
    overlay.dispatchEvent(pointerEvent(
        'pointercancel', far.x, far.y, LEFT_BUTTON, 'touch', 2, true));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointermove', p3.x, p3.y, LEFT_BUTTON, 'pen', 1, true));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointerup', p3.x, p3.y, LEFT_BUTTON, 'pen', 1, true));
    await microtasksFinished();

    assertEquals(2, handler.getCallCount('adjustRegion'));
    const penPolyline = handler.getArgs('adjustRegion')[1][0].shape.polyline;
    assertTrue(!!penPolyline);
    assertTrue(penPolyline.length > 2);
    assertFalse(penPolyline.some((pt: {x: number, y: number}) => pt.x > 0.8));
  });

  test('TouchHidesFloatingCursorAndMouseRestoresIt', async () => {
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;

    // Mouse enter shows the floating cursor.
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'mouse'}));
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    // Touch enter, down, drag, and up keep the floating cursor hidden.
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'touch'}));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    const p0 = toClient(0.1, 0.1);
    const p1 = toClient(0.25, 0.25);
    const p2 = toClient(0.35, 0.15);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    overlay.dispatchEvent(
        pointerEvent('pointerup', p2.x, p2.y, LEFT_BUTTON, 'touch'));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    // Touch pointerleave does not clear mouse hover state; moving the mouse
    // restores the cursor immediately.
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerleave', {pointerType: 'touch'}));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'mouse'));
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    // Touch hides the cursor again, and pen pointerenter restores it directly
    // from touch-suppressed state.
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'touch'}));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'pen'}));
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    // Resting palm touch enter/move during an active pen drag does not hide
    // the pen cursor.
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'pen', 1, true));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'pen', 1, true));
    overlay.$.selectionOverlay.dispatchEvent(new PointerEvent(
        'pointerenter', {pointerType: 'touch', pointerId: 2, isPrimary: true}));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'touch', 2, true));
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);
    overlay.dispatchEvent(
        pointerEvent('pointerup', p2.x, p2.y, LEFT_BUTTON, 'pen', 1, true));
    await microtasksFinished();

    // Incidental mouse pointerenter/move during an active touch drag does not
    // unhide the cursor during or immediately after touch-up.
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'touch'}));
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch', 1, true));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch', 1, true));
    overlay.$.selectionOverlay.dispatchEvent(new PointerEvent(
        'pointerenter', {pointerType: 'mouse', pointerId: 2, isPrimary: true}));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'mouse', 2, true));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);
    overlay.dispatchEvent(
        pointerEvent('pointerup', p2.x, p2.y, LEFT_BUTTON, 'touch', 1, true));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);

    // Tapping inside `#floatingPromptContainer` (where `onPromptPointerdown`
    // stops propagation) after a mouse hover still switches to touch modality
    // and hides the floating cursor.
    await setRegion(REGION_ID);
    await overlay.updateComplete;
    assertTrue(overlay.showFloatingPrompt);
    overlay.$.selectionOverlay.dispatchEvent(
        new PointerEvent('pointerenter', {pointerType: 'mouse'}));
    await overlay.updateComplete;
    assertEquals('visible', getComputedStyle(overlay.$.cursor).visibility);

    const pill =
        overlay.shadowRoot.querySelector<HTMLElement>('.searchbox-pill')!;
    pill.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch', 1, true));
    await overlay.updateComplete;
    assertEquals('hidden', getComputedStyle(overlay.$.cursor).visibility);
  });

  test(
      'FastSingleFrameTouchStrokeAndCoalescedEventsSelectPolyline',
      async () => {
        await showOverlay(
            /*enablePromptBox=*/ true,
            {lineSelection: false, lineSelectionForTouch: true});
        page.setSidePanelOpen(true);
        await page.$.flushForTesting();
        await overlay.updateComplete;

        const assertPointNear =
            (actual: {x: number, y: number}, expectedX: number,
             expectedY: number) => {
              assertTrue(Math.abs(actual.x - expectedX) < 0.01);
              assertTrue(Math.abs(actual.y - expectedY) < 0.01);
            };

        // 1. Multiple pointermoves + pointerup within a single animation frame
        // preserve every intermediate point in order.
        const p0 = toClient(0.1, 0.1);
        const p1 = toClient(0.2, 0.25);
        const p2 = toClient(0.35, 0.3);
        const p3 = toClient(0.4, 0.15);
        overlay.dispatchEvent(
            pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointerup', p3.x, p3.y, LEFT_BUTTON, 'touch'));
        await microtasksFinished();

        assertEquals(1, handler.getCallCount('adjustRegion'));
        const fastPolyline =
            handler.getArgs('adjustRegion')[0][0].shape.polyline;
        assertTrue(!!fastPolyline);
        assertEquals(4, fastPolyline.length);
        assertPointNear(fastPolyline[0], 0.1, 0.1);
        assertPointNear(fastPolyline[1], 0.2, 0.25);
        assertPointNear(fastPolyline[2], 0.35, 0.3);
        assertPointNear(fastPolyline[3], 0.4, 0.15);

        // 2. Cancelled drag clears buffered points so they do not leak into
        // the next stroke.
        const stale = toClient(0.9, 0.9);
        overlay.dispatchEvent(pointerEvent(
            'pointerdown', stale.x, stale.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointercancel', p1.x, p1.y, LEFT_BUTTON, 'touch'));
        await microtasksFinished();

        // 3. A single pointermove with coalesced events over an existing
        // selection preserves ordered samples while decimating subpixel jitter.
        await setRegion(REGION_ID);
        const moveEvent =
            pointerEvent('pointermove', p3.x, p3.y, LEFT_BUTTON, 'touch');
        Object.defineProperty(moveEvent, 'getCoalescedEvents', {
          value: () => {
            return [
              pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'),
              pointerEvent(
                  'pointermove', p1.x + 0.5, p1.y + 0.5, LEFT_BUTTON, 'touch'),
              pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'touch'),
              pointerEvent('pointermove', p3.x, p3.y, LEFT_BUTTON, 'touch'),
            ];
          },
        });
        overlay.dispatchEvent(
            pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(moveEvent);
        overlay.dispatchEvent(
            pointerEvent('pointerup', p3.x, p3.y, LEFT_BUTTON, 'touch'));
        await microtasksFinished();

        assertEquals(2, handler.getCallCount('adjustRegion'));
        const coalescedPolyline =
            handler.getArgs('adjustRegion')[1][0].shape.polyline;
        assertTrue(!!coalescedPolyline);
        assertEquals(4, coalescedPolyline.length);
        assertPointNear(coalescedPolyline[0], 0.1, 0.1);
        assertPointNear(coalescedPolyline[1], 0.2, 0.25);
        assertPointNear(coalescedPolyline[2], 0.35, 0.3);
        assertPointNear(coalescedPolyline[3], 0.4, 0.15);
      });

  test(
      'ResizingPostSelectionRendererAfterCancelledDragDoesNotLoop',
      async () => {
        await showOverlay(/*enablePromptBox=*/ true);
        page.setSidePanelOpen(true);
        await page.$.flushForTesting();
        await setRegion(REGION_ID);
        assertTrue(overlay.showFloatingPrompt);

        // Starting and cancelling a drag hides the floating prompt while
        // leaving the existing selection active in `postSelectionRenderer`.
        const p0 = toClient(0.5, 0.5);
        const p1 = toClient(0.7, 0.7);
        overlay.dispatchEvent(
            pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointercancel', p1.x, p1.y, LEFT_BUTTON, 'touch'));
        await overlay.updateComplete;
        await waitAfterNextRender();
        assertFalse(overlay.showFloatingPrompt);

        // Resize `#selectionOverlay` (and therefore `<post-selection-renderer>`
        // at depth 6) without resizing `overlay` (depth 3). Synchronously
        // unhiding `#floatingPromptContainer` (depth 4) from
        // `PostSelectionRendererElement`'s ResizeObserver callback would
        // trigger a ResizeObserver loop error.
        const beforeRect =
            overlay.$.postSelectionRenderer.getBoundingClientRect();
        const newWidth = `${beforeRect.width - 50}px`;
        const newHeight = `${beforeRect.height - 50}px`;
        overlay.$.backgroundImageCanvas.style.width = newWidth;
        overlay.$.backgroundImageCanvas.style.height = newHeight;
        overlay.$.selectionOverlay.style.width = newWidth;
        overlay.$.selectionOverlay.style.height = newHeight;
        await waitAfterNextRender();
        await waitAfterNextRender();
        await waitAfterNextRender();

        const afterRect =
            overlay.$.postSelectionRenderer.getBoundingClientRect();
        assertNotEquals(beforeRect.width, afterRect.width);
        assertTrue(overlay.showFloatingPrompt);
      });

  test('PalmActivateRegionDuringPenDragDoesNotHijackActiveRegion', async () => {
    await showOverlay(
        /*enablePromptBox=*/ false,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    await setRegions([REGION_ID, REGION_ID_2]);
    assertEquals(REGION_ID, overlay.activeRegionId);

    const p0 = toClient(0.1, 0.1);
    const p1 = toClient(0.2, 0.2);
    const p2 = toClient(0.3, 0.25);
    const p3 = toClient(0.35, 0.15);

    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'pen', 1, true));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'pen', 1, true));
    await waitAfterNextRender();

    // Simulate a palm touch on a static region firing `activate-region` while
    // the pen drag is in flight.
    const postSelectionRenderer =
        overlay.shadowRoot.querySelector('post-selection-renderer')!;
    postSelectionRenderer.fire('activate-region', {id: REGION_ID_2});
    await overlay.updateComplete;
    assertNotEquals(REGION_ID_2, overlay.activeRegionId);

    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'pen', 1, true));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointerup', p3.x, p3.y, LEFT_BUTTON, 'pen', 1, true));
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('adjustRegion'));
    const target = handler.getArgs('adjustRegion')[0][0];
    assertNotEquals(REGION_ID_2, target.id);
    assertTrue(!!target.shape.polyline);
  });

  test(
      'TouchAndPenInInactiveStaticRegion_TapActivatesAndDragDraws',
      async () => {
        loadTimeData.overrideValues({enableMultiRegionSelection: true});
        await showOverlay(
            /*enablePromptBox=*/ false,
            {lineSelection: false, lineSelectionForTouch: true});
        page.setSidePanelOpen(true);
        await page.$.flushForTesting();
        await overlay.updateComplete;

        // Create two regions: REGION_ID active (left) and REGION_ID_2 large
        // inactive static region (right).
        page.setPostRegionSelections([
          {
            id: REGION_ID,
            shape: {rect: {x: 0.15, y: 0.2, width: 0.2, height: 0.2}},
          },
          {
            id: REGION_ID_2,
            shape: {rect: {x: 0.65, y: 0.5, width: 0.5, height: 0.6}},
          },
        ]);
        await page.$.flushForTesting();
        await overlay.updateComplete;
        await waitAfterNextRender();
        assertEquals(REGION_ID, overlay.activeRegionId);

        const renderer = overlay.$.postSelectionRenderer;
        const staticRegion = renderer.shadowRoot.querySelector<HTMLElement>(
            `.static-region[data-id="${REGION_ID_2}"]`);
        assertTrue(!!staticRegion);

        // 1. Starting a touch drag inside the large inactive static region must
        // not be swallowed and should draw a new polyline selection.
        const d0 = toClient(0.5, 0.35);
        const d1 = toClient(0.6, 0.5);
        const d2 = toClient(0.75, 0.55);
        const d3 = toClient(0.8, 0.4);
        staticRegion.dispatchEvent(
            pointerEvent('pointerdown', d0.x, d0.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', d1.x, d1.y, LEFT_BUTTON, 'touch'));
        await waitAfterNextRender();
        overlay.dispatchEvent(
            pointerEvent('pointermove', d2.x, d2.y, LEFT_BUTTON, 'touch'));
        await waitAfterNextRender();
        overlay.dispatchEvent(
            pointerEvent('pointerup', d3.x, d3.y, LEFT_BUTTON, 'touch'));
        await microtasksFinished();

        assertEquals(1, handler.getCallCount('adjustRegion'));
        assertTrue(!!handler.getArgs('adjustRegion')[0][0].shape.polyline);
        assertEquals(0, handler.getCallCount('dismissOverlay'));

        // 2. Starting a pen drag inside the large inactive static region also
        // draws a new polyline selection.
        overlay.activeRegionId = REGION_ID;
        await overlay.updateComplete;
        await waitAfterNextRender();
        const penStaticRegion = renderer.shadowRoot.querySelector<HTMLElement>(
            `.static-region[data-id="${REGION_ID_2}"]`);
        assertTrue(!!penStaticRegion);
        penStaticRegion.dispatchEvent(
            pointerEvent('pointerdown', d0.x, d0.y, LEFT_BUTTON, 'pen'));
        overlay.dispatchEvent(
            pointerEvent('pointermove', d1.x, d1.y, LEFT_BUTTON, 'pen'));
        await waitAfterNextRender();
        overlay.dispatchEvent(
            pointerEvent('pointermove', d2.x, d2.y, LEFT_BUTTON, 'pen'));
        await waitAfterNextRender();
        overlay.dispatchEvent(
            pointerEvent('pointerup', d3.x, d3.y, LEFT_BUTTON, 'pen'));
        await microtasksFinished();

        assertEquals(2, handler.getCallCount('adjustRegion'));
        assertTrue(!!handler.getArgs('adjustRegion')[1][0].shape.polyline);

        // 3. Tapping (without dragging) inside the inactive static region
        // activates it without creating a region or dismissing the overlay,
        // even when the side panel is closed.
        page.setSidePanelOpen(false);
        await page.$.flushForTesting();
        overlay.activeRegionId = REGION_ID;
        await overlay.updateComplete;
        await waitAfterNextRender();
        const tapStaticRegion = renderer.shadowRoot.querySelector<HTMLElement>(
            `.static-region[data-id="${REGION_ID_2}"]`);
        assertTrue(!!tapStaticRegion);
        const tapPoint = toClient(0.65, 0.5);
        tapStaticRegion.dispatchEvent(pointerEvent(
            'pointerdown', tapPoint.x, tapPoint.y, LEFT_BUTTON, 'touch'));
        overlay.dispatchEvent(pointerEvent(
            'pointerup', tapPoint.x, tapPoint.y, LEFT_BUTTON, 'touch'));
        await microtasksFinished();

        assertEquals(REGION_ID_2, overlay.activeRegionId);
        assertEquals(2, handler.getCallCount('adjustRegion'));
        assertEquals(0, handler.getCallCount('dismissOverlay'));
      });

  test('TouchDragDecimatesAcrossFramesAndCancelsSubpixelLiftSlip', async () => {
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    page.setSidePanelOpen(true);
    await page.$.flushForTesting();
    await overlay.updateComplete;

    // 1. Short single-move slip past DRAG_THRESHOLD (5px) with subpixel
    // lift jitter must decimate the lift sample and cancel instead of
    // committing a 3-point degenerate polyline.
    const p0 = toClient(0.2, 0.2);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p0.x + 8, p0.y, LEFT_BUTTON, 'touch'));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointerup', p0.x + 8.5, p0.y, LEFT_BUTTON, 'touch'));
    await microtasksFinished();
    assertEquals(0, handler.getCallCount('adjustRegion'));

    // 2. Subpixel moves across consecutive animation frames and on the
    // first coalesced sample near startX/startY are decimated against
    // `lastDragPoint`.
    const p1 = toClient(0.35, 0.3);
    const p2 = toClient(0.5, 0.2);
    const firstMove =
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch');
    Object.defineProperty(firstMove, 'getCoalescedEvents', {
      value: () => {
        return [
          pointerEvent(
              'pointermove', p0.x + 0.5, p0.y + 0.5, LEFT_BUTTON, 'touch'),
          pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'touch'),
        ];
      },
    });
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'touch'));
    overlay.dispatchEvent(firstMove);
    await waitAfterNextRender();
    // Three separate frames of subpixel jitter (< 2px from p1).
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x + 0.5, p1.y, LEFT_BUTTON, 'touch'));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x + 1.0, p1.y, LEFT_BUTTON, 'touch'));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x + 1.5, p1.y, LEFT_BUTTON, 'touch'));
    await waitAfterNextRender();
    // Real movement to p2, followed by subpixel lift jitter on pointerup.
    overlay.dispatchEvent(
        pointerEvent('pointermove', p2.x, p2.y, LEFT_BUTTON, 'touch'));
    await waitAfterNextRender();
    overlay.dispatchEvent(
        pointerEvent('pointerup', p2.x + 0.5, p2.y, LEFT_BUTTON, 'touch'));
    await microtasksFinished();

    assertEquals(1, handler.getCallCount('adjustRegion'));
    const polyline = handler.getArgs('adjustRegion')[0][0].shape.polyline;
    assertTrue(!!polyline);
    assertEquals(3, polyline.length);
  });

  test('OverlayClosingResetsCursorWhenDraggingAndSkipsIdleCancel', async () => {
    const CLOSING_LISTENER_ID = 9999;
    let closingCallback: (() => void)|null = null;
    class ClosingTestHandler extends SelectionOverlayBaseHandlerImpl {
      override addNotifyOverlayClosingListener(callback: () => void): number {
        closingCallback = callback;
        return CLOSING_LISTENER_ID;
      }
      override removeListener(id: number): boolean {
        if (id === CLOSING_LISTENER_ID) {
          closingCallback = null;
          return true;
        }
        return super.removeListener(id);
      }
    }
    SelectionOverlayBaseHandler.setInstance(new ClosingTestHandler());

    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    assertTrue(closingCallback !== null);

    let cancelCalls = 0;
    const origCancel = overlay.$.regionSelectionLayer.cancelGesture.bind(
        overlay.$.regionSelectionLayer);
    overlay.$.regionSelectionLayer.cancelGesture = () => {
      cancelCalls++;
      origCancel();
    };

    // Idle close does not call cancelGesture() needlessly.
    (closingCallback as () => void)();
    assertEquals(0, cancelCalls);

    // Re-create overlay for mid-drag close verification.
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    SelectionOverlayBaseHandler.setInstance(new ClosingTestHandler());
    await showOverlay(
        /*enablePromptBox=*/ true,
        {lineSelection: false, lineSelectionForTouch: true});
    assertTrue(closingCallback !== null);

    cancelCalls = 0;
    const origCancel2 = overlay.$.regionSelectionLayer.cancelGesture.bind(
        overlay.$.regionSelectionLayer);
    overlay.$.regionSelectionLayer.cancelGesture = () => {
      cancelCalls++;
      origCancel2();
    };

    const p0 = toClient(0.1, 0.1);
    const p1 = toClient(0.3, 0.3);
    overlay.dispatchEvent(
        pointerEvent('pointerdown', p0.x, p0.y, LEFT_BUTTON, 'mouse'));
    overlay.dispatchEvent(
        pointerEvent('pointermove', p1.x, p1.y, LEFT_BUTTON, 'mouse'));
    await waitAfterNextRender();
    assertEquals('crosshair', document.body.style.cursor);

    // Mid-drag close cancels the gesture and resets the body cursor.
    (closingCallback as () => void)();
    assertEquals(1, cancelCalls);
    assertNotEquals('crosshair', document.body.style.cursor);
  });
});

// Where the prompt and the chips go. The browser's messages are sent through
// the real page interface: a screenshot, then a selected region, then chips.
suite('GlicSelectionOverlayLayout', () => {
  // The prompt keeps this far from the viewport edges and the selection.
  const MARGIN = 16;

  let overlay: GlicSelectionOverlayElement;
  let handler: TestMock<SelectionOverlayPageHandlerRemote>&
      SelectionOverlayPageHandlerRemote;
  let page: SelectionOverlayPageRemote;
  let chipCount = 1;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = TestMock.fromClass(SelectionOverlayPageHandlerRemote);
    const {instance, remote} = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(instance);
    page = remote;
    SelectionOverlayBaseHandler.setInstance(
        new SelectionOverlayBaseHandlerImpl());
    ScreenshotBitmapBrowserProxyImpl.setInstance(
        new ScreenshotBitmapBrowserProxyImpl());
  });

  // Creates the overlay with the given flags and sends it a screenshot.
  async function showOverlay({
    prompt = false,
    promptBox = false,
    dogfoodFeedback = false,
    scrollbarWidth = 0,
  }) {
    loadTimeData.overrideValues({
      enableSelectionOverlayPrompt: prompt,
      enableSelectionOverlayPromptBox: promptBox,
      enableSelectionOverlayDogfoodFeedback: dogfoodFeedback,
      enableShimmer: false,
      pageScrollbarWidth: scrollbarWidth,
    });
    overlay = document.createElement('glic-selection-overlay');
    // Covers the viewport, as in `selection-overlay-app`.
    overlay.style.cssText = 'position: fixed; inset: 0;';
    document.body.appendChild(overlay);
    await overlay.updateComplete;

    // The overlay sizes itself to the viewport once the screenshot renders.
    const screenshotRendered = new Promise<void>(resolve => {
      const observer = new ResizeObserver(() => {
        if (overlay.$.selectionOverlay.offsetHeight > 0) {
          observer.disconnect();
          resolve();
        }
      });
      observer.observe(overlay.$.selectionOverlay);
    });
    // A screenshot the size of the viewport, so the overlay fills the viewport
    // like it does over a tab.
    page.screenshotReceived(fakeScreenshotBitmap(
        Math.round(window.innerWidth * window.devicePixelRatio),
        Math.round(window.innerHeight * window.devicePixelRatio)));
    await screenshotRendered;
  }

  // Selects `region` (normalized, centered at `x`, `y`) and answers the
  // overlay's request for chips with `chipActions`, if any.
  async function select(region: RectF, chipActions: SuggestedAction[] = []) {
    handler.resetResolver('getSuggestedActions');
    page.setPostRegionSelections(
        [{id: '1'.padStart(32, '0'), shape: {rect: region}}]);
    await microtasksFinished();
    if (chipActions.length > 0) {
      const listener: SuggestedActionsListenerRemote =
          await handler.whenCalled('getSuggestedActions');
      listener.onSuggestedActionsAvailable(chipActions);
      await microtasksFinished();
    }
    await waitForPromptToSettle();
  }

  // A chip that hands off to the side panel, or does `action`.
  function chip(
      title: string,
      action: SuggestedAction['action'] = {handoff: {}}): SuggestedAction {
    return {
      id: String(++chipCount).padStart(32, '0'),
      title,
      icon: SuggestedActionIcon.kNone,
      action,
    };
  }

  // The overlay re-measures the prompt for a frame or two after it shows or
  // its content changes. Waits until a frame goes by without it moving.
  function finishFiniteAnimations() {
    for (const a of overlay.shadowRoot.getAnimations()) {
      if (a.effect?.getComputedTiming().endTime !== Infinity) {
        a.finish();
      }
    }
  }

  async function waitForPromptToSettle() {
    let style;
    do {
      style = overlay.floatingPromptStyle;
      // Finish finite reveal/fade animations (e.g. width-growing chips) so
      // ResizeObserver settles on the final layout; skip infinite animations
      // like the ghost loader shimmer.
      finishFiniteAnimations();
      await waitAfterNextRender();
    } while (style !== overlay.floatingPromptStyle);
    finishFiniteAnimations();
  }

  // Returns `region`'s bounds in the viewport.
  function toViewport(region: RectF): DOMRect {
    const overlayRect = overlay.$.selectionOverlay.getBoundingClientRect();
    return new DOMRect(
        overlayRect.left + (region.x - region.width / 2) * overlayRect.width,
        overlayRect.top + (region.y - region.height / 2) * overlayRect.height,
        region.width * overlayRect.width, region.height * overlayRect.height);
  }

  // Converts viewport pixel bounds into a normalized center-based `RectF`.
  function regionFromPx(
      left: number, top: number, width: number, height: number): RectF {
    return {
      x: (left + width / 2) / window.innerWidth,
      y: (top + height / 2) / window.innerHeight,
      width: width / window.innerWidth,
      height: height / window.innerHeight,
    };
  }

  function query(selector: string): HTMLElement {
    const element = overlay.shadowRoot.querySelector<HTMLElement>(selector);
    assertTrue(!!element, selector);
    return element;
  }

  function promptRect(): DOMRect {
    const container = query('#floatingPromptContainer');
    assertFalse(container.hidden);
    return container.getBoundingClientRect();
  }

  function chips(): HTMLElement[] {
    return [...overlay.shadowRoot.querySelectorAll<HTMLElement>(
        '.action-chip')];
  }

  function chipTitles(): string[] {
    return chips().map(
        chip => chip.querySelector('.chip-label')?.textContent?.trim() ?? '');
  }

  function assertNear(expected: number, actual: number, message: string) {
    assertTrue(
        Math.abs(expected - actual) <= 2,
        `${message}: expected ${expected}, got ${actual}`);
  }

  // Keep each nested suite small (~8 tests or fewer) and wire new suites in
  // selection_overlay_browsertest.cc so slow bots do not hit the per-test
  // launcher timeout.
  suite('PromptBox', () => {
    test('NoPromptWhenDisabled', async () => {
      await showOverlay({});
      await select({x: 0.3, y: 0.3, width: 0.1, height: 0.1});

      assertTrue(overlay.$.postSelectionRenderer.hasSelection());
      assertEquals(
          null, overlay.shadowRoot.querySelector('#floatingPromptContainer'));
    });

    test('PromptBoxShowsInputAndStackedChips', async () => {
      await showOverlay({promptBox: true});
      await select(
          {x: 0.3, y: 0.3, width: 0.1, height: 0.1},
          [chip('Ask Gemini'), chip('Summarize')]);

      const input = query('#promptInput') as HTMLInputElement;
      assertEquals('Ask Gemini', input.placeholder);
      // "Ask Gemini" always goes last.
      assertEquals('Summarize,Ask Gemini', chipTitles().join());

      // The chips are stacked below the pill, lined up with it.
      const rect = promptRect();
      const pillRect = query('.searchbox-pill').getBoundingClientRect();
      const [chip0Rect, chip1Rect] =
          chips().map(c => c.getBoundingClientRect());
      assertTrue(rect.height > 96 && rect.height <= 130, `${rect.height}`);
      assertTrue(chip0Rect!.top >= pillRect.bottom);
      assertTrue(chip1Rect!.top >= chip0Rect!.bottom);
      assertNear(pillRect.left, chip0Rect!.left, 'chip 0 left');
      assertNear(pillRect.left, chip1Rect!.left, 'chip 1 left');
    });

    test('PromptBoxBelowSelectionLeftAligned', async () => {
      const region = {x: 0.3, y: 0.3, width: 0.1, height: 0.1};
      await showOverlay({promptBox: true});
      await select(region);

      const rect = promptRect();
      const selection = toViewport(region);
      assertNear(selection.left, rect.left, 'left');
      assertNear(selection.bottom + MARGIN, rect.top, 'top');
      assertFalse(overlay.promptAboveSelection);
    });

    test('PromptBoxBelowSelectionRightAlignedNearRightEdge', async () => {
      await showOverlay({promptBox: true});
      const region = regionFromPx(window.innerWidth - 120, 100, 80, 60);
      await select(region);

      const rect = promptRect();
      const selection = toViewport(region);
      assertNear(selection.right, rect.right, 'right');
      assertNear(selection.bottom + MARGIN, rect.top, 'top');
      assertFalse(overlay.promptAboveSelection);
    });

    test('PromptBoxMovesAboveSelectionNearBottom', async () => {
      const region = {x: 0.3, y: 0.9, width: 0.1, height: 0.1};
      await showOverlay({promptBox: true});
      await select(region, [chip('Summarize'), chip('Ask Gemini')]);

      const rect = promptRect();
      const selection = toViewport(region);
      assertTrue(overlay.promptAboveSelection);
      assertNear(selection.left, rect.left, 'left');
      assertNear(selection.top - MARGIN, rect.bottom, 'bottom');
      // The pill stays closest to the selection, with the first chip next to
      // it.
      const pillRect = query('.searchbox-pill').getBoundingClientRect();
      const [chip0Rect, chip1Rect] =
          chips().map(c => c.getBoundingClientRect());
      assertTrue(chip0Rect!.bottom <= pillRect.top);
      assertTrue(chip1Rect!.bottom <= chip0Rect!.top);
    });

    test('PromptBoxAboveSelectionRightAlignedNearBottomRight', async () => {
      await showOverlay({promptBox: true});
      const region = regionFromPx(
          window.innerWidth - 120, window.innerHeight - 120, 80, 60);
      await select(region, [chip('Summarize'), chip('Ask Gemini')]);

      const rect = promptRect();
      const selection = toViewport(region);
      assertTrue(overlay.promptAboveSelection);
      assertNear(selection.right, rect.right, 'right');
      assertNear(selection.top - MARGIN, rect.bottom, 'bottom');
    });

    test('PromptBoxReservesSpaceForSuggestionsBeforeTheyArrive', async () => {
      await showOverlay({promptBox: true});
      // Leave 100px below the selection: enough for the 44px input box alone,
      // but not enough for the 120px maximum height with two 1-line
      // suggestions.
      const region = regionFromPx(100, window.innerHeight - 160, 80, 60);
      await select(region);

      // Even before suggestions arrive, the input box is placed above the
      // selection so it does not jump when suggestions stream in.
      assertTrue(overlay.promptAboveSelection);
      const selection = toViewport(region);
      assertNear(selection.top - MARGIN, promptRect().bottom, 'bottom before');

      const listener: SuggestedActionsListenerRemote =
          await handler.whenCalled('getSuggestedActions');
      listener.onSuggestedActionsAvailable(
          [chip('Summarize'), chip('Ask Gemini')]);
      await microtasksFinished();
      await waitForPromptToSettle();

      assertTrue(overlay.promptAboveSelection);
      assertNear(selection.top - MARGIN, promptRect().bottom, 'bottom after');
    });
  });

  suite('PromptBoxFallback', () => {
    test('PromptBoxToRightOfTallSelection', async () => {
      await showOverlay({promptBox: true});
      // Tall selection near the left edge leaving < 120px above and below.
      const region = regionFromPx(40, 100, 80, window.innerHeight - 200);
      await select(region);

      const rect = promptRect();
      const selection = toViewport(region);
      assertFalse(overlay.promptAboveSelection);
      assertNear(selection.right + MARGIN, rect.left, 'left');
      assertNear(selection.top, rect.top, 'top');
    });

    test('PromptBoxToLeftOfTallSelectionNearRightEdge', async () => {
      await showOverlay({promptBox: true});
      // Tall selection near the right edge leaving < 120px above/below and
      // < 320px to the right.
      const region = regionFromPx(
          window.innerWidth - 140, 100, 80, window.innerHeight - 200);
      await select(region);

      const rect = promptRect();
      const selection = toViewport(region);
      assertFalse(overlay.promptAboveSelection);
      assertNear(selection.left - MARGIN, rect.right, 'right');
      assertNear(selection.top, rect.top, 'top');
    });

    test('PromptBoxWithinLargeSelection', async () => {
      await showOverlay({promptBox: true});
      // Selection covering most of the viewport leaving insufficient space on
      // all four outside edges.
      const region = regionFromPx(
          60, 60, window.innerWidth - 120, window.innerHeight - 120);
      await select(region);

      const rect = promptRect();
      const selection = toViewport(region);
      assertFalse(overlay.promptAboveSelection);
      assertNear(selection.left + MARGIN, rect.left, 'left');
      assertNear(selection.top + MARGIN, rect.top, 'top');
    });

    test('PromptBoxFallsBackToWindowTopLeft', async () => {
      await showOverlay({promptBox: true});
      // Selection where none of positions 1-7 has sufficient space.
      const region = regionFromPx(4, window.innerHeight - 100, 80, 50);
      await select(region);

      const rect = promptRect();
      assertFalse(overlay.promptAboveSelection);
      assertNear(MARGIN, rect.left, 'left');
      assertNear(MARGIN, rect.top, 'top');
    });

    test('PromptBoxPositioningRtl', async () => {
      await showOverlay({promptBox: true});
      overlay.dir = 'rtl';

      // 1. Below selection, right edges aligned in RTL.
      let region = {x: 0.7, y: 0.3, width: 0.1, height: 0.1};
      await select(region);
      let rect = promptRect();
      let selection = toViewport(region);
      assertNear(selection.right, rect.right, 'rtl below right-aligned');
      assertNear(selection.bottom + MARGIN, rect.top, 'rtl below top');

      // 2. Below selection, left edges aligned when near left viewport edge in
      // RTL.
      region = regionFromPx(40, 100, 80, 60);
      await select(region);
      rect = promptRect();
      selection = toViewport(region);
      assertNear(selection.left, rect.left, 'rtl below left-aligned');
      assertNear(selection.bottom + MARGIN, rect.top, 'rtl below left top');

      // 5. To the left of selection in RTL when tall on the right side.
      region = regionFromPx(
          window.innerWidth - 120, 100, 80, window.innerHeight - 200);
      await select(region);
      rect = promptRect();
      selection = toViewport(region);
      assertNear(selection.left - MARGIN, rect.right, 'rtl left of selection');
      assertNear(selection.top, rect.top, 'rtl left top');

      // 6. To the right of selection in RTL when tall on the left side.
      region = regionFromPx(40, 100, 80, window.innerHeight - 200);
      await select(region);
      rect = promptRect();
      selection = toViewport(region);
      assertNear(selection.right + MARGIN, rect.left, 'rtl right of selection');
      assertNear(selection.top, rect.top, 'rtl right top');

      // 7. Within large selection, top-right corners aligned in RTL.
      region = regionFromPx(
          60, 60, window.innerWidth - 120, window.innerHeight - 120);
      await select(region);
      rect = promptRect();
      selection = toViewport(region);
      assertNear(selection.right - MARGIN, rect.right, 'rtl within right');
      assertNear(selection.top + MARGIN, rect.top, 'rtl within top');

      // 8. Top-right corner of the window fallback in RTL.
      region = regionFromPx(
          window.innerWidth - 84, window.innerHeight - 100, 80, 50);
      await select(region);
      rect = promptRect();
      assertNear(window.innerWidth - MARGIN, rect.right, 'rtl fallback right');
      assertNear(MARGIN, rect.top, 'rtl fallback top');
    });

    test('DogfoodFeedbackButtonBesidePill', async () => {
      await showOverlay({promptBox: true, dogfoodFeedback: true});
      await select({x: 0.3, y: 0.3, width: 0.1, height: 0.1});

      const pillRect = query('.searchbox-pill').getBoundingClientRect();
      const buttonRect =
          query('#dogfoodFeedbackButton').getBoundingClientRect();
      assertNear(
          (pillRect.top + pillRect.bottom) / 2,
          (buttonRect.top + buttonRect.bottom) / 2, 'center y');
      assertTrue(buttonRect.left >= pillRect.right);
    });

    test('EndpointSwitcherButtonsBesidePillLtrAndRtl', async () => {
      await showOverlay({promptBox: true});
      page.setPromptEndpoints(
          [
            {
              id: PromptEndpointId.kGemini,
              name: 'Gemini',
              placeholder: 'Ask Gemini',
            },
            {
              id: PromptEndpointId.kGoogleSearch,
              name: 'Google Search',
              placeholder: 'Ask Google',
            },
          ],
          PromptEndpointId.kGemini);
      await page.$.flushForTesting();
      await select(
          {x: 0.3, y: 0.3, width: 0.1, height: 0.1}, [chip('Explain')]);

      let pillRect = query('.searchbox-pill').getBoundingClientRect();
      let switcherRect =
          query('.endpoint-switcher-button').getBoundingClientRect();
      assertNear(44, switcherRect.width, 'circle width');
      assertNear(44, switcherRect.height, 'circle height');
      assertNear(
          (pillRect.top + pillRect.bottom) / 2,
          (switcherRect.top + switcherRect.bottom) / 2, 'center y');
      assertTrue(switcherRect.left >= pillRect.right);
      assertNear(
          pillRect.left, chips()[0]!.getBoundingClientRect().left,
          'ltr chip aligned with pill');

      overlay.dir = 'rtl';
      await select(
          {x: 0.7, y: 0.3, width: 0.1, height: 0.1}, [chip('Explain')]);
      pillRect = query('.searchbox-pill').getBoundingClientRect();
      switcherRect = query('.endpoint-switcher-button').getBoundingClientRect();
      assertTrue(switcherRect.right <= pillRect.left);
      assertNear(
          pillRect.right, chips()[0]!.getBoundingClientRect().right,
          'rtl chip aligned with pill');
    });

    test('PromptBoxExtraRowWidthTriggersRightAlignmentFallback', async () => {
      await showOverlay({promptBox: true});
      // Leave 340px from selection.left to the right viewport margin: wide
      // enough for the 320px pill alone, but not wide enough once an inactive
      // endpoint switcher circle button (+50px) is beside it.
      const region =
          regionFromPx(window.innerWidth - MARGIN - 340, 100, 80, 60);
      const selection = toViewport(region);

      await select(region);
      assertNear(selection.left, promptRect().left, 'single endpoint left');

      page.setPromptEndpoints(
          [
            {
              id: PromptEndpointId.kGemini,
              name: 'Gemini',
              placeholder: 'Ask Gemini',
            },
            {
              id: PromptEndpointId.kGoogleSearch,
              name: 'Google Search',
              placeholder: 'Ask Google',
            },
          ],
          PromptEndpointId.kGemini);
      await page.$.flushForTesting();
      await waitForPromptToSettle();
      assertNear(
          selection.right, promptRect().right,
          'two endpoints right-aligned fallback after endpoint update');

      await select(region);
      assertNear(
          selection.right, promptRect().right,
          'two endpoints right-aligned fallback');
    });
  });

  suite('Chips', () => {
    test('ChipsAlignWithPillWhenPromptIsEndAligned', async () => {
      await showOverlay({promptBox: true, dogfoodFeedback: true});
      const chipActions = [chip('Summarize'), chip('Ask Gemini')];

      // Each prompt is placed by its trailing edge, so the dogfood button (not
      // the pill) sits at the edge. The chips still start where the pill
      // starts.
      const assertChipsAtPillStart = (message: string) => {
        const pillRect = query('.searchbox-pill').getBoundingClientRect();
        for (const chipRect of chips().map(c => c.getBoundingClientRect())) {
          if (overlay.dir === 'rtl') {
            assertNear(pillRect.right, chipRect.right, message);
          } else {
            assertNear(pillRect.left, chipRect.left, message);
          }
        }
      };

      // 2. Below the selection, right edges aligned.
      let region = regionFromPx(window.innerWidth - 120, 100, 80, 60);
      await select(region, chipActions);
      assertNear(toViewport(region).right, promptRect().right, 'below right');
      assertChipsAtPillStart('below right');

      // 6. To the left of a tall selection near the right edge.
      region = regionFromPx(
          window.innerWidth - 140, 100, 80, window.innerHeight - 200);
      await select(region, chipActions);
      assertNear(
          toViewport(region).left - MARGIN, promptRect().right, 'left of');
      assertChipsAtPillStart('left of');

      // 2 in RTL: below the selection, left edges aligned.
      overlay.dir = 'rtl';
      region = regionFromPx(40, 100, 80, 60);
      await select(region, chipActions);
      assertNear(toViewport(region).left, promptRect().left, 'rtl below left');
      assertChipsAtPillStart('rtl below left');
    });

    test('ChipsRowAtSelectionTopRight', async () => {
      const region = {x: 0.3, y: 0.3, width: 0.1, height: 0.1};
      await showOverlay({prompt: true});
      await select(region, [chip('Summarize'), chip('Ask Gemini')]);

      assertEquals(null, overlay.shadowRoot.querySelector('#promptInput'));
      assertEquals('Summarize,Ask Gemini', chipTitles().join());
      // The chips replace the region's close button.
      const renderer = overlay.$.postSelectionRenderer;
      assertTrue(renderer.hideCloseButton);
      const closeButton =
          renderer.shadowRoot.querySelector<HTMLElement>('.close-button');
      assertTrue(!!closeButton);
      assertEquals('none', getComputedStyle(closeButton).display);

      // The row's bottom-left corner is at the region's top-right corner, and
      // the settings button comes after the chips.
      const rect = promptRect();
      const selection = toViewport(region);
      assertNear(selection.right, rect.left, 'left');
      assertNear(selection.top, rect.bottom, 'bottom');
      const [chip0Rect, chip1Rect] =
          chips().map(c => c.getBoundingClientRect());
      assertTrue(chip1Rect!.left >= chip0Rect!.right);
      assertTrue(
          query('#settingsButton').getBoundingClientRect().left >=
          chip1Rect!.right);
    });

    test('ChipsRowClampedToViewportRightEdge', async () => {
      const region = {x: 0.95, y: 0.4, width: 0.06, height: 0.1};
      await showOverlay({prompt: true});
      await select(region, [chip('Summarize'), chip('Ask Gemini')]);

      const rect = promptRect();
      assertNear(window.innerWidth - MARGIN, rect.right, 'right');
      assertTrue(rect.left < toViewport(region).right - 2);
    });

    test('ChipsRowKeepsMarginFromPageScrollbar', async () => {
      const region = {x: 0.95, y: 0.4, width: 0.06, height: 0.1};
      await showOverlay({prompt: true, scrollbarWidth: 20});
      await select(region, [chip('Summarize'), chip('Ask Gemini')]);

      assertNear(window.innerWidth - 20 - MARGIN, promptRect().right, 'right');
    });

    test('WideChipsRowKeepsMarginFromPageScrollbar', async () => {
      const region = {x: 0.5, y: 0.4, width: 0.1, height: 0.1};
      await showOverlay({prompt: true, scrollbarWidth: 20});
      // A row wider than the page is capped, not pushed under the scrollbar.
      await select(region, [chip('x'.repeat(500))]);

      const rect = promptRect();
      assertNear(MARGIN, rect.left, 'left');
      assertNear(window.innerWidth - 20 - MARGIN, rect.right, 'right');
    });

    test('ShowsCloseButtonForMultipleRegionsWithPromptEnabled', async () => {
      const region1 = {x: 0.3, y: 0.3, width: 0.1, height: 0.1};
      const region2 = {x: 0.6, y: 0.6, width: 0.1, height: 0.1};
      await showOverlay({prompt: true});
      page.setSidePanelOpen(true);
      await page.$.flushForTesting();

      // Single region shows chips and hides the colliding close button.
      await select(region1, [chip('Explain'), chip('Ask Gemini')]);
      const renderer = overlay.$.postSelectionRenderer;
      const closeButton =
          renderer.shadowRoot.querySelector<HTMLElement>('.close-button');
      assertTrue(!!closeButton);
      assertFalse(query('#floatingPromptContainer').hidden);
      assertTrue(renderer.hideCloseButton);
      assertEquals('none', getComputedStyle(closeButton).display);

      // Adding a second region hides chips and shows the close button.
      page.setPostRegionSelections([
        {id: '1'.padStart(32, '0'), shape: {rect: region1}},
        {id: '2'.padStart(32, '0'), shape: {rect: region2}},
      ]);
      await page.$.flushForTesting();
      await microtasksFinished();
      assertTrue(query('#floatingPromptContainer').hidden);
      assertFalse(renderer.hideCloseButton);
      assertNotEquals('none', getComputedStyle(closeButton).display);

      // Removing back down to one region keeps chips hidden and close button
      // visible without re-fetching suggestions.
      handler.resetResolver('getSuggestedActions');
      page.setPostRegionSelections(
          [{id: '1'.padStart(32, '0'), shape: {rect: region1}}]);
      await page.$.flushForTesting();
      await microtasksFinished();
      assertEquals(0, handler.getCallCount('getSuggestedActions'));
      assertTrue(query('#floatingPromptContainer').hidden);
      assertFalse(renderer.hideCloseButton);
      assertNotEquals('none', getComputedStyle(closeButton).display);
    });

    test('SidePanelOpenQuickAnswersCloseButtonAndFallback', async () => {
      const region1 = {x: 0.3, y: 0.3, width: 0.1, height: 0.1};
      const region2 = {x: 0.5, y: 0.5, width: 0.1, height: 0.1};
      await showOverlay({prompt: true});
      const renderer = overlay.$.postSelectionRenderer;
      const builtInCloseButton =
          renderer.shadowRoot.querySelector<HTMLElement>('.close-button');
      assertTrue(!!builtInCloseButton);

      // Side panel closed: chip row has settings button, no closeRegionButton,
      // and built-in close button is hidden.
      await select(region1, [chip('Explain')]);
      assertTrue(!!overlay.shadowRoot.querySelector('#settingsButton'));
      assertEquals(
          null, overlay.shadowRoot.querySelector('#closeRegionButton'));
      assertTrue(renderer.hideCloseButton);

      // Side panel open while suggestions are still pending: built-in close
      // button stays hidden so it does not flash before chips arrive.
      page.setSidePanelOpen(true);
      await page.$.flushForTesting();
      await select(region2);
      assertTrue(renderer.hideCloseButton);
      assertEquals('none', getComputedStyle(builtInCloseButton).display);

      // Once suggestions resolve empty: falls back to built-in close button.
      const emptyListener: SuggestedActionsListenerRemote =
          await handler.whenCalled('getSuggestedActions');
      emptyListener.onSuggestedActionsAvailable([]);
      await microtasksFinished();
      await overlay.updateComplete;
      assertEquals(null, overlay.shadowRoot.querySelector('#settingsButton'));
      assertEquals(
          null, overlay.shadowRoot.querySelector('#closeRegionButton'));
      assertFalse(renderer.hideCloseButton);
      assertNotEquals('none', getComputedStyle(builtInCloseButton).display);

      // Side panel open with Explain chip: shows Explain, settings, and
      // closeRegionButton in order, hiding the built-in close button.
      await select(region1, [chip('Explain')]);
      const rowChildren =
          Array.from(query('.action-chips-row').children) as HTMLElement[];
      assertEquals(3, rowChildren.length);
      assertEquals('Explain', chipTitles().join());
      assertEquals('settingsButton', rowChildren[1]!.id);
      assertEquals('closeRegionButton', rowChildren[2]!.id);
      assertTrue(renderer.hideCloseButton);
      assertEquals('none', getComputedStyle(builtInCloseButton).display);

      // Clicking closeRegionButton delegates to deleteRegion rather than
      // dismissOverlay.
      rowChildren[2]!.click();
      await microtasksFinished();
      assertEquals(1, handler.getCallCount('deleteRegion'));
      assertEquals(
          '1'.padStart(32, '0'), handler.getArgs('deleteRegion')[0][0]);
      assertEquals(0, handler.getCallCount('dismissOverlay'));
    });
  });

  // A card such as Explain opens over the chips row, or with the prompt box,
  // takes the place of the prompt box and chips.
  const FAKE_CARD = 'fake_card.js';

  function cardChip(): SuggestedAction {
    return chip('Explain', {inlineFulfillment: {resourceName: FAKE_CARD}});
  }

  function fakeCard(height: number): HTMLElement {
    const card = document.createElement('div');
    card.style.cssText = `height: ${height}px; width: 300px;`;
    return card;
  }

  // Clicks the first chip, which must show the card from `FAKE_CARD`, and
  // waits for `card` to show.
  async function clickCardChip(card: HTMLElement) {
    const host =
        query('#inlineFulfillmentHost') as InlineFulfillmentHostElement;
    host.loaders = new Map([[
      FAKE_CARD,
      () => {
        return Promise.resolve({
          create: () => {
            return {
              element: card,
              interfaceName: GenericAssociatedInterface.$interfaceName,
              remote: new GenericAssociatedInterfaceRemote(),
            };
          },
        });
      },
    ]]);
    handler.resetResolver('executeSuggestedAction');
    chips()[0]!.click();
    await handler.whenCalled('executeSuggestedAction');
    await waitForPromptToSettle();
    assertEquals(card, host.firstElementChild);
  }

  suite('Card', () => {
    test('CardKeepsChipsRowTopLeftAndGrowsDownward', async () => {
      await showOverlay({prompt: true});
      await select({x: 0.5, y: 0.5, width: 0.1, height: 0.1}, [cardChip()]);
      const rowRect = promptRect();

      await clickCardChip(fakeCard(200));

      const rect = promptRect();
      assertNear(rowRect.left, rect.left, 'left');
      assertNear(rowRect.top, rect.top, 'top');
      assertTrue(rect.bottom > rowRect.bottom);
    });

    test('GrowingCardStaysInViewport', async () => {
      await showOverlay({prompt: true});
      await select({x: 0.5, y: 0.5, width: 0.1, height: 0.1}, [cardChip()]);
      const card = fakeCard(100);
      await clickCardChip(card);

      // Make the prompt as tall as the space inside the margins. It no longer
      // fits at the selection, so it has to move up.
      const grow = window.innerHeight - 2 * MARGIN - promptRect().height;
      card.style.height = `${card.offsetHeight + grow}px`;
      await waitForPromptToSettle();

      const rect = promptRect();
      assertNear(MARGIN, rect.top, 'top');
      assertNear(window.innerHeight - MARGIN, rect.bottom, 'bottom');
    });

    test('PromptBoxInlineFulfillmentPrefers380AndShrinksToFit', async () => {
      await showOverlay({promptBox: true});

      // When >= 380px is available, the inline fulfillment host uses its
      // preferred 380px width.
      let region = regionFromPx(100, 100, 80, 60);
      await select(region, [cardChip()]);
      await clickCardChip(fakeCard(100));
      let hostRect = query('#inlineFulfillmentHost').getBoundingClientRect();
      let selection = toViewport(region);
      assertNear(380, hostRect.width, 'preferred width');
      assertNear(selection.left, promptRect().left, 'left with 380px');

      // When between 320px and 380px (340px) is available from selection.left
      // to the right viewport margin, the inline fulfillment host shrinks to
      // 340px and stays left-aligned below the selection without jumping.
      region = regionFromPx(window.innerWidth - MARGIN - 340, 100, 80, 60);
      await select(region, [cardChip()]);
      await clickCardChip(fakeCard(100));
      hostRect = query('#inlineFulfillmentHost').getBoundingClientRect();
      selection = toViewport(region);
      assertNear(340, hostRect.width, 'shrunk width');
      assertNear(selection.left, promptRect().left, 'left stays aligned');
      assertNear(
          window.innerWidth - MARGIN, promptRect().right, 'right margin');

      // When right-aligned below the selection near the right edge, the 380px
      // inline fulfillment host stays aligned to selection.right and the prompt
      // box is hidden.
      region = regionFromPx(window.innerWidth - 120, 100, 80, 60);
      await select(region, [cardChip()]);
      await clickCardChip(fakeCard(100));
      hostRect = query('#inlineFulfillmentHost').getBoundingClientRect();
      selection = toViewport(region);
      assertNear(380, hostRect.width, 'right-aligned preferred width');
      assertNear(selection.right, hostRect.right, 'host right-aligned');
      assertEquals('none', getComputedStyle(query('.searchbox-row')).display);
    });

    test('PromptBoxHiddenWhenInlineFulfillmentShows', async () => {
      await showOverlay({promptBox: true, dogfoodFeedback: true});
      const region = regionFromPx(100, 100, 80, 60);
      await select(region, [cardChip()]);

      const searchboxRow = query('.searchbox-row');
      const chipsRow = query('.action-chips-row');
      const host =
          query('#inlineFulfillmentHost') as InlineFulfillmentHostElement;
      assertNotEquals('none', getComputedStyle(searchboxRow).display);
      assertNotEquals('none', getComputedStyle(chipsRow).display);
      assertEquals('none', getComputedStyle(host).display);

      // If consent is declined, the card does not show and the prompt box stays
      // visible.
      host.loaders = new Map([[
        FAKE_CARD,
        () => {
          return Promise.resolve({
            create: () => {
              return {
                element: fakeCard(100),
                interfaceName: GenericAssociatedInterface.$interfaceName,
                remote: new GenericAssociatedInterfaceRemote(),
                consent: () => Promise.resolve(false),
              };
            },
          });
        },
      ]]);
      handler.resetResolver('executeSuggestedAction');
      chips()[0]!.click();
      await handler.whenCalled('executeSuggestedAction');
      await microtasksFinished();
      assertEquals(null, host.firstElementChild);
      assertNotEquals('none', getComputedStyle(searchboxRow).display);
      assertNotEquals('none', getComputedStyle(chipsRow).display);

      // Once the inline fulfillment card shows, the prompt box and chips are
      // hidden and the card takes their place.
      await clickCardChip(fakeCard(100));
      assertEquals('none', getComputedStyle(searchboxRow).display);
      assertEquals('none', getComputedStyle(chipsRow).display);
      assertNotEquals('none', getComputedStyle(host).display);
      const hostRect = host.getBoundingClientRect();
      const selection = toViewport(region);
      assertNear(selection.left, hostRect.left, 'card left');
      assertNear(selection.bottom + MARGIN, hostRect.top, 'card top');

      // Selecting a new region clears the card and shows the prompt box again.
      await select(regionFromPx(200, 100, 80, 60), [cardChip()]);
      assertNotEquals('none', getComputedStyle(searchboxRow).display);
      assertNotEquals('none', getComputedStyle(chipsRow).display);
      assertEquals('none', getComputedStyle(host).display);
    });

    test('HandlesStayHiddenWithCard', async () => {
      await showOverlay({prompt: true});
      page.setInteractionOptions({
        hideHandles: true,
        skipIntroAnimation: true,
      });
      await select({x: 0.5, y: 0.5, width: 0.1, height: 0.1}, [cardChip()]);

      await clickCardChip(fakeCard(100));

      // The corners aren't drawn, and their hit boxes are gone, so the region
      // can't be resized.
      const corners =
          overlay.$.postSelectionRenderer.shadowRoot.querySelector<HTMLElement>(
              '#selectionCorners');
      assertTrue(!!corners);
      const boxes =
          [...corners.querySelectorAll<HTMLElement>('.corner-hit-box')];
      assertEquals('none', getComputedStyle(corners).backgroundImage);
      assertEquals(4, boxes.length);
      assertTrue(boxes.every(box => getComputedStyle(box).display === 'none'));
    });

    test('HideHandlesUsesSixPxCutoutRadiusAndPrimaryGlow', async () => {
      await showOverlay({});
      await select(regionFromPx(200, 100, 80, 28));

      const shadow =
          overlay.$.postSelectionRenderer.shadowRoot.querySelector<HTMLElement>(
              '#activeRegionShadow');
      const postSelection = overlay.$.postSelectionRenderer.$.postSelection;
      const canvas = overlay.$.postSelectionRenderer.$.backgroundImageCanvas;
      assertTrue(!!shadow);

      // With handles shown, a 1-line-height region (<= 36px) uses Lens's 0px
      // cutout radius and default glow.
      const defaultShadow = getComputedStyle(shadow).boxShadow;
      const defaultClipPath = getComputedStyle(canvas).clipPath;
      assertEquals('0px', getComputedStyle(shadow).borderRadius);
      assertEquals('0px', getComputedStyle(postSelection).borderRadius);
      assertFalse(defaultClipPath.includes('round 6px'));

      page.setInteractionOptions({
        hideHandles: true,
        skipIntroAnimation: true,
      });
      await page.$.flushForTesting();
      await microtasksFinished();

      assertEquals('6px', getComputedStyle(shadow).borderRadius);
      assertEquals('6px', getComputedStyle(postSelection).borderRadius);
      assertTrue(getComputedStyle(canvas).clipPath.includes('round 6px'));
      assertNotEquals('none', getComputedStyle(shadow).boxShadow);
      assertNotEquals(defaultShadow, getComputedStyle(shadow).boxShadow);

      page.setInteractionOptions({
        hideHandles: false,
        skipIntroAnimation: true,
      });
      await page.$.flushForTesting();
      await microtasksFinished();

      assertEquals('0px', getComputedStyle(shadow).borderRadius);
      assertEquals('0px', getComputedStyle(postSelection).borderRadius);
      assertEquals(defaultClipPath, getComputedStyle(canvas).clipPath);
      assertEquals(defaultShadow, getComputedStyle(shadow).boxShadow);
    });
  });

  // How the card grows out of its chip, loads, and closes, without the prompt
  // box.
  suite('CardMotion', () => {
    test('ExplainCardShowsDisclaimerAndAskGeminiWithTheText', async () => {
      loadTimeData.overrideValues({
        askGeminiMore: 'Ask Gemini more about this',
        close: 'Close',
        errorNotice: 'Something went wrong',
        sharingDisclaimer: 'Shared with Google',
      });
      await showOverlay({prompt: true});
      await select({x: 0.5, y: 0.5, width: 0.1, height: 0.1}, [cardChip()]);
      let reply!: (response: {explanation: string}) => void;
      const fulfillment: ExplainFulfillmentInterface = {
        requestConsent: () => Promise.resolve({accepted: true}),
        getExplanation: () => {
          return new Promise(resolve => {
            reply = resolve;
          });
        },
        onExplanationShown: () => {},
        openTabForSearch: () => {},
        askGemini: () => {},
      };
      const card = document.createElement('glic-explain-fulfillment');
      card.fulfillment = fulfillment;
      await clickCardChip(card);

      // Nothing to read or ask about yet, but the card can be closed.
      const isShown = (selector: string) =>
          card.querySelector<HTMLElement>(selector)!.checkVisibility();
      assertTrue(isShown('.close-button'));
      assertTrue(isShown('.ghost-loader'));
      assertFalse(isShown('.disclaimer'));
      assertFalse(isShown('.ask-gemini'));
      // The card opens at its loading height.
      assertEquals(156, Math.round(card.parentElement!.offsetHeight));

      reply({explanation: 'An explanation.'});
      await whenAttributeIs(
          card.querySelector<HTMLElement>('.explanation')!, 'aria-busy',
          'false');
      assertTrue(isShown('.close-button'));
      assertTrue(isShown('.disclaimer'));
      assertTrue(isShown('.ask-gemini'));
      assertEquals(null, card.querySelector('.ghost-loader'));
    });

    test('CardOpensOverChips', async () => {
      await showOverlay({prompt: true});
      await select(
          {x: 0.5, y: 0.5, width: 0.1, height: 0.1},
          [cardChip(), chip('Ask Gemini')]);

      await clickCardChip(fakeCard(200));

      // The chips stay under the card, out of reach, and the clicked one is
      // marked so its label fades out while the others dim.
      const row = query('.action-chips-row');
      assertNotEquals('none', getComputedStyle(row).display);
      assertTrue(row.hasAttribute('card-open'));
      assertTrue(row.inert);
      const [explainChip, askGeminiChip] = chips();
      assertTrue(explainChip!.hasAttribute('opened'));
      assertFalse(askGeminiChip!.hasAttribute('opened'));
      assertEquals('0', getComputedStyle(askGeminiChip!).opacity);
      const rowRect = row.getBoundingClientRect();
      const hostRect = query('#inlineFulfillmentHost').getBoundingClientRect();
      assertNear(rowRect.left, hostRect.left, 'left');
      assertNear(rowRect.top, hostRect.top, 'top');
    });

    test('ButtonsDimOnClickBeforeCardShows', async () => {
      await showOverlay({prompt: true});
      await select(
          {x: 0.5, y: 0.5, width: 0.1, height: 0.1},
          [cardChip(), chip('Ask Gemini')]);
      const host =
          query('#inlineFulfillmentHost') as InlineFulfillmentHostElement;
      let loaded!: () => void;
      const loading = new Promise<void>(resolve => {
        loaded = resolve;
      });
      host.loaders = new Map([[
        FAKE_CARD,
        async () => {
          await loading;
          return {
            create: () => {
              return {
                element: fakeCard(200),
                interfaceName: GenericAssociatedInterface.$interfaceName,
                remote: new GenericAssociatedInterfaceRemote(),
              };
            },
          };
        },
      ]]);

      chips()[0]!.click();
      await overlay.updateComplete;

      // The other buttons dim while the card loads; the clicked chip keeps its
      // label until the card opens.
      const row = query('.action-chips-row');
      assertTrue(row.hasAttribute('dim'));
      assertFalse(row.hasAttribute('card-open'));
      assertTrue(chips()[0]!.hasAttribute('opened'));
      assertFalse(chips()[1]!.hasAttribute('opened'));

      loaded();
      await handler.whenCalled('executeSuggestedAction');
      await waitForPromptToSettle();
      assertTrue(row.hasAttribute('dim'));
      assertTrue(row.hasAttribute('card-open'));
    });

    test('CardCloseDismissesRightAway', async () => {
      await showOverlay({prompt: true});
      await select({x: 0.5, y: 0.5, width: 0.1, height: 0.1}, [cardChip()]);
      const card = fakeCard(200);
      await clickCardChip(card);

      card.dispatchEvent(new CustomEvent('close-click', {bubbles: true}));

      // The overlay closes without collapsing the card first.
      assertEquals(1, handler.getCallCount('dismissOverlay'));
    });
  });
});
