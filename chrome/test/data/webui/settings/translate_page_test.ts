// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// clang-format off
import {PromiseResolver} from 'chrome://resources/js/promise_resolver.js';
import type {CrCollapseElement, CrIconButtonElement, LanguageHelper, SettingsAddLanguagesDialogElement, SettingsTranslatePageElement} from 'chrome://settings/lazy_load.js';
import {LanguageHelperImpl, LanguagesBrowserProxyImpl, getLanguageHelperInstance} from 'chrome://settings/lazy_load.js';
import {loadTimeData, PrefsBrowserProxy, PrefService} from 'chrome://settings/settings.js';
import {assertDeepEquals, assertEquals, assertTrue, assertFalse} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {getFakeLanguagePrefs} from './fake_language_settings_private.js';
import {TestLanguagesBrowserProxy} from './test_languages_browser_proxy.js';
import {TestPrefsBrowserProxy} from './test_prefs_browser_proxy.js';
// clang-format on

suite('TranslatePage', function() {
  let languageHelper: LanguageHelper;
  let translatePage: SettingsTranslatePageElement;
  let browserProxy: TestLanguagesBrowserProxy;
  let prefService: PrefService;

  const translateTarget = 'translate_recent_target';
  // Always Translate language pref name for the platform.
  const alwaysTranslatePref = 'translate_allowlists';
  const neverTranslatePref = 'translate_blocked_languages';

  setup(async function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    const prefsBrowserProxy = new TestPrefsBrowserProxy(getFakeLanguagePrefs());
    PrefsBrowserProxy.setInstance(prefsBrowserProxy);
    PrefService.resetInstanceForTesting();
    prefService = PrefService.getInstance();
    await prefService.whenInitialized();

    // Set up test browser proxy.
    browserProxy = new TestLanguagesBrowserProxy();
    LanguagesBrowserProxyImpl.setInstance(browserProxy);

    LanguageHelperImpl.resetInstanceForTesting();
    languageHelper = getLanguageHelperInstance();
    await languageHelper.whenReady();

    translatePage = document.createElement('settings-translate-page');
    document.body.appendChild(translatePage);
    await microtasksFinished();
  });

  suite('TranslateSettings', function() {
    test('change target language', function() {
      const targetLanguageSelector =
          translatePage.shadowRoot.querySelector<HTMLSelectElement>(
              '#targetLanguage');
      assertTrue(!!targetLanguageSelector);

      assertEquals(
          targetLanguageSelector.value,
          prefService.getPref(translateTarget).value);

      targetLanguageSelector.value = 'sw';
      targetLanguageSelector.dispatchEvent(new CustomEvent('change'));

      assertEquals(prefService.getPref(translateTarget).value, 'sw');
    });

    test('never translate display', async function() {
      // Disable a language not in fake_language_settings_private. The language
      // should not be shown in the never translate list.
      languageHelper.disableTranslateLanguage('eo');
      await microtasksFinished();

      const neverTranslateDiv =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#neverTranslateList');
      assertTrue(!!neverTranslateDiv);

      // Only one language should be shown in the UI.
      let listItems =
          neverTranslateDiv.querySelectorAll<HTMLElement>('.list-item');
      assertEquals(1, listItems.length);

      // But two should be in the preference (since en-US is the default).
      assertDeepEquals(
          ['en-US', 'eo'], prefService.getPref(neverTranslatePref).value);

      // Disable a language that is in fake_language_settings_private. The
      // language should be shown in the never translate list.
      languageHelper.disableTranslateLanguage('nb');
      await microtasksFinished();

      // Two items should now be shown.
      listItems = neverTranslateDiv.querySelectorAll<HTMLElement>('.list-item');
      assertEquals(2, listItems.length);

      // But three should be on the never translate list
      assertDeepEquals(
          ['en-US', 'eo', 'nb'], prefService.getPref(neverTranslatePref).value);
    });

    test('always translate display', async function() {
      // Add a language not in fake_language_settings_private. The language
      // should not be shown in the always translate list.
      languageHelper.setLanguageAlwaysTranslateState('eo', true);
      await microtasksFinished();

      const alwaysTranslateDiv =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#alwaysTranslateList');
      assertTrue(!!alwaysTranslateDiv);

      // No languages should be shown on the UI.
      let listItems =
          alwaysTranslateDiv.querySelectorAll<HTMLElement>('.list-item');
      assertEquals(0, listItems.length);

      // But one should be on the always translate list
      assertDeepEquals(
          ['eo'],
          Object.keys(
              prefService.getPref<Record<string, unknown>>(alwaysTranslatePref)
                  .value));

      // Add a language that is in fake_language_settings_private. The
      // language should be shown in the always translate list.
      languageHelper.setLanguageAlwaysTranslateState('nb', true);
      await microtasksFinished();

      // // There should now be only one item shown.
      listItems =
          alwaysTranslateDiv.querySelectorAll<HTMLElement>('.list-item');
      assertEquals(1, listItems.length);

      // But two should be on the always translate list
      assertDeepEquals(
          ['eo', 'nb'],
          Object.keys(
              prefService.getPref<Record<string, unknown>>(alwaysTranslatePref)
                  .value));
    });

    test('never translate remove icon enabled state', async function() {
      // The icon should be disabled if there is only one element on the list
      // and enabled if there are more than one.
      const neverTranslateDiv =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#neverTranslateList');
      assertTrue(!!neverTranslateDiv);

      // Initially only one disabled icon
      let deleteIcons = neverTranslateDiv.querySelectorAll<CrIconButtonElement>(
          '.icon-delete-gray');
      assertEquals(1, deleteIcons.length);
      assertTrue(deleteIcons[0]!.disabled);

      // Add another language to never translate.
      languageHelper.disableTranslateLanguage('sw');
      await microtasksFinished();

      // All icons should be enabled now.
      deleteIcons = neverTranslateDiv.querySelectorAll<CrIconButtonElement>(
          '.icon-delete-gray');
      assertEquals(2, deleteIcons.length);
      for (const icon of deleteIcons) {
        assertFalse(icon.disabled);
      }

      // Remove language and icon should be disabled again.
      languageHelper.enableTranslateLanguage('sw');
      await microtasksFinished();

      // All icons should be enabled now.
      deleteIcons = neverTranslateDiv.querySelectorAll<CrIconButtonElement>(
          '.icon-delete-gray');
      assertEquals(1, deleteIcons.length);
      assertTrue(deleteIcons[0]!.disabled);
    });

    test('translate.enable toggle', function() {
      const settingsToggle =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#offerTranslateOtherLanguages');
      assertTrue(!!settingsToggle);

      // Clicking on the toggle switches it to false.
      settingsToggle.click();
      let newToggleValue =
          prefService.getPref<boolean>('translate.enabled').value;
      assertFalse(newToggleValue);

      // Clicking on the toggle switches it to true again.
      settingsToggle.click();
      newToggleValue = prefService.getPref<boolean>('translate.enabled').value;
      assertTrue(newToggleValue);
    });
  });

  suite('AlwaysTranslateDialog', function() {
    let dialog: SettingsAddLanguagesDialogElement;
    let dialogClosedResolver: PromiseResolver<void>;
    let dialogClosedObserver: MutationObserver;

    // Resolves the PromiseResolver if the mutation includes removal of the
    // settings-add-languages-dialog.
    // TODO(michaelpg): Extract into a common method similar to
    // whenAttributeIs for use elsewhere.
    function onMutation(
        mutations: MutationRecord[], observer: MutationObserver) {
      if (mutations.some(function(mutation) {
            return mutation.type === 'childList' &&
                Array.from(mutation.removedNodes).includes(dialog);
          })) {
        // Sanity check: the dialog should no longer be in the DOM.
        assertEquals(
            null,
            translatePage.shadowRoot.querySelector(
                'settings-add-languages-dialog'));
        observer.disconnect();
        assertTrue(!!dialogClosedResolver);
        dialogClosedResolver.resolve();
      }
    }

    setup(async function() {
      const addLanguagesButton =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#addAlwaysTranslate');
      const whenDialogOpen = eventToPromise('cr-dialog-open', translatePage);
      assertTrue(!!addLanguagesButton);
      addLanguagesButton.click();

      // The page stamps the dialog, registers listeners, and populates the
      // iron-list asynchronously at microtask timing, so wait for a new
      // task.
      await whenDialogOpen;

      dialog = translatePage.shadowRoot.querySelector(
          'settings-add-languages-dialog')!;
      assertTrue(!!dialog);
      assertEquals(dialog.id, 'alwaysTranslateDialog');

      // Observe the removal of the dialog via MutationObserver since the
      // HTMLDialogElement 'close' event fires at an unpredictable time.
      dialogClosedResolver = new PromiseResolver();
      dialogClosedObserver = new MutationObserver(onMutation);
      dialogClosedObserver.observe(translatePage.shadowRoot, {childList: true});

      await microtasksFinished();
    });

    teardown(function() {
      dialogClosedObserver.disconnect();
    });

    test('add languages and confirm', async function() {
      dialog.dispatchEvent(
          new CustomEvent('languages-added', {detail: ['en', 'no']}));
      dialog.$.dialog.close();
      await dialogClosedResolver.promise;
      assertDeepEquals(
          ['en', 'no'],
          Object.keys(
              prefService.getPref<Record<string, unknown>>(alwaysTranslatePref)
                  .value));
    });
  });

  suite('NeverTranslateDialog', function() {
    let dialog: SettingsAddLanguagesDialogElement;
    let dialogClosedResolver: PromiseResolver<void>;
    let dialogClosedObserver: MutationObserver;

    // Resolves the PromiseResolver if the mutation includes removal of the
    // settings-add-languages-dialog.
    // TODO(michaelpg): Extract into a common method similar to
    // whenAttributeIs for use elsewhere.
    function onMutation(
        mutations: MutationRecord[], observer: MutationObserver) {
      if (mutations.some(function(mutation) {
            return mutation.type === 'childList' &&
                Array.from(mutation.removedNodes).includes(dialog);
          })) {
        // Sanity check: the dialog should no longer be in the DOM.
        assertEquals(
            null,
            translatePage.shadowRoot.querySelector(
                'settings-add-languages-dialog'));
        observer.disconnect();
        assertTrue(!!dialogClosedResolver);
        dialogClosedResolver.resolve();
      }
    }

    setup(async function() {
      const addLanguagesButton =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#addNeverTranslate');
      const whenDialogOpen = eventToPromise('cr-dialog-open', translatePage);
      assertTrue(!!addLanguagesButton);
      addLanguagesButton.click();

      // The page stamps the dialog, registers listeners, and populates the
      // iron-list asynchronously at microtask timing, so wait for a new
      // task.
      await whenDialogOpen;

      dialog = translatePage.shadowRoot.querySelector(
          'settings-add-languages-dialog')!;
      assertTrue(!!dialog);
      assertEquals(dialog.id, 'neverTranslateDialog');

      // Observe the removal of the dialog via MutationObserver since the
      // HTMLDialogElement 'close' event fires at an unpredictable time.
      dialogClosedResolver = new PromiseResolver();
      dialogClosedObserver = new MutationObserver(onMutation);
      dialogClosedObserver.observe(translatePage.shadowRoot, {childList: true});

      await microtasksFinished();
    });

    teardown(function() {
      dialogClosedObserver.disconnect();
    });

    test('add languages and confirm', async function() {
      dialog.dispatchEvent(
          new CustomEvent('languages-added', {detail: ['sw', 'no']}));
      dialog.$.dialog.close();
      await dialogClosedResolver.promise;
      assertDeepEquals(
          ['en-US', 'sw', 'no'], prefService.getPref(neverTranslatePref).value);
    });
  });

  suite('SettingsRefresh2026', function() {
    setup(async function() {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      translatePage = document.createElement('settings-translate-page');
      document.body.appendChild(translatePage);
      await microtasksFinished();
    });

    teardown(function() {
      document.documentElement.removeAttribute('settings-refresh-2026');
    });

    test(
        'toggle collapses target language and translate sections',
        async function() {
          const settingsToggle =
              translatePage.shadowRoot.querySelector<HTMLElement>(
                  '#offerTranslateOtherLanguages');
          const targetLanguageCollapse =
              translatePage.shadowRoot.querySelector<CrCollapseElement>(
                  '#targetLanguageCollapse');
          const translateSectionsCollapse =
              translatePage.shadowRoot.querySelector<CrCollapseElement>(
                  '#translateSectionsCollapse');
          assertTrue(!!settingsToggle);
          assertTrue(!!targetLanguageCollapse);
          assertTrue(!!translateSectionsCollapse);
          assertTrue(!!translateSectionsCollapse.querySelector(
              '#alwaysTranslateSection'));
          assertTrue(!!translateSectionsCollapse.querySelector(
              '#neverTranslateSection'));

          assertTrue(targetLanguageCollapse.opened);
          assertTrue(translateSectionsCollapse.opened);

          settingsToggle.click();
          await microtasksFinished();

          assertFalse(targetLanguageCollapse.opened);
          assertFalse(translateSectionsCollapse.opened);

          settingsToggle.click();
          await microtasksFinished();

          assertTrue(targetLanguageCollapse.opened);
          assertTrue(translateSectionsCollapse.opened);
        });

    test('hides empty list placeholder when list is empty', async function() {
      const noAlwaysTranslateLabel =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#noAlwaysTranslateLabel');
      const alwaysTranslateListFrame =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#alwaysTranslateListFrame');
      const noNeverTranslateLabel =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#noNeverTranslateLabel');
      const neverTranslateListFrame =
          translatePage.shadowRoot.querySelector<HTMLElement>(
              '#neverTranslateListFrame');
      assertTrue(!!noAlwaysTranslateLabel);
      assertTrue(!!alwaysTranslateListFrame);
      assertTrue(!!noNeverTranslateLabel);
      assertTrue(!!neverTranslateListFrame);

      // Initially alwaysTranslate is empty; label and list frame are hidden.
      assertFalse(isVisible(noAlwaysTranslateLabel));
      assertFalse(isVisible(alwaysTranslateListFrame));

      // Adding a language shows the list frame while keeping the empty label
      // hidden.
      languageHelper.setLanguageAlwaysTranslateState('nb', true);
      await microtasksFinished();
      assertFalse(isVisible(noAlwaysTranslateLabel));
      assertTrue(isVisible(alwaysTranslateListFrame));

      // Initially neverTranslate has en-US, so list frame is shown.
      assertFalse(isVisible(noNeverTranslateLabel));
      assertTrue(isVisible(neverTranslateListFrame));

      // Clearing neverTranslate hides the list frame and keeps the empty label
      // hidden.
      prefService.setPrefValue(neverTranslatePref, []);
      await microtasksFinished();
      assertFalse(isVisible(noNeverTranslateLabel));
      assertFalse(isVisible(neverTranslateListFrame));
    });
  });
});
