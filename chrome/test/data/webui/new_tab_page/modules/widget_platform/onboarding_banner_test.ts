// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {OnboardingBannerElement} from 'chrome://new-tab-page/lazy_load.js';
import {WidgetPlatformProxy} from 'chrome://new-tab-page/lazy_load.js';
import type {PresetDetails, WidgetPlatformPageRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {WidgetPlatformPageHandlerRemote, widgetPlatformProxyFactory} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

const PRODUCTIVITY: PresetDetails = {
  id: 'productivity',
  label: 'Productivity',
  description: 'Your day in cards',
  onboardingThumbnailUrl: 'icons/link.svg',
  edited: false,
  sidePanelDescription: 'Google Calendar and Google Drive',
};

const ZEN: PresetDetails = {
  id: 'zen',
  label: 'Zen',
  description: 'Just a quote',
  onboardingThumbnailUrl: 'icons/info.svg',
  edited: false,
  sidePanelDescription: 'No widgets',
};

const CLASSIC: PresetDetails = {
  id: 'classic',
  label: 'Classic',
  description: 'Search and shortcuts',
  onboardingThumbnailUrl: 'icons/chevron.svg',
  edited: false,
  sidePanelDescription: 'The search box and your shortcuts',
};

// The default preset is deliberately not the first one.
const TEST_PRESETS: PresetDetails[] = [PRODUCTIVITY, ZEN, CLASSIC];

suite('NewTabPageModulesOnboardingBannerTest', () => {
  let banner: OnboardingBannerElement;
  let handler: TestMock<WidgetPlatformPageHandlerRemote>;
  let callbackRouterRemote: WidgetPlatformPageRemote;
  let origDefaultPresetId: string;

  suiteSetup(() => {
    origDefaultPresetId =
        loadTimeData.getString('widgetPlatformDefaultPresetId');
  });

  async function pushState(
      activePresetId: string|null, previewing: boolean = true): Promise<void> {
    callbackRouterRemote.setWidgetPlatformState({
      activePresetId,
      layout: [],
      previewing,
      browseWidgetsDismissed: false,
    });
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function pushPresetDetails(presets: PresetDetails[]): Promise<void> {
    callbackRouterRemote.setWidgetPresetDetails(presets);
    await callbackRouterRemote.$.flushForTesting();
    await microtasksFinished();
  }

  async function createBanner(
      presets: PresetDetails[], activePresetId: string|null = null,
      previewing: boolean = true): Promise<void> {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    WidgetPlatformProxy.resetInstanceForTesting();
    banner = document.createElement('ntp-onboarding-banner');
    document.body.appendChild(banner);
    await pushPresetDetails(presets);
    await pushState(activePresetId, previewing);
  }

  function getText(parent: ParentNode, selector: string): string {
    const element = parent.querySelector(selector);
    assertTrue(!!element);
    return element.textContent.trim();
  }

  function getPrimaryButton(): HTMLElement {
    const button =
        banner.shadowRoot.querySelector<HTMLElement>('#primaryButton');
    assertTrue(!!button);
    return button;
  }

  function getSecondaryButton(): HTMLElement {
    const button =
        banner.shadowRoot.querySelector<HTMLElement>('#secondaryButton');
    assertTrue(!!button);
    return button;
  }

  function getCloseButton(): HTMLElement {
    const button = banner.shadowRoot.querySelector<HTMLElement>('#closeButton');
    assertTrue(!!button);
    return button;
  }

  function getUndoToastMessage(): string {
    return getText(banner.shadowRoot, '#undoToastMessage');
  }

  async function clickUndoButton(): Promise<void> {
    const button = banner.shadowRoot.querySelector<HTMLElement>('#undoButton');
    assertTrue(!!button);
    button.click();
    await microtasksFinished();
  }

  function getCards(): HTMLElement[] {
    const presets = banner.shadowRoot.querySelector<HTMLElement>('#presets');
    assertTrue(!!presets);
    return Array.from(presets.querySelectorAll<HTMLElement>('.preset'));
  }

  function getCard(presetId: string): HTMLElement {
    const card = getCards().find(card => card.dataset['presetId'] === presetId);
    assertTrue(!!card);
    return card;
  }

  function getCardIds(): Array<string|undefined> {
    return getCards().map(card => card.dataset['presetId']);
  }

  function getCurrentCardIds(): Array<string|undefined> {
    const currentText =
        loadTimeData.getString('widgetPlatformOnboardingCurrentPreset');
    return getCards()
        .filter(card => getText(card, '.description') === currentText)
        .map(card => card.dataset['presetId']);
  }

  function assertButtonTexts(
      primaryButtonText: string, secondaryButtonText: string) {
    assertEquals(primaryButtonText, getPrimaryButton().textContent.trim());
    assertEquals(secondaryButtonText, getSecondaryButton().textContent.trim());
  }

  function assertInitialButtons(suggestedPreset: PresetDetails) {
    assertButtonTexts(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingTryPresetButton', suggestedPreset.label),
        loadTimeData.getString('widgetPlatformOnboardingDisableButton'));
  }

  function assertTrialButtons(
      trialPreset: PresetDetails, defaultPreset: PresetDetails) {
    assertButtonTexts(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingKeepPresetButton', trialPreset.label),
        loadTimeData.getStringF(
            'widgetPlatformOnboardingSwitchBackButton', defaultPreset.label));
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(WidgetPlatformPageHandlerRemote, mock => {
      const {instance, remote} = widgetPlatformProxyFactory.createForTest(mock);
      widgetPlatformProxyFactory.setInstance(instance);
      callbackRouterRemote = remote;
    });
    WidgetPlatformProxy.resetInstanceForTesting();
  });

  teardown(() => {
    WidgetPlatformProxy.resetInstanceForTesting();
    loadTimeData.overrideValues(
        {widgetPlatformDefaultPresetId: origDefaultPresetId});
  });

  test(
      'renders content, notifies state, and records one impression only ' +
          'while shown',
      async () => {
        const stateEvents: Array<{shown: boolean}> = [];
        banner = document.createElement('ntp-onboarding-banner');
        banner.addEventListener('onboarding-state-changed', (e: Event) => {
          stateEvents.push((e as CustomEvent<{shown: boolean}>).detail);
        });
        document.body.appendChild(banner);
        await microtasksFinished();

        assertFalse(banner.hasAttribute('shown'));
        assertFalse(!!banner.shadowRoot.querySelector('#container'));
        assertEquals(0, banner.offsetHeight);
        assertEquals(0, handler.getCallCount('recordOnboardingImpression'));
        assertDeepEquals([], stateEvents);

        await pushState(CLASSIC.id, /*previewing=*/ false);
        assertFalse(banner.hasAttribute('shown'));
        assertDeepEquals([{shown: false}], stateEvents);
        assertEquals(0, handler.getCallCount('recordOnboardingImpression'));

        await pushPresetDetails(TEST_PRESETS);
        assertFalse(banner.hasAttribute('shown'));
        assertDeepEquals([{shown: false}], stateEvents);

        await pushState(CLASSIC.id, /*previewing=*/ true);
        assertTrue(banner.hasAttribute('shown'));
        assertTrue(!!banner.shadowRoot.querySelector('#container'));
        assertEquals(1, handler.getCallCount('recordOnboardingImpression'));
        assertDeepEquals([{shown: false}, {shown: true}], stateEvents);

        banner.focusMode = true;
        await microtasksFinished();
        assertFalse(banner.hasAttribute('shown'));
        assertFalse(!!banner.shadowRoot.querySelector('#container'));
        assertEquals(0, banner.offsetHeight);
        assertEquals(1, handler.getCallCount('recordOnboardingImpression'));
        assertDeepEquals(
            [{shown: false}, {shown: true}, {shown: false}], stateEvents);

        banner.focusMode = false;
        await microtasksFinished();
        assertTrue(banner.hasAttribute('shown'));
        assertTrue(!!banner.shadowRoot.querySelector('#container'));
        assertEquals(1, handler.getCallCount('recordOnboardingImpression'));
        assertDeepEquals(
            [{shown: false}, {shown: true}, {shown: false}, {shown: true}],
            stateEvents);
      });

  test('shows the initial state', async () => {
    await createBanner(TEST_PRESETS);

    assertEquals(
        loadTimeData.getString('widgetPlatformOnboardingEyebrow'),
        getText(banner.shadowRoot, '#eyebrow'));
    assertEquals(
        loadTimeData.getString('widgetPlatformOnboardingTitle'),
        getText(banner.shadowRoot, '#title'));
    assertEquals(
        loadTimeData.getString('widgetPlatformOnboardingDescription'),
        getText(banner.shadowRoot, '#description'));

    assertInitialButtons(PRODUCTIVITY);
    assertTrue(getPrimaryButton().classList.contains('action-button'));
    assertFalse(getSecondaryButton().classList.contains('action-button'));
    const closeLabel = loadTimeData.getString('close');
    const closeButton = getCloseButton();
    assertTrue(isVisible(closeButton));
    assertEquals(closeLabel, closeButton.ariaLabel);
    assertEquals(closeLabel, closeButton.title);

    assertDeepEquals(['productivity', 'zen', 'classic'], getCardIds());

    const productivity = getCard('productivity');
    assertEquals(PRODUCTIVITY.label, getText(productivity, '.name'));
    assertEquals(
        PRODUCTIVITY.description, getText(productivity, '.description'));
    assertEquals('false', productivity.ariaDisabled);

    const zen = getCard('zen');
    assertEquals(ZEN.label, getText(zen, '.name'));
    assertEquals(ZEN.description, getText(zen, '.description'));
    assertEquals('false', zen.ariaDisabled);

    // An unset active preset is treated as the default preset.
    const classic = getCard('classic');
    assertEquals(CLASSIC.label, getText(classic, '.name'));
    assertEquals(
        loadTimeData.getString('widgetPlatformOnboardingCurrentPreset'),
        getText(classic, '.description'));
    assertEquals('true', classic.ariaDisabled);
  });

  test('places the default preset last', async () => {
    await createBanner([CLASSIC, ZEN, PRODUCTIVITY]);

    assertDeepEquals(['zen', 'productivity', 'classic'], getCardIds());
    // The primary button offers the first preset that is not the default one.
    assertInitialButtons(ZEN);
    getPrimaryButton().click();
    await microtasksFinished();
    assertDeepEquals([['zen', true]], handler.getArgs('setActiveWidgetPreset'));
  });

  test('defaults to the first preset', async () => {
    loadTimeData.overrideValues({widgetPlatformDefaultPresetId: ''});
    await createBanner(TEST_PRESETS);

    assertDeepEquals(['zen', 'classic', 'productivity'], getCardIds());
    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertInitialButtons(ZEN);

    await pushState('classic');
    assertTrialButtons(CLASSIC, PRODUCTIVITY);
    assertDeepEquals(['classic'], getCurrentCardIds());
  });

  test('treats unknown preset ids as unset', async () => {
    await createBanner(TEST_PRESETS, 'unknown');

    assertDeepEquals(['classic'], getCurrentCardIds());
    assertInitialButtons(PRODUCTIVITY);

    loadTimeData.overrideValues({widgetPlatformDefaultPresetId: 'unknown'});
    await createBanner(TEST_PRESETS);
    assertDeepEquals(['zen', 'classic', 'productivity'], getCardIds());
    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertInitialButtons(ZEN);
  });

  test('hides when only one preset exists', async () => {
    const stateEvents: Array<{shown: boolean}> = [];
    banner = document.createElement('ntp-onboarding-banner');
    banner.addEventListener('onboarding-state-changed', (e: Event) => {
      stateEvents.push((e as CustomEvent<{shown: boolean}>).detail);
    });
    document.body.appendChild(banner);
    await pushPresetDetails([CLASSIC]);
    await pushState(CLASSIC.id, /*previewing=*/ true);

    assertFalse(banner.hasAttribute('shown'));
    assertFalse(!!banner.shadowRoot.querySelector('#container'));
    assertDeepEquals([{shown: false}], stateEvents);
    assertEquals(0, handler.getCallCount('recordOnboardingImpression'));
  });

  test('shows the trial state', async () => {
    await createBanner(TEST_PRESETS);
    assertDeepEquals(['classic'], getCurrentCardIds());
    const primaryButton = getPrimaryButton();

    await pushState('productivity');
    assertTrialButtons(PRODUCTIVITY, CLASSIC);
    // The buttons are updated in place, so that they keep the keyboard focus.
    assertEquals(primaryButton, getPrimaryButton());
    assertTrue(isVisible(getCloseButton()));
    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertEquals('true', getCard('productivity').ariaDisabled);
    assertEquals('false', getCard('classic').ariaDisabled);
    assertEquals(
        CLASSIC.description, getText(getCard('classic'), '.description'));

    await pushState('zen');
    assertTrialButtons(ZEN, CLASSIC);
    assertDeepEquals(['zen'], getCurrentCardIds());

    await pushState('classic');
    assertInitialButtons(PRODUCTIVITY);
    assertDeepEquals(['classic'], getCurrentCardIds());
  });

  test(
      'switches preset on card or primary button click with undo', async () => {
        await createBanner(TEST_PRESETS, CLASSIC.id);

        // The card of the active preset is disabled.
        getCard('classic').click();
        await microtasksFinished();
        assertEquals(0, handler.getCallCount('setActiveWidgetPreset'));
        assertFalse(banner.$.undoToast.open);

        getPrimaryButton().click();
        await microtasksFinished();
        assertDeepEquals(
            [['productivity', true]], handler.getArgs('setActiveWidgetPreset'));
        assertTrue(banner.$.undoToast.open);
        assertEquals(
            loadTimeData.getStringF(
                'widgetPlatformOnboardingSwitchedToast', PRODUCTIVITY.label),
            getUndoToastMessage());

        await pushState('productivity');
        assertTrue(banner.$.undoToast.open);

        await clickUndoButton();
        assertDeepEquals(
            [['productivity', true], ['classic', true]],
            handler.getArgs('setActiveWidgetPreset'));
        assertFalse(banner.$.undoToast.open);

        getCard('zen').click();
        await microtasksFinished();
        assertDeepEquals(
            ['zen', true], handler.getArgs('setActiveWidgetPreset').at(-1));
        assertTrue(banner.$.undoToast.open);
        assertEquals(
            loadTimeData.getStringF(
                'widgetPlatformOnboardingSwitchedToast', ZEN.label),
            getUndoToastMessage());
      });

  test('switches back to default preset with undo', async () => {
    await createBanner(TEST_PRESETS, PRODUCTIVITY.id);

    getSecondaryButton().click();
    await microtasksFinished();
    assertDeepEquals(
        [['classic', true]], handler.getArgs('setActiveWidgetPreset'));
    assertTrue(banner.$.undoToast.open);
    assertEquals(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingSwitchedToast', CLASSIC.label),
        getUndoToastMessage());

    await pushState('classic');
    assertTrue(banner.$.undoToast.open);

    await clickUndoButton();
    assertDeepEquals(
        [['classic', true], ['productivity', true]],
        handler.getArgs('setActiveWidgetPreset'));
    assertFalse(banner.$.undoToast.open);
  });

  test('keeps trial preset with undo after banner hides', async () => {
    await createBanner(TEST_PRESETS, PRODUCTIVITY.id);

    getPrimaryButton().click();
    await microtasksFinished();
    assertDeepEquals(
        [['productivity', false]], handler.getArgs('setActiveWidgetPreset'));
    assertTrue(banner.$.undoToast.open);
    assertEquals(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingKeptToast', PRODUCTIVITY.label),
        getUndoToastMessage());

    await pushState(PRODUCTIVITY.id, /*previewing=*/ false);
    assertFalse(banner.hasAttribute('shown'));
    assertFalse(!!banner.shadowRoot.querySelector('#container'));
    assertTrue(banner.$.undoToast.open);

    await clickUndoButton();
    assertDeepEquals(
        [['productivity', false], ['productivity', true]],
        handler.getArgs('setActiveWidgetPreset'));
    assertFalse(banner.$.undoToast.open);
  });

  test(
      'disables preview from secondary and close buttons with undo',
      async () => {
        await createBanner(TEST_PRESETS, CLASSIC.id);

        getSecondaryButton().click();
        await microtasksFinished();
        assertDeepEquals(
            [['classic', false]], handler.getArgs('setActiveWidgetPreset'));
        assertTrue(banner.$.undoToast.open);
        assertEquals(
            loadTimeData.getString('widgetPlatformOnboardingDismissedToast'),
            getUndoToastMessage());

        await pushState(CLASSIC.id, /*previewing=*/ false);
        assertFalse(banner.hasAttribute('shown'));
        assertFalse(!!banner.shadowRoot.querySelector('#container'));
        assertTrue(banner.$.undoToast.open);

        await clickUndoButton();
        assertDeepEquals(
            [['classic', false], ['classic', true]],
            handler.getArgs('setActiveWidgetPreset'));

        await pushState(PRODUCTIVITY.id, /*previewing=*/ true);
        assertTrue(banner.hasAttribute('shown'));

        getCloseButton().click();
        await microtasksFinished();
        assertDeepEquals(
            ['productivity', false],
            handler.getArgs('setActiveWidgetPreset').at(-1));
        assertTrue(banner.$.undoToast.open);
        assertEquals(
            loadTimeData.getString('widgetPlatformOnboardingDismissedToast'),
            getUndoToastMessage());

        await pushState(PRODUCTIVITY.id, /*previewing=*/ false);
        assertFalse(banner.hasAttribute('shown'));
        assertTrue(banner.$.undoToast.open);

        await clickUndoButton();
        assertDeepEquals(
            ['productivity', true],
            handler.getArgs('setActiveWidgetPreset').at(-1));
      });

  test('replaces active undo toast in place', async () => {
    await createBanner(TEST_PRESETS, CLASSIC.id);

    getPrimaryButton().click();
    await microtasksFinished();
    assertEquals(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingSwitchedToast', PRODUCTIVITY.label),
        getUndoToastMessage());

    await pushState('productivity');
    getSecondaryButton().click();
    await microtasksFinished();
    assertTrue(banner.$.undoToast.open);
    assertEquals(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingSwitchedToast', CLASSIC.label),
        getUndoToastMessage());
  });

  test(
      'dismisses stale undo toast based on previewing and preset', async () => {
        await createBanner(TEST_PRESETS, CLASSIC.id);

        getPrimaryButton().click();
        await microtasksFinished();
        await pushState('productivity');
        assertTrue(banner.$.undoToast.open);

        // Hiding the banner (e.g. entering Focus mode) while previewing stays
        // true does not dismiss the toast.
        banner.focusMode = true;
        await microtasksFinished();
        assertFalse(banner.hasAttribute('shown'));
        assertTrue(banner.$.undoToast.open);

        // An external state change that diverges from the expected state
        // dismisses the toast.
        await pushState('productivity', /*previewing=*/ false);
        assertFalse(banner.$.undoToast.open);
      });

  test('shows the given thumbnails', async () => {
    await createBanner(TEST_PRESETS);

    for (const preset of TEST_PRESETS) {
      const thumbnail = getCard(preset.id).querySelector('img');
      assertTrue(!!thumbnail);
      assertEquals(
          preset.onboardingThumbnailUrl, thumbnail.getAttribute('src'));
    }
  });

  test('sizes the card of the active preset like the others', async () => {
    await createBanner(TEST_PRESETS);
    // Wide enough for the banner to lay out the cards at their fixed size.
    banner.style.width = '1080px';

    const referenceCard = getCard('productivity');
    const referenceThumbnail =
        referenceCard.querySelector<HTMLElement>('.thumbnail');
    assertTrue(!!referenceThumbnail);
    assertTrue(referenceCard.offsetWidth > 0);
    assertTrue(referenceThumbnail.offsetWidth > 0);
    assertTrue(referenceThumbnail.offsetHeight > 0);

    for (const card of getCards()) {
      assertEquals(referenceCard.offsetWidth, card.offsetWidth);
      const thumbnail = card.querySelector<HTMLElement>('.thumbnail');
      assertTrue(!!thumbnail);
      assertEquals(referenceThumbnail.offsetWidth, thumbnail.offsetWidth);
      assertEquals(referenceThumbnail.offsetHeight, thumbnail.offsetHeight);
    }
  });

  test('keeps the close button clear of the content', async () => {
    // Long enough to wrap, so that it reaches the end of its line.
    const eyebrow = loadTimeData.getString('widgetPlatformOnboardingEyebrow');
    loadTimeData.overrideValues(
        {widgetPlatformOnboardingEyebrow: eyebrow.repeat(10)});
    await createBanner(TEST_PRESETS);
    loadTimeData.overrideValues({widgetPlatformOnboardingEyebrow: eyebrow});

    const eyebrowElement = banner.shadowRoot.querySelector('#eyebrow');
    assertTrue(!!eyebrowElement);
    const eyebrowText = document.createRange();
    eyebrowText.selectNodeContents(eyebrowElement);

    // Returns where the button starts once the banner has the given width.
    function getCloseButtonStart(width: number): number {
      banner.style.width = `${width}px`;
      const bannerRect = banner.getBoundingClientRect();
      const buttonRect = getCloseButton().getBoundingClientRect();
      assertNear(12, buttonRect.top - bannerRect.top, 1);
      assertNear(12, bannerRect.right - buttonRect.right, 1);
      return buttonRect.left;
    }

    // The cards are next to the button while they are next to the text.
    let closeButtonStart = getCloseButtonStart(1080);
    for (const card of getCards()) {
      assertTrue(card.getBoundingClientRect().right <= closeButtonStart);
    }

    // The eyebrow is next to the button once the cards are below the text.
    for (const width of [700, 600, 400, 280]) {
      closeButtonStart = getCloseButtonStart(width);
      for (const rect of eyebrowText.getClientRects()) {
        assertTrue(rect.right <= closeButtonStart, `at ${width}px`);
      }
    }
  });
});
