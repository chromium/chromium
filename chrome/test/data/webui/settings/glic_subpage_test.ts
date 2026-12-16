// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://settings/settings.js';

import {webUIListenerCallback} from 'chrome://resources/js/cr.js';
import {AiPageActions} from 'chrome://settings/lazy_load.js';
import type {CrCollapseElement, CrShortcutInputElement} from 'chrome://settings/lazy_load.js';
import {AiSettingsSection, GlicAssistantSelection, GlicBrowserProxyImpl, loadTimeData, MetricsBrowserProxyImpl, OpenWindowProxyImpl, PrefService, resetRouterForTesting, Router, routes, SettingsGlicPageFeaturePrefName as PrefName} from 'chrome://settings/settings.js';
import type {SettingsGeicAssistantSwitcherElement, SettingsGlicSubpageElement, SettingsToggleButtonElement} from 'chrome://settings/settings.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestOpenWindowProxy} from 'chrome://webui-test/test_open_window_proxy.js';
import {isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {TestGlicBrowserProxy} from './test_glic_browser_proxy.js';
import {TestMetricsBrowserProxy} from './test_metrics_browser_proxy.js';

// Note - if adding tests related to the shortcut control, use
// glic_page_focus_test.ts instead. That test suite is an interactive_ui_test
// which correctly deals with focus. The shortcut control relies internally on
// focus events to work so using this suite results in flaky tests.
suite('GlicSubpage', function() {
  let page: SettingsGlicSubpageElement;
  let prefService: PrefService;
  let glicBrowserProxy: TestGlicBrowserProxy;
  let openWindowProxy: TestOpenWindowProxy;
  let metricsBrowserProxy: TestMetricsBrowserProxy;

  async function createGlicPage(
      initialShortcut: string, webActuationVisible: boolean = false,
      showDevicePolicyToggle: boolean = false) {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    metricsBrowserProxy = new TestMetricsBrowserProxy();
    MetricsBrowserProxyImpl.setInstance(metricsBrowserProxy);

    glicBrowserProxy = new TestGlicBrowserProxy();
    glicBrowserProxy.setWebActuationToggleVisibilityResponse(
        webActuationVisible);
    glicBrowserProxy.setGlicShortcutResponse(initialShortcut);
    glicBrowserProxy.setShowGeicDevicePolicyToggle(showDevicePolicyToggle);
    GlicBrowserProxyImpl.setInstance(glicBrowserProxy);

    openWindowProxy = new TestOpenWindowProxy();
    OpenWindowProxyImpl.setInstance(openWindowProxy);

    page = document.createElement('settings-glic-subpage');
    document.body.appendChild(page);

    // Wait for the component to initialize and render completely:
    // 1. First flush: renders the initial DOM template.
    // 2. setTimeout: allows async browser proxy promises to resolve.
    // 3. Second flush: renders any UI updates triggered by those promises.
    await microtasksFinished();
    await new Promise(resolve => setTimeout(resolve, 0));
    await microtasksFinished();
    disableAnimationForCrCollapseElements();
  }

  function disableAnimationForCrCollapseElements() {
    const collapseElements = page.shadowRoot.querySelectorAll('cr-collapse');

    for (const collapseElement of collapseElements) {
      collapseElement.noAnimation = true;
    }

    const webActuationSection =
        page.shadowRoot.querySelector('settings-glic-web-actuation-section');
    assertTrue(!!webActuationSection);
    for (const collapseElement of
             webActuationSection.shadowRoot.querySelectorAll('cr-collapse')) {
      collapseElement.noAnimation = true;
    }
  }

  function $<T extends HTMLElement = HTMLElement>(id: string): T|null {
    return page.shadowRoot.querySelector<T>(`#${id}`) ??
        page.shadowRoot.querySelector('settings-glic-web-actuation-section')!
            .shadowRoot.querySelector<T>(`#${id}`);
  }

  async function assertFeatureInteractionMetrics(action: AiPageActions) {
    assertEquals(action, await metricsBrowserProxy.whenCalled('recordAction'));
  }

  async function clickToggle() {
    const launcherToggle = $<SettingsToggleButtonElement>('launcherToggle');
    assertTrue(!!launcherToggle);
    launcherToggle.$.control.click();
    await microtasksFinished();
  }

  async function clickToggleRow() {
    const launcherToggle = $<SettingsToggleButtonElement>('launcherToggle');
    assertTrue(!!launcherToggle);
    launcherToggle.click();
    await microtasksFinished();
  }

  function setDisallowedByAdminAndSimulateUpdate(disallowed: boolean) {
    glicBrowserProxy.setDisallowedByAdmin(disallowed);
    // Simulate the update we would get if the browser detected a change.
    webUIListenerCallback('glic-disallowed-by-admin-changed', disallowed);
    return microtasksFinished();
  }

  async function verifyUserAction(userAction: string) {
    const userActions = await metricsBrowserProxy.getArgs('recordAction');
    assertEquals(1, userActions.length);
    assertTrue(userActions.includes(userAction));
    metricsBrowserProxy.reset();
  }

  suiteSetup(function() {
    loadTimeData.overrideValues({
      showAiPage: true,
      aiSettingsSection: AiSettingsSection.GEMINI,
      glicDisallowedByAdmin: false,
      glicSelectionFeatureEnabled: true,
      glicHotkeyLocalScopeEnabled: false,
      headlessCaptionsEnabled: false,
      showGlicShakeTrigger: false,
    });
    resetRouterForTesting();
    prefService = PrefService.getInstance();
    return prefService.whenInitialized();
  });

  setup(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
    return createGlicPage(/*initialShortcut=*/ '⌃A');
  });

  teardown(function() {
    loadTimeData.overrideValues({settingsRefresh2026: ''});
    document.documentElement.toggleAttribute('settings-refresh-2026', false);
  });

  suite('Default', () => {
    test('LauncherToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, true);
      await microtasksFinished();
      assertTrue($<SettingsToggleButtonElement>('launcherToggle')!.checked);
    });

    test('LauncherToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, false);
      await microtasksFinished();
      assertFalse($<SettingsToggleButtonElement>('launcherToggle')!.checked);
    });

    for (const clickType of [clickToggle, clickToggleRow]) {
      const clickTypeName = clickType.name.replace('click', '');
      test('Launcher' + clickTypeName + 'Change', async () => {
        prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, false);
        await microtasksFinished();

        const launcherToggle =
            $<SettingsToggleButtonElement>('launcherToggle')!;

        await clickType();
        assertTrue(
            prefService.getPref<boolean>(PrefName.LAUNCHER_ENABLED).value);
        assertTrue(launcherToggle.checked);
        assertEquals(
            1, glicBrowserProxy.getCallCount('setGlicOsLauncherEnabled'));
        glicBrowserProxy.reset();

        await clickType();
        assertFalse(
            prefService.getPref<boolean>(PrefName.LAUNCHER_ENABLED).value);
        assertFalse(launcherToggle.checked);
        assertEquals(
            1, glicBrowserProxy.getCallCount('setGlicOsLauncherEnabled'));
        glicBrowserProxy.reset();
      });

      // Test that the keyboard shortcut is collapsed/invisible when the
      // launcher is disabled and shown when the launcher is enabled.
      test('KeyboardShortcutVisibility' + clickTypeName, async () => {
        const mainShortcutSettingId = 'mainShortcutSetting';
        const selectionShortcutSettingId = 'selectionShortcutSetting';

        // The pref starts off disabled, the keyboard shortcut row should be
        // hidden.
        prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, false);
        await microtasksFinished();
        assertFalse(isVisible($(mainShortcutSettingId)));
        assertFalse(isVisible($(selectionShortcutSettingId)));

        // Enable using the launcher toggle, the row should show.
        await clickType();
        assertTrue(
            prefService.getPref<boolean>(PrefName.LAUNCHER_ENABLED).value);
        await microtasksFinished();
        assertTrue(isVisible($(mainShortcutSettingId)));
        assertTrue(isVisible($(selectionShortcutSettingId)));

        // Disable using the launcher toggle, the row should hide.
        await clickType();
        assertFalse(
            prefService.getPref<boolean>(PrefName.LAUNCHER_ENABLED).value);
        await microtasksFinished();
        assertFalse(isVisible($(mainShortcutSettingId)));
        assertFalse(isVisible($(selectionShortcutSettingId)));

        // Enable via pref, the row should show.
        prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, true);
        await microtasksFinished();
        assertTrue(isVisible($(mainShortcutSettingId)));
        assertTrue(isVisible($(selectionShortcutSettingId)));
      });
    }

    // Each shortcut row hides its visible label from screen readers, so the
    // input's aria-label must name the shortcut of that same row.
    test('ShortcutInputAriaLabels', () => {
      const expectedLabels: Array<[string, string]> = [
        ['mainShortcutSetting', 'glicKeyboardShortcut'],
        ['selectionShortcutSetting', 'glicSelectionShortcut'],
        ['focusToggleShortcutSetting', 'glicNavigationShortcut'],
      ];
      for (const [rowId, stringId] of expectedLabels) {
        const input = $<CrShortcutInputElement>(`${rowId} .shortcut-input`);
        assertTrue(!!input, rowId);
        assertEquals(loadTimeData.getString(stringId), input.inputAriaLabel);
      }
    });

    test('GeolocationToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, true);
      await microtasksFinished();

      assertTrue($<SettingsToggleButtonElement>('geolocationToggle')!.checked);
    });

    test('GeolocationToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, false);
      await microtasksFinished();

      assertFalse($<SettingsToggleButtonElement>('geolocationToggle')!.checked);
    });

    test('GeolocationToggleChange', async () => {
      prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, false);
      await microtasksFinished();

      const geolocationToggle =
          $<SettingsToggleButtonElement>('geolocationToggle')!;
      assertTrue(!!geolocationToggle);

      geolocationToggle.click();
      assertTrue(
          prefService.getPref<boolean>(PrefName.GEOLOCATION_ENABLED).value);
      assertTrue(geolocationToggle.checked);

      geolocationToggle.click();
      assertFalse(
          prefService.getPref<boolean>(PrefName.GEOLOCATION_ENABLED).value);
      assertFalse(geolocationToggle.checked);
    });

    test('MicrophoneToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.MICROPHONE_ENABLED, true);
      await microtasksFinished();

      assertTrue($<SettingsToggleButtonElement>('microphoneToggle')!.checked);
    });

    test('MicrophoneToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.MICROPHONE_ENABLED, false);
      await microtasksFinished();

      assertFalse($<SettingsToggleButtonElement>('microphoneToggle')!.checked);
    });

    test('MicrophoneToggleChange', async () => {
      prefService.setPrefValue(PrefName.MICROPHONE_ENABLED, false);
      await microtasksFinished();

      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertTrue(!!microphoneToggle);

      microphoneToggle.click();
      assertTrue(
          prefService.getPref<boolean>(PrefName.MICROPHONE_ENABLED).value);
      assertTrue(microphoneToggle.checked);

      microphoneToggle.click();
      assertFalse(
          prefService.getPref<boolean>(PrefName.MICROPHONE_ENABLED).value);
      assertFalse(microphoneToggle.checked);
    });

    test('TabContextToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, true);
      await microtasksFinished();

      assertTrue($<SettingsToggleButtonElement>('tabAccessToggle')!.checked);
    });

    test('TabContextToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, false);
      await microtasksFinished();

      assertFalse($<SettingsToggleButtonElement>('tabAccessToggle')!.checked);
    });

    test('TabContextToggleChange', async () => {
      prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, false);
      await microtasksFinished();

      const tabAccessToggle = $<SettingsToggleButtonElement>('tabAccessToggle');
      assertTrue(!!tabAccessToggle);

      tabAccessToggle.$.control.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertTrue(tabAccessToggle.checked);

      tabAccessToggle.$.control.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertFalse(tabAccessToggle.checked);
    });

    test('TabContextExpand', async () => {
      const tabAccessExpandRow = $('tabAccessExpandRow')!;
      const tabAccessExpandButton = $('tabAccessExpandButton')!;
      const tabAccessToggle =
          $<SettingsToggleButtonElement>('tabAccessToggle')!;
      const infoCard = $<CrCollapseElement>('tabAccessInfoCollapse')!;

      assertFalse(infoCard.opened);

      // Clicking the expand row opens the info card without changing the pref.
      tabAccessExpandRow.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);

      // Clicking the expand button collapses the info card.
      tabAccessExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);

      // Clicking anywhere on the toggle button host (right of the divider)
      // toggles the setting to on and opens the info card.
      tabAccessToggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertTrue(infoCard.opened);

      // Toggling the setting off closes the info card.
      tabAccessToggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertFalse(infoCard.opened);

      // Toggling the setting to on while the info card is open leaves it open.
      tabAccessExpandButton.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      tabAccessToggle.$.control.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertTrue(infoCard.opened);

      // Toggling the setting to off while the info card is closed leaves it
      // closed.
      tabAccessExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      tabAccessToggle.$.control.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.TAB_CONTEXT_ENABLED).value);
      assertFalse(infoCard.opened);
    });

    // Ensure the page reacts appropriately to the enterprise policy pref being
    // flipped off and back on.
    test('CanActOnWebFalse', async () => {
      prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, true);
      prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, true);
      prefService.setPrefValue(PrefName.MICROPHONE_ENABLED, true);
      prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, true);
      prefService.setPrefValue(PrefName.TABSTRIP_BUTTON_ENABLED, true);
      await microtasksFinished();

      const shortcutInputSelector = 'mainShortcutSetting .shortcut-input';
      const selectionShortcutInputSelector =
          'selectionShortcutSetting .shortcut-input';

      // Page starts off with policy enabled. The shortcut editor, info card
      // expand, and activity button are all present.
      assertTrue(isVisible($(shortcutInputSelector)));
      assertTrue(isVisible($(selectionShortcutInputSelector)));
      assertTrue(!!$('activityButton'));
      assertTrue(!!$('tabAccessExpandButton'));
      assertTrue(!!$('tabAccessInfoCollapse'));

      // Toggles should all have values from the real pref and be enabled.
      let toggles = page.shadowRoot.querySelectorAll(
          'settings-toggle-button[checked]:not([disabled])');
      assertEquals(7, toggles.length);

      await setDisallowedByAdminAndSimulateUpdate(true);

      // Now that the policy is disabled, the shortcut edit, info card expand,
      // and activity button should be removed. Toggles should all show "off"
      // and be disabled.
      assertFalse(!!$(shortcutInputSelector));
      assertFalse(!!$(selectionShortcutInputSelector));
      assertFalse(!!$('activityButton'));
      assertFalse(!!$('tabAccessExpandButton'));
      assertFalse(!!$('tabAccessInfoCollapse'));

      toggles = page.shadowRoot.querySelectorAll(
          'settings-toggle-button:not([checked])[disabled]');
      assertEquals(6, toggles.length);
      const disabledWebActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggleDisabled');
      assertTrue(!!disabledWebActuationToggle);
      assertFalse(disabledWebActuationToggle.checked);
      assertTrue(disabledWebActuationToggle.disabled);

      // Re-enable the policy, the page should go back to the initial state.
      await setDisallowedByAdminAndSimulateUpdate(false);

      assertTrue(isVisible($(shortcutInputSelector)));
      assertTrue(isVisible($(selectionShortcutInputSelector)));
      assertTrue(!!$('activityButton'));
      assertTrue(!!$('tabAccessExpandButton'));
      assertTrue(!!$('tabAccessInfoCollapse'));
      assertFalse(!!$('webActuationToggleDisabled'));

      toggles = page.shadowRoot.querySelectorAll(
          'settings-toggle-button[checked]:not([disabled])');
      assertEquals(7, toggles.length);
    });

    test('ManageActivityRow', async () => {
      prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, false);

      const activityButton = $<HTMLElement>('activityButton');
      assertTrue(!!activityButton);

      activityButton.click();
      const url = await openWindowProxy.whenCalled('openUrl');
      assertEquals(page.i18n('glicActivityButtonUrl'), url);
    });

    // Ensure that the info collapse is initialized correctly when the tab
    // context pref is enabled when the page is created.
    test('InfoCollapseInitializiedOpen', async () => {
      // Clear and re-create a new page rather than using the one initialized in
      // setup().
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      await prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, true);
      page = document.createElement('settings-glic-subpage');
      document.body.appendChild(page);

      await microtasksFinished();

      const infoCard = $<CrCollapseElement>('tabAccessInfoCollapse');
      assertTrue(!!infoCard);
      assertTrue(infoCard.opened);
    });

    test('InfoCollapseInitializiedClosed', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      await prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, false);
      page = document.createElement('settings-glic-subpage');
      document.body.appendChild(page);

      await microtasksFinished();

      const infoCard = $<CrCollapseElement>('tabAccessInfoCollapse');
      assertTrue(!!infoCard);
      assertFalse(infoCard.opened);
    });

    test('DefaultTabContextSettingFeatureDisabled', () => {
      const defaultTabAccessToggle =
          $<SettingsToggleButtonElement>('defaultTabAccessToggle')!;
      assertFalse(isVisible(defaultTabAccessToggle));
    });

    test('tabstripButtonToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.TABSTRIP_BUTTON_ENABLED, true);
      await microtasksFinished();

      assertTrue(
          $<SettingsToggleButtonElement>('tabstripButtonToggle')!.checked);
    });

    test('tabstripButtonToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.TABSTRIP_BUTTON_ENABLED, false);
      await microtasksFinished();

      assertFalse(
          $<SettingsToggleButtonElement>('tabstripButtonToggle')!.checked);
    });

    test('tabstripButtonToggleChanged', async () => {
      prefService.setPrefValue(PrefName.TABSTRIP_BUTTON_ENABLED, false);
      await microtasksFinished();

      const tabstripButtonToggle =
          $<SettingsToggleButtonElement>('tabstripButtonToggle');
      assertTrue(!!tabstripButtonToggle);

      tabstripButtonToggle.click();
      assertTrue(
          prefService.getPref<boolean>(PrefName.TABSTRIP_BUTTON_ENABLED).value);
      assertTrue(tabstripButtonToggle.checked);

      tabstripButtonToggle.click();
      assertFalse(
          prefService.getPref<boolean>(PrefName.TABSTRIP_BUTTON_ENABLED).value);
      assertFalse(tabstripButtonToggle.checked);
    });

    suite('Metrics', () => {
      test('GeolocationToggle', async () => {
        prefService.setPrefValue(PrefName.GEOLOCATION_ENABLED, false);
        await microtasksFinished();

        const geolocationToggle =
            $<SettingsToggleButtonElement>('geolocationToggle')!;
        assertTrue(!!geolocationToggle);

        geolocationToggle.click();
        await microtasksFinished();
        await verifyUserAction('Glic.Settings.Geolocation.Enabled');

        geolocationToggle.click();
        await microtasksFinished();
        await verifyUserAction('Glic.Settings.Geolocation.Disabled');
      });

      test('TabContextToggle', async () => {
        prefService.setPrefValue(PrefName.TAB_CONTEXT_ENABLED, false);
        await microtasksFinished();

        const tabAccessToggle =
            $<SettingsToggleButtonElement>('tabAccessToggle')!;
        assertTrue(!!tabAccessToggle);

        tabAccessToggle.$.control.click();
        await microtasksFinished();
        await verifyUserAction('Glic.Settings.TabContext.Enabled');


        tabAccessToggle.$.control.click();
        await microtasksFinished();
        await verifyUserAction('Glic.Settings.TabContext.Disabled');
      });
    });

    test('ActorLoginPermissionsButtonVisibleAndNavigates', async () => {
      loadTimeData.overrideValues({
        actorLoginFederatedLoginSupportEnabled: true,
      });
      resetRouterForTesting();
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      page = document.createElement('settings-glic-subpage');
      document.body.appendChild(page);
      await microtasksFinished();

      const button = page.shadowRoot.querySelector<HTMLElement>(
          '#actorLoginPermissionsButton');
      assertTrue(!!button);
      assertTrue(isVisible(button));

      button.click();
      assertEquals(routes.GEMINI_LOGIN, Router.getInstance().getCurrentRoute());
    });

    test('ActorLoginPermissionsButtonHidden', async () => {
      loadTimeData.overrideValues({
        actorLoginFederatedLoginSupportEnabled: false,
      });
      resetRouterForTesting();
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      page = document.createElement('settings-glic-subpage');
      document.body.appendChild(page);
      await microtasksFinished();

      const button = page.shadowRoot.querySelector<HTMLElement>(
          '#actorLoginPermissionsButton');
      assertFalse(isVisible(button));
    });

    test('MediaUnderstandingToggleHidden', () => {
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertFalse(isVisible(toggle));
    });
  });

  suite('LearnMoreEnabled', () => {
    test('keyboardShortcutLearnMoreShown', async () => {
      prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, true);
      await setDisallowedByAdminAndSimulateUpdate(false);
      assertTrue($<SettingsToggleButtonElement>('launcherToggle')!.checked);

      const learnMoreElement = $<HTMLAnchorElement>('shortcutsLearnMoreLabel');
      assertTrue(!!learnMoreElement);
      assertEquals('https://google.com/?hl=en-US', learnMoreElement.href);

      learnMoreElement.click();
      await assertFeatureInteractionMetrics(
          AiPageActions.GLIC_SHORTCUTS_LEARN_MORE_CLICKED);
    });
  });

  suite('LauncherToggleLearnMoreEnabled', () => {
    test('LauncherToggleLearnMoreShown', async () => {
      const learnMoreElement =
          page.shadowRoot.querySelector<HTMLElement>('#launcherToggle')!
              .shadowRoot!.querySelector<HTMLAnchorElement>('#learn-more');
      assertTrue(!!learnMoreElement);
      assertEquals('https://google.com/?hl=en-US', learnMoreElement.href);

      learnMoreElement.click();
      await assertFeatureInteractionMetrics(
          AiPageActions.GLIC_SHORTCUTS_LAUNCHER_TOGGLE_LEARN_MORE_CLICKED);
    });
  });

  suite('LocationToggleLearnMoreEnabled', () => {
    test('locationToggleLearnMoreShown', async () => {
      const learnMoreElement =
          page.shadowRoot.querySelector<HTMLElement>('#geolocationToggle')!
              .shadowRoot!.querySelector<HTMLAnchorElement>('#learn-more');
      assertTrue(!!learnMoreElement);
      assertEquals('https://google.com/?hl=en-US', learnMoreElement.href);

      learnMoreElement.click();
      await assertFeatureInteractionMetrics(
          AiPageActions.GLIC_SHORTCUTS_LOCATION_TOGGLE_LEARN_MORE_CLICKED);
    });
  });

  suite('ClosedCaptionsToggleHidden', () => {
    test('IsNotVisible', () => {
      const closedCaptionsToggle =
          $<SettingsToggleButtonElement>('closedCaptionsToggle')!;
      assertFalse(isVisible(closedCaptionsToggle));
    });
  });

  suite('ClosedCaptionsToggleVisible', () => {
    test('IsVisible', () => {
      const closedCaptionsToggle =
          $<SettingsToggleButtonElement>('closedCaptionsToggle')!;
      assertTrue(isVisible(closedCaptionsToggle));
    });

    test('Enabled', async () => {
      prefService.setPrefValue(PrefName.CLOSED_CAPTIONS_ENABLED, true);
      await microtasksFinished();

      assertTrue(
          $<SettingsToggleButtonElement>('closedCaptionsToggle')!.checked);
    });

    test('Disabled', async () => {
      prefService.setPrefValue(PrefName.CLOSED_CAPTIONS_ENABLED, false);
      await microtasksFinished();

      assertFalse(
          $<SettingsToggleButtonElement>('closedCaptionsToggle')!.checked);
    });

    test('Changed', async () => {
      prefService.setPrefValue(PrefName.CLOSED_CAPTIONS_ENABLED, false);
      await microtasksFinished();

      const closedCaptionsToggle =
          $<SettingsToggleButtonElement>('closedCaptionsToggle')!;
      assertTrue(!!closedCaptionsToggle);

      closedCaptionsToggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.CLOSED_CAPTIONS_ENABLED).value);
      assertTrue(closedCaptionsToggle.checked);
      await verifyUserAction('Glic.Settings.ClosedCaptions.Enabled');

      closedCaptionsToggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.CLOSED_CAPTIONS_ENABLED).value);
      assertFalse(closedCaptionsToggle.checked);
      await verifyUserAction('Glic.Settings.ClosedCaptions.Disabled');
    });
  });

  suite('KeepSidepanelOpenOnNewTabsToggleEnabled', () => {
    test('KeepSidepanelOpenOnNewTabsFeatureEnabled', () => {
      const keepSidepanelOpenOnNewTabsToggle =
          $<SettingsToggleButtonElement>('keepSidepanelOpenOnNewTabsToggle')!;
      assertTrue(isVisible(keepSidepanelOpenOnNewTabsToggle));
    });

    test('KeepSidepanelOpenOnNewTabsToggleEnabled', async () => {
      prefService.setPrefValue(
          PrefName.KEEP_SIDEPANEL_OPEN_ON_NEW_TABS_ENABLED, true);
      await microtasksFinished();

      assertTrue(
          $<SettingsToggleButtonElement>(
              'keepSidepanelOpenOnNewTabsToggle')!.checked);
    });

    test('KeepSidepanelOpenOnNewTabsToggleDisabled', async () => {
      prefService.setPrefValue(
          PrefName.KEEP_SIDEPANEL_OPEN_ON_NEW_TABS_ENABLED, false);
      await microtasksFinished();

      assertFalse(
          $<SettingsToggleButtonElement>(
              'keepSidepanelOpenOnNewTabsToggle')!.checked);
    });

    test('KeepSidepanelOpenOnNewTabsToggleChanged', async () => {
      prefService.setPrefValue(
          PrefName.KEEP_SIDEPANEL_OPEN_ON_NEW_TABS_ENABLED, false);
      await microtasksFinished();

      const keepSidepanelOpenOnNewTabsToggle =
          $<SettingsToggleButtonElement>('keepSidepanelOpenOnNewTabsToggle')!;
      assertTrue(!!keepSidepanelOpenOnNewTabsToggle);

      keepSidepanelOpenOnNewTabsToggle.click();
      await microtasksFinished();
      assertTrue(prefService
                     .getPref<boolean>(
                         PrefName.KEEP_SIDEPANEL_OPEN_ON_NEW_TABS_ENABLED)
                     .value);
      assertTrue(keepSidepanelOpenOnNewTabsToggle.checked);
      await verifyUserAction(
          'Glic.Settings.KeepSidepanelOpenOnNewTabs.Enabled');

      keepSidepanelOpenOnNewTabsToggle.click();
      await microtasksFinished();
      assertFalse(prefService
                      .getPref<boolean>(
                          PrefName.KEEP_SIDEPANEL_OPEN_ON_NEW_TABS_ENABLED)
                      .value);
      assertFalse(keepSidepanelOpenOnNewTabsToggle.checked);
      await verifyUserAction(
          'Glic.Settings.KeepSidepanelOpenOnNewTabs.Disabled');
    });
  });

  suite('ShakeTriggerToggleEnabled', () => {
    setup(async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        showGlicShakeTrigger: true,
      });
      await createGlicPage('⌃A', true);
    });

    test('ShakeTriggerFeatureEnabled', () => {
      const shakeTriggerToggle =
          $<SettingsToggleButtonElement>('shakeTriggerToggle')!;
      assertTrue(isVisible(shakeTriggerToggle));
      assertEquals(
          1, page.shadowRoot.querySelectorAll('#shakeTriggerToggle').length);
    });

    test('ShakeTriggerToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.SHAKE_TRIGGER_ENABLED, true);
      await microtasksFinished();

      assertTrue($<SettingsToggleButtonElement>('shakeTriggerToggle')!.checked);
    });

    test('ShakeTriggerToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.SHAKE_TRIGGER_ENABLED, false);
      await microtasksFinished();

      assertFalse(
          $<SettingsToggleButtonElement>('shakeTriggerToggle')!.checked);
    });

    test('ShakeTriggerToggleChanged', async () => {
      prefService.setPrefValue(PrefName.SHAKE_TRIGGER_ENABLED, false);
      await microtasksFinished();

      const shakeTriggerToggle =
          $<SettingsToggleButtonElement>('shakeTriggerToggle')!;
      assertTrue(!!shakeTriggerToggle);

      shakeTriggerToggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.SHAKE_TRIGGER_ENABLED).value);
      assertTrue(shakeTriggerToggle.checked);
      await verifyUserAction('Glic.Settings.ShakeTrigger.Enabled');

      shakeTriggerToggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.SHAKE_TRIGGER_ENABLED).value);
      assertFalse(shakeTriggerToggle.checked);
      await verifyUserAction('Glic.Settings.ShakeTrigger.Disabled');
    });
  });

  suite('ShakeTriggerToggleHidden', () => {
    test('assert toggle is hidden', () => {
      const shakeTriggerToggle =
          $<SettingsToggleButtonElement>('shakeTriggerToggle')!;
      assertFalse(isVisible(shakeTriggerToggle));
    });
  });

  suite('DefaultTabContextSettingFeatureEnabled', () => {
    test('DefaultTabContextSettingFeatureEnabled', () => {
      const defaultTabAccessToggle =
          $<SettingsToggleButtonElement>('defaultTabAccessToggle')!;
      assertTrue(isVisible(defaultTabAccessToggle));
    });

    test('TabContextSettingHidden', () => {
      const tabAccessToggle =
          $<SettingsToggleButtonElement>('tabAccessToggle')!;
      assertFalse(isVisible(tabAccessToggle));
    });

    test('ToggleEnabled', async () => {
      prefService.setPrefValue(PrefName.DEFAULT_TAB_CONTEXT_ENABLED, true);
      await microtasksFinished();

      assertTrue(
          $<SettingsToggleButtonElement>('defaultTabAccessToggle')!.checked);
    });

    test('ToggleDisabled', async () => {
      prefService.setPrefValue(PrefName.DEFAULT_TAB_CONTEXT_ENABLED, false);
      await microtasksFinished();

      assertFalse(
          $<SettingsToggleButtonElement>('defaultTabAccessToggle')!.checked);
    });

    test('DefaultTabContextExpand', async () => {
      const defaultTabAccessExpandRow = $('defaultTabAccessExpandRow')!;
      const defaultTabAccessExpandButton = $('defaultTabAccessExpandButton')!;
      const defaultTabAccessToggle =
          $<SettingsToggleButtonElement>('defaultTabAccessToggle')!;
      const infoCard = $<CrCollapseElement>('defaultTabAccessInfoCollapse')!;
      prefService.setPrefValue(PrefName.DEFAULT_TAB_CONTEXT_ENABLED, false);
      await microtasksFinished();

      assertFalse(infoCard.opened);

      // Clicking the expand row opens the info card without changing the pref.
      defaultTabAccessExpandRow.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      // Clicking the expand button collapses the info card.
      defaultTabAccessExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);

      // Clicking anywhere on the toggle button host (right of the divider)
      // toggles the setting to on and opens the info card.
      defaultTabAccessToggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertTrue(infoCard.opened);

      // Toggling the setting off closes the info card.
      defaultTabAccessToggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertFalse(infoCard.opened);

      // Toggling the setting to on while the info card is open leaves it open.
      defaultTabAccessExpandButton.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      defaultTabAccessToggle.$.control.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertTrue(infoCard.opened);

      // Toggling the setting to off while the info card is closed leaves it
      // closed.
      defaultTabAccessExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      defaultTabAccessToggle.$.control.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.DEFAULT_TAB_CONTEXT_ENABLED)
              .value);
      assertFalse(infoCard.opened);
    });

    test('DefaultTabContextSublabelLinkClick', async () => {
      const expandRow = $('defaultTabAccessExpandRow')!;
      const infoCard = $<CrCollapseElement>('defaultTabAccessInfoCollapse')!;
      prefService.setPrefValue(PrefName.DEFAULT_TAB_CONTEXT_ENABLED, false);
      await microtasksFinished();
      assertFalse(infoCard.opened);

      const link = expandRow.querySelector('a');
      assertTrue(!!link);
      link.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      await verifyUserAction(
          AiPageActions
              .GLIC_SHORTCUTS_DEFAULT_TAB_ACCESS_TOGGLE_LEARN_MORE_CLICKED);
      assertEquals(
          page.i18n('glicDefaultTabAccessToggleLearnMoreUrl'),
          await openWindowProxy.whenCalled('openUrl'));
    });
  });

  suite('WebActuationSettingFeatureEnabled', () => {
    setup(async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);
    });

    test('WebActuationSettingFeatureEnabled', () => {
      const webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(isVisible(webActuationToggle));
    });

    test('WebActuationSublabelAriaAttributes', () => {
      const webActuationExpandRow = $('webActuationExpandRow')!;
      const sublabelLink = webActuationExpandRow.querySelector('a');
      assertTrue(!!sublabelLink);
      assertTrue(sublabelLink.hasAttribute('aria-label'));
      assertTrue(sublabelLink.hasAttribute('aria-description'));
    });

    test('ToggleEnabled', async () => {
      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      await microtasksFinished();
      assertTrue($<SettingsToggleButtonElement>('webActuationToggle')!.checked);
    });

    test('ToggleDisabled', async () => {
      webUIListenerCallback('glic-web-actuation-enabled-changed', false);
      await microtasksFinished();
      assertFalse(
          $<SettingsToggleButtonElement>('webActuationToggle')!.checked);
    });

    test('WebActuationExpand', async () => {
      const webActuationExpandButton = $('webActuationExpandButton')!;
      const webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      const infoCard = $<CrCollapseElement>('webActuationInfoCollapse')!;
      webUIListenerCallback('glic-web-actuation-enabled-changed', false);
      await microtasksFinished();

      assertFalse(infoCard.opened);

      // Clicking the expand button opens the info card without changing the
      // pref.
      webActuationExpandButton.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      assertFalse(webActuationToggle.checked);

      // Clicking the expand button again collapses the info card.
      webActuationExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      assertFalse(webActuationToggle.checked);

      // Clicking anywhere on the toggle button host (right of the divider)
      // toggles the setting to on and expands the info card.
      webActuationToggle.click();
      await microtasksFinished();
      assertTrue(webActuationToggle.checked);
      assertTrue(infoCard.opened);
      assertEquals(1, glicBrowserProxy.getCallCount('setWebActuationEnabled'));
      assertTrue(glicBrowserProxy.getArgs('setWebActuationEnabled')[0]);
      await verifyUserAction('Glic.Settings.WebActuation.Enabled');
      glicBrowserProxy.reset();

      // Toggling the setting off collapses the info card.
      webActuationToggle.click();
      await microtasksFinished();
      assertFalse(webActuationToggle.checked);
      assertFalse(infoCard.opened);
      assertEquals(1, glicBrowserProxy.getCallCount('setWebActuationEnabled'));
      assertFalse(glicBrowserProxy.getArgs('setWebActuationEnabled')[0]);
      await verifyUserAction('Glic.Settings.WebActuation.Disabled');
      glicBrowserProxy.reset();

      // Toggling the setting to on while the info card is open leaves it open.
      webActuationExpandButton.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      webActuationToggle.$.control.click();
      await microtasksFinished();
      assertTrue(webActuationToggle.checked);
      assertTrue(infoCard.opened);

      // Toggling the setting to off while the info card is closed leaves it
      // closed.
      webActuationExpandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      webActuationToggle.$.control.click();
      await microtasksFinished();
      assertFalse(webActuationToggle.checked);
      assertFalse(infoCard.opened);
    });
  });
  suite('ExperimentalTriggeringToggle', () => {
    test('ToggleVisibleWhenEnabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        showGlicExperimentalTriggering: true,
      });
      await createGlicPage('⌃A', true);
      const toggle =
          $<SettingsToggleButtonElement>('glicExperimentalTriggeringToggle');
      assertTrue(!!toggle);
      assertTrue(isVisible(toggle));
    });

    test('ExpandAndSublabelLinkClick', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        showGlicExperimentalTriggering: true,
      });
      await createGlicPage('⌃A', true);
      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      prefService.setPrefValue(
          'synthetic.settings.glic.experimental_triggering_enabled', false);
      await microtasksFinished();

      const expandRow = $('experimentalTriggeringExpandRow')!;
      const expandButton = $('experimentalTriggeringExpandButton')!;
      const toggle = $<SettingsToggleButtonElement>(
          'glicExperimentalTriggeringToggle')!;
      const infoCard =
          $<CrCollapseElement>('experimentalTriggeringInfoCollapse')!;
      assertFalse(infoCard.opened);

      const link = expandRow.querySelector('a');
      assertTrue(!!link);
      link.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);
      await verifyUserAction(
          AiPageActions.GLIC_SHORTCUTS_WEB_ACTUATION_TOGGLE_LEARN_MORE_CLICKED);
      assertEquals(
          loadTimeData.getString('glicExperimentalTriggeringLearnMoreUrl'),
          await openWindowProxy.whenCalled('openUrl'));

      expandRow.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);
      expandButton.click();
      await microtasksFinished();
      assertFalse(infoCard.opened);

      toggle.click();
      await microtasksFinished();
      assertTrue(toggle.checked);
      assertTrue(infoCard.opened);
    });

    test('ToggleHiddenWhenDisabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        showGlicExperimentalTriggering: false,
      });
      await createGlicPage('⌃A', true);
      const toggle =
          $<SettingsToggleButtonElement>('glicExperimentalTriggeringToggle');
      assertFalse(isVisible(toggle));
    });

    test('ToggleDisabledWhenWebActuationDisabled', async () => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({
        showGlicExperimentalTriggering: true,
      });
      await createGlicPage('⌃A', true);
      const toggle =
          $<SettingsToggleButtonElement>('glicExperimentalTriggeringToggle');
      assertTrue(!!toggle);

      assertTrue(toggle.disabled);

      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      await microtasksFinished();
      assertFalse(toggle.disabled);

      webUIListenerCallback('glic-web-actuation-enabled-changed', false);
      await microtasksFinished();
      assertTrue(toggle.disabled);
    });
  });

  suite('MicrophoneToggleVisible', () => {
    test('assert toggle is visible', () => {
      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertTrue(isVisible(microphoneToggle));
    });

    test('metrics', async () => {
      prefService.setPrefValue(PrefName.MICROPHONE_ENABLED, false);
      await microtasksFinished();

      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertTrue(!!microphoneToggle);

      microphoneToggle.click();
      await microtasksFinished();
      await verifyUserAction('Glic.Settings.Microphone.Enabled');

      microphoneToggle.click();
      await microtasksFinished();
      await verifyUserAction('Glic.Settings.Microphone.Disabled');
    });
  });

  suite('MicrophoneToggleHidden', () => {
    test('assert toggle is hidden', () => {
      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertFalse(isVisible(microphoneToggle));
    });
  });

  suite('WebActuationToggleVisible', () => {
    setup(async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);
    });

    test('assert toggle is visible', () => {
      const webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(isVisible(webActuationToggle));
    });
  });

  suite('WebActuationToggleHidden', () => {
    test('assert toggle is hidden', () => {
      const webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertFalse(isVisible(webActuationToggle));
    });
  });

  suite('WebActuationToggleVisibleLocked', () => {
    setup(async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);
    });

    test('assert toggle is enterprise enforced', () => {
      const webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle');
      assertTrue(!!webActuationToggle);
      assertTrue(isVisible(webActuationToggle), 'Toggle should be visible');
      assertTrue(
          webActuationToggle.disabled, 'Toggle should be disabled by policy');
      assertTrue(
          webActuationToggle.pref!.enforcement ===
          chrome.settingsPrivate.Enforcement.ENFORCED);
    });
  });

  suite('SimulateWebActuationToggleVisibilityChanged', () => {
    setup(async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ false);
    });

    test('ToggleVisibilityChangesFromEvent', async () => {
      let webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertFalse(isVisible(webActuationToggle));
      webUIListenerCallback(
          'glic-web-actuation-toggle-visibility-changed', true);
      await microtasksFinished();
      webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(isVisible(webActuationToggle));
    });
  });

  suite('SimulateCanActOnWebOnAndOff', () => {
    setup(async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);
    });
    function waitOneTick() {
      return new Promise(resolve => setTimeout(resolve, 0));
    }

    async function setWebActuationDisabledForEnterprise(disabled: boolean) {
      webUIListenerCallback(
          'glic-web-actuation-disabled-for-enterprise-changed', disabled);
      await microtasksFinished();
      await waitOneTick();
      await microtasksFinished();
    }

    test('ToggleDisabledWhenDisabledForEnterprise', async () => {
      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      await microtasksFinished();

      // Verify initial state (enabled).
      let webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(
          isVisible(webActuationToggle),
          'webActuationToggle should be visible');
      assertFalse(webActuationToggle.disabled);

      // Simulate enterprise DISABLING the feature.
      await setWebActuationDisabledForEnterprise(true);

      // Re-query, as dom-if restamped.
      webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(isVisible(webActuationToggle));
      assertTrue(webActuationToggle.disabled);
      assertFalse(webActuationToggle.checked);
    });

    test('MenuCollapsesWhenDisabledForEnterprise', async () => {
      const webActuationExpandButton = $('webActuationExpandButton')!;
      let infoCard = $<CrCollapseElement>('webActuationInfoCollapse')!;
      webUIListenerCallback('glic-web-actuation-enabled-changed', false);
      await microtasksFinished();
      assertFalse(infoCard.opened);
      webActuationExpandButton.click();
      await microtasksFinished();
      assertTrue(infoCard.opened);

      // Simulate enterprise DISABLING the feature.
      await setWebActuationDisabledForEnterprise(true);

      // Re-query, as dom-if restamped.
      infoCard = $<CrCollapseElement>('webActuationInfoCollapse')!;
      assertTrue(!!infoCard);
      assertFalse(infoCard.opened);
    });

    test('PrefDoesNotExpandMenuWhenDisabledForEnterprise', async () => {
      // Start disabled by enterprise.
      await setWebActuationDisabledForEnterprise(true);

      const infoCard = $<CrCollapseElement>('webActuationInfoCollapse')!;
      assertTrue(!!infoCard);        // It exists.
      assertFalse(infoCard.opened);  // Starts closed.

      // Try to enable it via pref (e.g. from sync).
      webUIListenerCallback('glic-web-actuation-enabled-changed', true);
      await microtasksFinished();

      // Should still be closed because webActuationEnabledExpanded_
      // remains false in the enterprise disabled state.
      assertFalse(infoCard.opened);
    });

    test('ToggleReEnablesWhenNoLongerDisabledForEnterprise', async () => {
      // Start disabled.
      await setWebActuationDisabledForEnterprise(true);
      let webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertTrue(webActuationToggle.disabled);

      // Simulate enterprise ENABLING it back.
      await setWebActuationDisabledForEnterprise(false);

      webActuationToggle =
          $<SettingsToggleButtonElement>('webActuationToggle')!;
      assertFalse(webActuationToggle.disabled);
    });
  });

  suite('DataProtection_UserStatusCheckEnabled', () => {
    test('DataProtectionStringsShownForEligibleUser', async () => {
      prefService.setPrefValue(
          PrefName.USER_STATUS, {isEnterpriseAccountDataProtected: true});
      await microtasksFinished();
      const locationToggle =
          $<SettingsToggleButtonElement>('geolocationToggle')!;
      assertEquals(
          page.i18n('glicLocationToggleSublabelDataProtected'),
          locationToggle.subLabel);
      assertEquals('', locationToggle.learnMoreUrl);
      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertEquals(
          page.i18n('glicMicrophoneToggleSublabelDataProtected'),
          microphoneToggle.subLabel);
      assertEquals('', microphoneToggle.learnMoreUrl);
      const tabAccessSubLabel = $('tabAccessSubLabel')!;
      assertEquals(
          page.i18n('glicTabAccessToggleSublabelDataProtected'),
          tabAccessSubLabel.textContent.trim());
      const learnMoreLabel =
          $<HTMLAnchorElement>('shortcutTabAccessConsider1LearnMoreLabel')!;
      assertEquals(
          'https://example.com/data-protection?hl=en-US', learnMoreLabel.href);
    });

    test('DataProtectionStringsNotShownForIneligibleUser', async () => {
      prefService.setPrefValue(
          PrefName.USER_STATUS, {isEnterpriseAccountDataProtected: false});
      await microtasksFinished();
      const locationToggle =
          $<SettingsToggleButtonElement>('geolocationToggle')!;
      assertEquals(
          page.i18n('glicLocationToggleSublabel'), locationToggle.subLabel);
      assertEquals(
          page.i18n('glicLocationToggleLearnMoreUrl'),
          locationToggle.learnMoreUrl);
      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertEquals(
          page.i18n('glicMicrophoneToggleSublabel'), microphoneToggle.subLabel);
      assertEquals('', microphoneToggle.learnMoreUrl);
      const tabAccessSubLabel = $('tabAccessSubLabel')!;
      assertEquals(
          page.i18n('glicTabAccessToggleSublabel'),
          tabAccessSubLabel.textContent.trim());
      const learnMoreLabel =
          $<HTMLAnchorElement>('shortcutTabAccessConsider1LearnMoreLabel')!;
      assertEquals(
          'https://example.com/tab-access?hl=en-US', learnMoreLabel.href);
    });
  });

  suite('DataProtection_UserStatusCheckDisabled', () => {
    test('DataProtectionStringsNotShown', async () => {
      prefService.setPrefValue(
          PrefName.USER_STATUS, {isEnterpriseAccountDataProtected: true});
      await microtasksFinished();
      const locationToggle =
          $<SettingsToggleButtonElement>('geolocationToggle')!;
      assertEquals(
          page.i18n('glicLocationToggleSublabel'), locationToggle.subLabel);
      assertEquals(
          page.i18n('glicLocationToggleLearnMoreUrl'),
          locationToggle.learnMoreUrl);
      const microphoneToggle =
          $<SettingsToggleButtonElement>('microphoneToggle')!;
      assertEquals(
          page.i18n('glicMicrophoneToggleSublabel'), microphoneToggle.subLabel);
      assertEquals('', microphoneToggle.learnMoreUrl);
      const tabAccessSubLabel = $('tabAccessSubLabel')!;
      assertEquals(
          page.i18n('glicTabAccessToggleSublabel'),
          tabAccessSubLabel.textContent.trim());
      const learnMoreLabel =
          $<HTMLAnchorElement>('shortcutTabAccessConsider1LearnMoreLabel')!;
      assertEquals(
          'https://example.com/tab-access?hl=en-US', learnMoreLabel.href);
    });
  });

  suite('MediaUnderstandingToggleVisible', () => {
    setup(async () => {
      loadTimeData.overrideValues({
        headlessCaptionsEnabled: true,
      });
      resetRouterForTesting();
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      page = document.createElement('settings-glic-subpage');
      document.body.appendChild(page);
      await microtasksFinished();
    });

    test('IsVisible', () => {
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertTrue(!!toggle);
      assertTrue(isVisible(toggle));
    });

    test('Enabled', async () => {
      prefService.setPrefValue(PrefName.MEDIA_UNDERSTANDING_ENABLED, true);
      await microtasksFinished();
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertTrue(!!toggle);
      assertTrue(toggle.checked);
    });

    test('Disabled', async () => {
      prefService.setPrefValue(PrefName.MEDIA_UNDERSTANDING_ENABLED, false);
      await microtasksFinished();
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertTrue(!!toggle);
      assertFalse(toggle.checked);
    });

    test('Changed', async () => {
      prefService.setPrefValue(PrefName.MEDIA_UNDERSTANDING_ENABLED, false);
      await microtasksFinished();
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertTrue(!!toggle);

      toggle.click();
      assertTrue(
          prefService.getPref<boolean>(PrefName.MEDIA_UNDERSTANDING_ENABLED)
              .value);
      assertTrue(toggle.checked);

      toggle.click();
      assertFalse(
          prefService.getPref<boolean>(PrefName.MEDIA_UNDERSTANDING_ENABLED)
              .value);
      assertFalse(toggle.checked);
    });

    test('LinkClick', async () => {
      const toggle = $<SettingsToggleButtonElement>('mediaUnderstandingToggle');
      assertTrue(!!toggle);

      const link = toggle.shadowRoot.querySelector('a');
      assertTrue(!!link);
      link.click();
      const url = await openWindowProxy.whenCalled('openUrl');
      assertEquals(
          'https://support.google.com/chrome?p=gic_media_questions', url);
    });
  });

  suite('HotkeyLocalScopeEnabled', () => {
    suiteSetup(function() {
      loadTimeData.overrideValues({
        glicHotkeyLocalScopeEnabled: true,
      });
    });

    setup(function() {
      return createGlicPage(/*initialShortcut=*/ '⌃A');
    });

    test('ToggleVisible', () => {
      const scopeToggle = $<SettingsToggleButtonElement>('scopeToggle');
      assertTrue(!!scopeToggle);
      assertTrue(isVisible(scopeToggle));
    });

    test('ToggleReflectsPref', async () => {
      const scopeToggle = $<SettingsToggleButtonElement>('scopeToggle')!;

      prefService.setPrefValue(PrefName.HOTKEY_GLOBAL_SCOPE_ENABLED, true);
      await microtasksFinished();
      assertTrue(scopeToggle.checked);

      prefService.setPrefValue(PrefName.HOTKEY_GLOBAL_SCOPE_ENABLED, false);
      await microtasksFinished();
      assertFalse(scopeToggle.checked);
    });

    test('TogglingUpdatesPrefAndMetrics', async () => {
      const scopeToggle = $<SettingsToggleButtonElement>('scopeToggle')!;

      // Default is false, click should make it true.
      scopeToggle.click();
      await microtasksFinished();
      assertTrue(
          prefService.getPref<boolean>(PrefName.HOTKEY_GLOBAL_SCOPE_ENABLED)
              .value);
      await verifyUserAction('Glic.Settings.HotkeyScope.Global');
      let isGlobal =
          await glicBrowserProxy.whenCalled('onHotkeyScopeSettingsChange');
      assertTrue(isGlobal);

      glicBrowserProxy.reset();

      // Click again should make it false.
      scopeToggle.click();
      await microtasksFinished();
      assertFalse(
          prefService.getPref<boolean>(PrefName.HOTKEY_GLOBAL_SCOPE_ENABLED)
              .value);
      await verifyUserAction('Glic.Settings.HotkeyScope.Chrome');
      isGlobal =
          await glicBrowserProxy.whenCalled('onHotkeyScopeSettingsChange');
      assertFalse(isGlobal);
    });

    test('MainShortcutVisibleEvenIfLauncherDisabled', async () => {
      const mainShortcutSettingId = 'mainShortcutSetting';
      const selectionShortcutSettingId = 'selectionShortcutSetting';

      // Disable launcher, both shortcuts should still be visible because local
      // scope is enabled.
      prefService.setPrefValue(PrefName.LAUNCHER_ENABLED, false);
      await page.updateComplete;
      assertTrue(isVisible($(mainShortcutSettingId)));
      assertTrue(isVisible($(selectionShortcutSettingId)));
    });
  });

  suite('HotkeyLocalScopeDisabled', () => {
    suiteSetup(function() {
      loadTimeData.overrideValues({
        glicHotkeyLocalScopeEnabled: false,
      });
    });

    setup(function() {
      return createGlicPage(/*initialShortcut=*/ '⌃A');
    });

    test('ToggleHidden', () => {
      const scopeToggle = $<SettingsToggleButtonElement>('scopeToggle');
      assertFalse(isVisible(scopeToggle));
    });
  });

  suite('DevicePolicyToggle', () => {
    test('DevicePolicyRowHiddenByDefault', () => {
      assertFalse(
          !!$<SettingsGeicAssistantSwitcherElement>('assistantSwitcher'));
    });

    test('DevicePolicySwitcherConfigured', async () => {
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ false,
          /*showDevicePolicyToggle=*/ true);

      const switcher =
          $<SettingsGeicAssistantSwitcherElement>('assistantSwitcher');
      assertTrue(!!switcher);
      assertTrue(isVisible(switcher));
      assertEquals(GlicAssistantSelection.ENTERPRISE, switcher.targetSelection);
    });

    test('DevicePolicySwitcherUpdatesWhenVisibilityChanges', async () => {
      assertFalse(
          !!$<SettingsGeicAssistantSwitcherElement>('assistantSwitcher'));

      webUIListenerCallback('show-geic-device-policy-toggle-changed', true);
      await microtasksFinished();
      assertTrue(isVisible(
          $<SettingsGeicAssistantSwitcherElement>('assistantSwitcher')));

      webUIListenerCallback('show-geic-device-policy-toggle-changed', false);
      await microtasksFinished();
      assertFalse(
          !!$<SettingsGeicAssistantSwitcherElement>('assistantSwitcher'));
    });
  });

  suite('SettingsRefresh2026', () => {
    function getPermissionsSection(): HTMLElement {
      const toggle = $<HTMLElement>('geolocationToggle');
      assertTrue(!!toggle);
      const section = toggle.closest<HTMLElement>('.section');
      assertTrue(!!section);
      return section;
    }

    function getAutoBrowseSection(): HTMLElement {
      const section = page.shadowRoot.querySelector<HTMLElement>(
          'settings-glic-web-actuation-section');
      assertTrue(!!section);
      return section;
    }

    setup(function() {
      loadTimeData.overrideValues({
        settingsRefresh2026: '',
        actorLoginFederatedLoginSupportEnabled: false,
        glicExtensionsFeatureEnabled: false,
        showGeminiPersonalContextLink: false,
        showInstructionLink: false,
      });
    });

    teardown(function() {
      loadTimeData.overrideValues({
        actorLoginFederatedLoginSupportEnabled: false,
        glicExtensionsFeatureEnabled: false,
        showGeminiPersonalContextLink: false,
        showInstructionLink: false,
      });
      resetRouterForTesting();
    });

    test('LegacyLayoutWhenRefreshDisabled', async () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: '',
        actorLoginFederatedLoginSupportEnabled: true,
        glicExtensionsFeatureEnabled: true,
        showGeminiPersonalContextLink: true,
        showInstructionLink: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', false);
      resetRouterForTesting();
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);

      const settingsSubpage = page.shadowRoot.querySelector('settings-subpage');
      assertTrue(!!settingsSubpage);
      assertFalse(settingsSubpage.classList.contains('multi-card'));
      assertFalse(!!$('geminiAppSettingsSection'));

      const permissionsSection = getPermissionsSection();
      const autoBrowseSection = getAutoBrowseSection();
      assertTrue(isVisible(autoBrowseSection));

      const activityButton =
          permissionsSection.querySelector<HTMLElement>('#activityButton');
      assertTrue(!!activityButton);
      assertTrue(isVisible(activityButton));

      const extensionsButton =
          permissionsSection.querySelector<HTMLElement>('#extensionsButton');
      assertTrue(!!extensionsButton);
      assertTrue(isVisible(extensionsButton));

      const personalContextLink = permissionsSection.querySelector<HTMLElement>(
          '#geminiPersonalContextLink');
      assertTrue(!!personalContextLink);
      assertTrue(isVisible(personalContextLink));

      const instructionLink =
          permissionsSection.querySelector<HTMLElement>('#InstructionLink');
      assertTrue(!!instructionLink);
      assertTrue(isVisible(instructionLink));

      const actorLoginButton = permissionsSection.querySelector<HTMLElement>(
          '#actorLoginPermissionsButton');
      assertTrue(!!actorLoginButton);
      assertTrue(isVisible(actorLoginButton));
      assertFalse(
          !!autoBrowseSection.querySelector('#actorLoginPermissionsButton'));
    });

    test('GeminiAppSettingsSectionWhenRefreshEnabled', async () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
        glicExtensionsFeatureEnabled: true,
        showGeminiPersonalContextLink: true,
        showInstructionLink: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      await createGlicPage(/*initialShortcut=*/ '⌃A');

      const settingsSubpage = page.shadowRoot.querySelector('settings-subpage');
      assertTrue(!!settingsSubpage);
      assertTrue(settingsSubpage.classList.contains('multi-card'));

      const permissionsSection = getPermissionsSection();
      assertFalse(!!permissionsSection.querySelector('#activityButton'));
      assertFalse(!!permissionsSection.querySelector('#extensionsButton'));
      assertFalse(
          !!permissionsSection.querySelector('#geminiPersonalContextLink'));
      assertFalse(!!permissionsSection.querySelector('#InstructionLink'));

      const geminiAppSettingsSection = $('geminiAppSettingsSection');
      assertTrue(!!geminiAppSettingsSection);
      assertTrue(isVisible(geminiAppSettingsSection));

      const heading = geminiAppSettingsSection.querySelector('h2');
      assertTrue(!!heading);
      assertTrue(isVisible(heading));
      assertEquals(
          loadTimeData.getString('glicGeminiAppSettingsSection'),
          heading.textContent.trim());

      const activityButton =
          geminiAppSettingsSection.querySelector<HTMLElement>(
              '#activityButton');
      assertTrue(!!activityButton);
      assertTrue(isVisible(activityButton));

      const extensionsButton =
          geminiAppSettingsSection.querySelector<HTMLElement>(
              '#extensionsButton');
      assertTrue(!!extensionsButton);
      assertTrue(isVisible(extensionsButton));

      const personalContextLink =
          geminiAppSettingsSection.querySelector<HTMLElement>(
              '#geminiPersonalContextLink');
      assertTrue(!!personalContextLink);
      assertTrue(isVisible(personalContextLink));

      const instructionLink =
          geminiAppSettingsSection.querySelector<HTMLElement>(
              '#InstructionLink');
      assertTrue(!!instructionLink);
      assertTrue(isVisible(instructionLink));

      activityButton.click();
      const url = await openWindowProxy.whenCalled('openUrl');
      assertEquals(page.i18n('glicActivityButtonUrl'), url);
      assertEquals(1, openWindowProxy.getCallCount('openUrl'));
    });

    test(
        'ActorLoginPermissionsInAutoBrowseWhenWebActuationEnabled',
        async () => {
          loadTimeData.overrideValues({
            settingsRefresh2026: 'settings-refresh-2026',
            actorLoginFederatedLoginSupportEnabled: true,
          });
          document.documentElement.toggleAttribute(
              'settings-refresh-2026', true);
          resetRouterForTesting();
          await createGlicPage(
              /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ true);

          const permissionsSection = getPermissionsSection();
          const autoBrowseSection = getAutoBrowseSection();
          assertTrue(isVisible(autoBrowseSection));
          assertFalse(!!permissionsSection.querySelector(
              '#actorLoginPermissionsButton'));

          const actorLoginButton = autoBrowseSection.querySelector<HTMLElement>(
              '#actorLoginPermissionsButton');
          assertTrue(!!actorLoginButton);
          assertTrue(isVisible(actorLoginButton));
          assertEquals(
              actorLoginButton,
              page.getAssociatedControlFor('geminiLoginPermissions'));

          actorLoginButton.click();
          assertEquals(
              routes.GEMINI_LOGIN, Router.getInstance().getCurrentRoute());
        });

    test('ActorLoginPermissionsFallbackWhenWebActuationDisabled', async () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
        actorLoginFederatedLoginSupportEnabled: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      resetRouterForTesting();
      await createGlicPage(
          /*initialShortcut=*/ '⌃A', /*webActuationVisible=*/ false);

      const permissionsSection = getPermissionsSection();
      const autoBrowseSection = getAutoBrowseSection();
      assertFalse(isVisible(autoBrowseSection));
      assertFalse(
          !!autoBrowseSection.querySelector('#actorLoginPermissionsButton'));

      const actorLoginButton = permissionsSection.querySelector<HTMLElement>(
          '#actorLoginPermissionsButton');
      assertTrue(!!actorLoginButton);
      assertTrue(isVisible(actorLoginButton));
      assertEquals(
          actorLoginButton,
          page.getAssociatedControlFor('geminiLoginPermissions'));
    });

    test('DisallowedByAdminHidesGeminiAppSettingsSection', async () => {
      loadTimeData.overrideValues({
        settingsRefresh2026: 'settings-refresh-2026',
        glicExtensionsFeatureEnabled: true,
      });
      document.documentElement.toggleAttribute('settings-refresh-2026', true);
      await createGlicPage(/*initialShortcut=*/ '⌃A');

      assertTrue(!!$('geminiAppSettingsSection'));
      assertTrue(isVisible($('geminiAppSettingsSection')));
      assertFalse(!!$('policyDisabledBanner'));

      await setDisallowedByAdminAndSimulateUpdate(true);

      assertFalse(!!$('geminiAppSettingsSection'));
      assertFalse(!!$('activityButton'));
      assertFalse(!!$('extensionsButton'));
      const banner = $('policyDisabledBanner');
      assertTrue(!!banner);
      assertTrue(isVisible(banner));

      await setDisallowedByAdminAndSimulateUpdate(false);

      assertTrue(!!$('geminiAppSettingsSection'));
      assertTrue(isVisible($('geminiAppSettingsSection')));
      assertFalse(!!$('policyDisabledBanner'));
    });
  });
});
