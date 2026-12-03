// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://new-tab-page/lazy_load.js';

import type {OnboardingBannerElement, OnboardingPreset, OnboardingPresetClickDetail} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertDeepEquals, assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome://webui-test/test_util.js';

const PRODUCTIVITY: OnboardingPreset = {
  id: 'productivity',
  label: 'Productivity',
  description: 'Your day in cards',
  thumbnailUrl: 'icons/link.svg',
};

const ZEN: OnboardingPreset = {
  id: 'zen',
  label: 'Zen',
  description: 'Just a quote',
  thumbnailUrl: 'icons/info.svg',
};

const CLASSIC: OnboardingPreset = {
  id: 'classic',
  label: 'Classic',
  description: 'Search and shortcuts',
  thumbnailUrl: 'icons/chevron.svg',
};

// The default preset is deliberately not the first one.
const TEST_PRESETS: OnboardingPreset[] = [PRODUCTIVITY, ZEN, CLASSIC];

suite('NewTabPageModulesOnboardingBannerTest', () => {
  let banner: OnboardingBannerElement;
  let events: string[];

  async function createBanner(
      presets: OnboardingPreset[],
      activePresetId: string|null = null): Promise<void> {
    banner = document.createElement('ntp-onboarding-banner');
    banner.presets = presets;
    banner.activePresetId = activePresetId;
    banner.defaultPresetId = CLASSIC.id;

    events = [];
    banner.addEventListener('preset-click', e => {
      const detail = (e as CustomEvent<OnboardingPresetClickDetail>).detail;
      events.push(`preset-click:${detail.presetId}`);
    });
    for (const name of ['keep-click', 'switch-back-click', 'dismiss-click']) {
      banner.addEventListener(name, () => events.push(name));
    }

    document.body.appendChild(banner);
    await microtasksFinished();
  }

  async function setActivePreset(activePresetId: string|null): Promise<void> {
    banner.activePresetId = activePresetId;
    await microtasksFinished();
  }

  async function setDefaultPreset(defaultPresetId: string|null): Promise<void> {
    banner.defaultPresetId = defaultPresetId;
    await microtasksFinished();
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

  function getCards(): HTMLElement[] {
    return Array.from(
        banner.$.presets.querySelectorAll<HTMLElement>('.preset'));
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
    assertEquals(
        secondaryButtonText, banner.$.secondaryButton.textContent.trim());
  }

  function assertInitialButtons(suggestedPreset: OnboardingPreset) {
    assertButtonTexts(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingTryPresetButton', suggestedPreset.label),
        loadTimeData.getString('widgetPlatformOnboardingDismissButton'));
  }

  function assertTrialButtons(
      trialPreset: OnboardingPreset, defaultPreset: OnboardingPreset) {
    assertButtonTexts(
        loadTimeData.getStringF(
            'widgetPlatformOnboardingKeepPresetButton', trialPreset.label),
        loadTimeData.getStringF(
            'widgetPlatformOnboardingSwitchBackButton', defaultPreset.label));
  }

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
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
    assertFalse(banner.$.secondaryButton.classList.contains('action-button'));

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

  test('follows the order of the given presets', async () => {
    await createBanner([CLASSIC, ZEN, PRODUCTIVITY]);

    assertDeepEquals(['classic', 'zen', 'productivity'], getCardIds());
    // The primary button offers the first preset that is not the default one.
    assertInitialButtons(ZEN);
    getPrimaryButton().click();
    assertDeepEquals(['preset-click:zen'], events);
  });

  test('defaults to the first preset', async () => {
    await createBanner(TEST_PRESETS);
    await setDefaultPreset(null);

    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertInitialButtons(ZEN);

    await setActivePreset('classic');
    assertTrialButtons(CLASSIC, PRODUCTIVITY);
    assertDeepEquals(['classic'], getCurrentCardIds());
  });

  test('treats unknown preset ids as unset', async () => {
    await createBanner(TEST_PRESETS, 'unknown');

    assertDeepEquals(['classic'], getCurrentCardIds());
    assertInitialButtons(PRODUCTIVITY);

    await setDefaultPreset('unknown');
    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertInitialButtons(ZEN);
  });

  test('has no primary button with only the default preset', async () => {
    await createBanner([CLASSIC]);

    assertDeepEquals(['classic'], getCardIds());
    assertFalse(!!banner.shadowRoot.querySelector('#primaryButton'));
    assertEquals(
        loadTimeData.getString('widgetPlatformOnboardingDismissButton'),
        banner.$.secondaryButton.textContent.trim());
  });

  test('shows the trial state', async () => {
    await createBanner(TEST_PRESETS);
    assertDeepEquals(['classic'], getCurrentCardIds());
    const primaryButton = getPrimaryButton();

    await setActivePreset('productivity');
    assertTrialButtons(PRODUCTIVITY, CLASSIC);
    // The buttons are updated in place, so that they keep the keyboard focus.
    assertEquals(primaryButton, getPrimaryButton());
    assertDeepEquals(['productivity'], getCurrentCardIds());
    assertEquals('true', getCard('productivity').ariaDisabled);
    assertEquals('false', getCard('classic').ariaDisabled);
    assertEquals(
        CLASSIC.description, getText(getCard('classic'), '.description'));

    await setActivePreset('zen');
    assertTrialButtons(ZEN, CLASSIC);
    assertDeepEquals(['zen'], getCurrentCardIds());

    await setActivePreset('classic');
    assertInitialButtons(PRODUCTIVITY);
    assertDeepEquals(['classic'], getCurrentCardIds());
  });

  test('fires events in the initial state', async () => {
    await createBanner(TEST_PRESETS);

    getCard('zen').click();
    // The card of the active preset is disabled.
    getCard('classic').click();
    getPrimaryButton().click();
    banner.$.secondaryButton.click();

    assertDeepEquals(
        ['preset-click:zen', 'preset-click:productivity', 'dismiss-click'],
        events);
  });

  test('fires events in the trial state', async () => {
    await createBanner(TEST_PRESETS, 'productivity');

    // The card of the active preset is disabled.
    getCard('productivity').click();
    getCard('zen').click();
    getCard('classic').click();
    getPrimaryButton().click();
    banner.$.secondaryButton.click();

    assertDeepEquals(
        [
          'preset-click:zen',
          'preset-click:classic',
          'keep-click',
          'switch-back-click',
        ],
        events);
  });

  test('shows the given thumbnails', async () => {
    await createBanner(TEST_PRESETS);

    for (const preset of TEST_PRESETS) {
      const thumbnail = getCard(preset.id).querySelector('img');
      assertTrue(!!thumbnail);
      assertEquals(preset.thumbnailUrl, thumbnail.getAttribute('src'));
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
});
