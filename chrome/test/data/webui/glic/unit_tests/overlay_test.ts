// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {browserProxyFactory, ErrorPanelType, GlicOverlayPageHandlerRemote, LoadingStyle} from 'chrome://glic/glic_overlay.js';
import type {GlicOverlayElement, GlicOverlayPageRemote} from 'chrome://glic/glic_overlay.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {TestMock} from 'chrome://webui-test/test_mock.js';

suite('GlicOverlayTest', () => {
  let overlay: GlicOverlayElement;
  let handler: TestMock<GlicOverlayPageHandlerRemote>&
      GlicOverlayPageHandlerRemote;
  let remote: GlicOverlayPageRemote;
  let overlayTemplate: HTMLElement;

  suiteSetup(() => {
    const initialOverlay = document.querySelector('glic-overlay');
    assertTrue(
        !!initialOverlay, 'initial glic-overlay element not found in DOM');
    overlayTemplate = initialOverlay.cloneNode(true) as HTMLElement;
  });

  setup(() => {
    document.body.className = '';
    document.body.replaceChildren();

    handler = TestMock.fromClass(GlicOverlayPageHandlerRemote);
    const testProxy = browserProxyFactory.createForTest(handler);
    browserProxyFactory.setInstance(testProxy.instance);
    remote = testProxy.remote;

    overlay = overlayTemplate.cloneNode(true) as GlicOverlayElement;
    document.body.appendChild(overlay);
  });

  function getElement<T extends HTMLElement = HTMLElement>(id: string): T {
    const el = overlay.querySelector<T>(`#${id}`);
    assertTrue(!!el, `Element #${id} not found`);
    return el;
  }

  test('ShowLoadingFloating', async () => {
    remote.setOverlayState({loading: LoadingStyle.kFloating});
    await remote.$.flushForTesting();

    assertFalse(getElement('loadingPanel').hidden);
    assertTrue(document.body.classList.contains('floating'));
    assertFalse(document.body.classList.contains('sidePanel'));
  });

  test('ShowLoadingSidePanel', async () => {
    remote.setOverlayState({loading: LoadingStyle.kSidePanel});
    await remote.$.flushForTesting();

    assertFalse(getElement('loadingPanel').hidden);
    assertTrue(document.body.classList.contains('sidePanel'));
    assertFalse(document.body.classList.contains('floating'));
  });

  test('PanelsAreNotInsetWithoutSafeArea', async () => {
    remote.setOverlayState({loading: LoadingStyle.kSidePanel});
    await remote.$.flushForTesting();

    const loading = getElement('sidePanelLoading');
    const header = loading.querySelector('.header');
    const secondLine = loading.querySelector('.secondline');
    assertTrue(!!header && !!secondLine, 'loading placeholders not found');
    assertEquals(0, header.getBoundingClientRect().top);
    assertEquals(window.innerHeight, secondLine.getBoundingClientRect().bottom);

    remote.setOverlayState({error: ErrorPanelType.kError});
    await remote.$.flushForTesting();

    const showError = getElement('showError');
    showError.hidden = false;
    assertEquals(
        window.innerHeight - 20, showError.getBoundingClientRect().bottom);
  });

  test('ShowErrorPanels', async () => {
    const errorTypes: Array<{type: ErrorPanelType, id: string}> = [
      {type: ErrorPanelType.kOffline, id: 'offlinePanel'},
      {type: ErrorPanelType.kError, id: 'errorPanel'},
      {type: ErrorPanelType.kUnavailable, id: 'unavailablePanel'},
      {type: ErrorPanelType.kIneligibleAccount, id: 'ineligibleAccountPanel'},
      {type: ErrorPanelType.kDisabledByAdmin, id: 'disabledByAdminPanel'},
      {
        type: ErrorPanelType.kDisabledByAdminWithLink,
        id: 'disabledByAdminPanel',
      },
      {type: ErrorPanelType.kSignIn, id: 'signInPanel'},
      {
        type: ErrorPanelType.kPendingProviderChangeGeminiToGeic,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kPendingProviderChangeGeminiToGeicPriorUser,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kPendingProviderChangeGeicToGemini,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kPendingProviderChangeGeicToOtherGeic,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kProviderSwitchNoticeGeminiToGeic,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kProviderSwitchNoticeGeicToGemini,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kProviderSwitchNoticeGeicToOtherGeic,
        id: 'providerChangePanel',
      },
      {type: ErrorPanelType.kAssistantChoice, id: 'providerChangePanel'},
      {
        type: ErrorPanelType.kPendingProviderChangeGeminiToGeicUserInitiated,
        id: 'providerChangePanel',
      },
      {
        type: ErrorPanelType.kPendingProviderChangeGeicToGeminiUserInitiated,
        id: 'providerChangePanel',
      },
      {type: ErrorPanelType.kLocationMismatch, id: 'locationMismatchPanel'},
    ];

    const allPanels = Array.from(
        overlay.querySelectorAll<HTMLElement>('#localPanels .dialog.panel'));

    for (const {type, id} of errorTypes) {
      remote.setOverlayState({error: type});
      await remote.$.flushForTesting();

      const expectedPanel = getElement(id);
      assertFalse(expectedPanel.hidden, `Expected ${id} to be visible`);

      for (const panel of allPanels) {
        if (panel !== expectedPanel) {
          assertTrue(
              panel.hidden,
              `Expected ${panel.id} to be hidden when ${id} is active`);
        }
      }

      if (type === ErrorPanelType.kDisabledByAdminWithLink) {
        assertTrue(
            getElement(id).classList.contains('show-disabled-by-admin-link'));
      }
    }
  });

  test('ShowRelaunchPanelCopyForProviderChange', async () => {
    const cases: Array<{type: ErrorPanelType, header: string, body: string[]}> =
        [
          {
            type: ErrorPanelType.kPendingProviderChangeGeminiToGeic,
            header: 'relaunchRequiredGeminiToGeicNoticeHeader',
            body: ['relaunchRequiredGeminiToGeicNotice'],
          },
          {
            type: ErrorPanelType.kPendingProviderChangeGeicToGemini,
            header: 'relaunchRequiredGeicToGeminiNoticeHeader',
            body: [
              'relaunchRequiredGeicToGeminiNotice1',
              'relaunchRequiredGeicToGeminiNotice2',
              'relaunchRequiredGeicToGeminiNotice3',
            ],
          },
          {
            type: ErrorPanelType.kPendingProviderChangeGeminiToGeicPriorUser,
            header: 'providerSwitchNoticeGeminiToGeicHeader',
            body: [
              'providerSwitchNoticeGeminiToGeic1',
              'providerSwitchNoticeGeminiToGeic2',
              'relaunchRequiredGeminiToGeicPriorUserNotice',
            ],
          },
          {
            type: ErrorPanelType.kPendingProviderChangeGeicToOtherGeic,
            header: 'relaunchRequiredGeicToOtherGeicNoticeHeader',
            body: [
              'relaunchRequiredGeicToOtherGeicNotice',
              'relaunchRequiredGeicToOtherGeicNotice2',
            ],
          },
        ];

    // Run the three-paragraph cases between single-paragraph cases to check
    // that unused paragraphs are hidden again.
    for (const {type, header, body} of cases) {
      remote.setOverlayState({error: type});
      await remote.$.flushForTesting();

      assertFalse(getElement('providerChangePanel').hidden);
      assertEquals(
          loadTimeData.getString(header),
          getElement('providerChangeHeadline').textContent);
      for (let i = 0; i < 3; i++) {
        const paragraph = getElement(`providerChangeBody${i + 1}`);
        const key = body[i];
        if (key) {
          assertFalse(paragraph.hidden);
          assertEquals(loadTimeData.getString(key), paragraph.textContent);
        } else {
          assertTrue(paragraph.hidden);
        }
      }
      assertFalse(getElement('relaunchButton').hidden);
      assertTrue(getElement('continueButton').hidden);
    }
  });

  test('ShowProviderSwitchNoticeCopy', async () => {
    const cases: Array<{type: ErrorPanelType, header: string, body: string[]}> =
        [
          {
            type: ErrorPanelType.kProviderSwitchNoticeGeminiToGeic,
            header: 'providerSwitchNoticeGeminiToGeicHeader',
            body: [
              'providerSwitchNoticeGeminiToGeic1',
              'providerSwitchNoticeGeminiToGeic2',
            ],
          },
          {
            type: ErrorPanelType.kProviderSwitchNoticeGeicToGemini,
            header: 'providerSwitchNoticeGeicToGeminiHeader',
            body: [
              'providerSwitchNoticeGeicToGemini1',
              'providerSwitchNoticeGeicToGemini2',
            ],
          },
          {
            type: ErrorPanelType.kProviderSwitchNoticeGeicToOtherGeic,
            header: 'providerSwitchNoticeGeicToOtherGeicHeader',
            body: ['providerSwitchNoticeGeicToOtherGeic'],
          },
        ];

    for (const {type, header, body} of cases) {
      remote.setOverlayState({error: type});
      await remote.$.flushForTesting();

      assertFalse(getElement('providerChangePanel').hidden);
      assertEquals(
          loadTimeData.getString(header),
          getElement('providerChangeHeadline').textContent);
      for (let i = 0; i < 3; i++) {
        const paragraph = getElement(`providerChangeBody${i + 1}`);
        const key = body[i];
        if (key) {
          assertFalse(paragraph.hidden);
          assertEquals(loadTimeData.getString(key), paragraph.textContent);
        } else {
          assertTrue(paragraph.hidden);
        }
      }
      assertTrue(getElement('relaunchButton').hidden);
      assertFalse(getElement('continueButton').hidden);
    }

    // The relaunch panel shows the relaunch button again.
    remote.setOverlayState(
        {error: ErrorPanelType.kPendingProviderChangeGeminiToGeic});
    await remote.$.flushForTesting();
    assertFalse(getElement('relaunchButton').hidden);
    assertTrue(getElement('continueButton').hidden);
  });

  test('ShowAssistantChoiceCopy', async () => {
    remote.setOverlayState({error: ErrorPanelType.kAssistantChoice});
    await remote.$.flushForTesting();

    assertFalse(getElement('providerChangePanel').hidden);
    assertEquals(
        loadTimeData.getString('assistantChoiceHeader'),
        getElement('providerChangeHeadline').textContent);
    assertEquals(
        loadTimeData.getString('assistantChoice1'),
        getElement('providerChangeBody1').textContent);
    assertEquals(
        loadTimeData.getString('assistantChoice2'),
        getElement('providerChangeBody2').textContent);
    assertTrue(getElement('providerChangeBody3').hidden);
    assertFalse(getElement('assistantChoiceButtons').hidden);
    assertTrue(getElement('relaunchButton').hidden);
    assertTrue(getElement('continueButton').hidden);

    // The relaunch panel after the user switches hides the choice buttons.
    remote.setOverlayState({
      error: ErrorPanelType.kPendingProviderChangeGeminiToGeicUserInitiated,
    });
    await remote.$.flushForTesting();
    assertEquals(
        loadTimeData.getString(
            'relaunchRequiredGeminiToGeicUserInitiatedHeader'),
        getElement('providerChangeHeadline').textContent);
    assertEquals(
        loadTimeData.getString('relaunchRequiredGeminiToGeicUserInitiated'),
        getElement('providerChangeBody1').textContent);
    assertTrue(getElement('providerChangeBody2').hidden);
    assertTrue(getElement('providerChangeBody3').hidden);
    assertTrue(getElement('assistantChoiceButtons').hidden);
    assertTrue(getElement('continueButton').hidden);
    assertFalse(getElement('relaunchButton').hidden);

    // The relaunch panel after the user keeps consumer Gemini while on Gemini
    // Enterprise.
    remote.setOverlayState({
      error: ErrorPanelType.kPendingProviderChangeGeicToGeminiUserInitiated,
    });
    await remote.$.flushForTesting();
    assertEquals(
        loadTimeData.getString(
            'relaunchRequiredGeicToGeminiUserInitiatedHeader'),
        getElement('providerChangeHeadline').textContent);
    assertEquals(
        loadTimeData.getString('relaunchRequiredGeicToGeminiUserInitiated'),
        getElement('providerChangeBody1').textContent);
    assertTrue(getElement('providerChangeBody2').hidden);
    assertTrue(getElement('assistantChoiceButtons').hidden);
    assertTrue(getElement('continueButton').hidden);
    assertFalse(getElement('relaunchButton').hidden);
  });

  test('SwitchingMovesFocusToRelaunchPanel', async () => {
    remote.setOverlayState({error: ErrorPanelType.kAssistantChoice});
    await remote.$.flushForTesting();
    const acceptButton = getElement('assistantChoiceAcceptButton');
    acceptButton.focus();
    assertEquals(acceptButton, document.activeElement);

    remote.setOverlayState({
      error: ErrorPanelType.kPendingProviderChangeGeminiToGeicUserInitiated,
    });
    await remote.$.flushForTesting();

    assertEquals(getElement('providerChangePanel'), document.activeElement);
  });

  test('ButtonClicksNotifyHandler', () => {
    const clickCases:
        Array<{id: string, method: keyof GlicOverlayPageHandlerRemote}> = [
          {id: 'retry', method: 'onRetryClicked'},
          {id: 'reload', method: 'onRetryClicked'},
          {id: 'signInButton', method: 'onSignInClicked'},
          {id: 'geicSignInButton', method: 'onSignInClicked'},
          {id: 'relaunchButton', method: 'onRelaunchClicked'},
          {
            id: 'continueButton',
            method: 'onProviderSwitchNoticeContinueClicked',
          },
          {
            id: 'assistantChoiceAcceptButton',
            method: 'onAssistantChoiceAcceptClicked',
          },
          {
            id: 'assistantChoiceDeclineButton',
            method: 'onAssistantChoiceDeclineClicked',
          },
          {id: 'profilePickerButton', method: 'onProfilePickerClicked'},
          {
            id: 'ineligibleAccountHelpButton',
            method: 'onIneligibleAccountHelpClicked',
          },
          {
            id: 'locationMismatchHelpButton',
            method: 'onLocationMismatchHelpClicked',
          },
          {
            id: 'disabledByAdminCloseButton',
            method: 'onDisabledByAdminCloseClicked',
          },
        ];

    for (const {id, method} of clickCases) {
      const button = getElement(id);
      button.click();
      assertEquals(
          1, handler.getCallCount(method), `Expected call for ${method}`);
      handler.resetResolver(method);
    }

    const adminLink = getElement('disabledByAdminPanel').querySelector('a')!;
    adminLink.click();
    assertEquals(1, handler.getCallCount('onDisabledByAdminLinkClicked'));

    const closeButtons =
        Array.from(overlay.querySelectorAll<HTMLElement>('.close-button'));
    assertTrue(closeButtons.length > 0, 'Expected close buttons to exist');
    for (let i = 0; i < closeButtons.length; i++) {
      handler.resetResolver('onClosePanelClicked');
      closeButtons[i]!.click();
      assertEquals(
          1, handler.getCallCount('onClosePanelClicked'),
          `Expected close button ${i} to trigger onClosePanelClicked`);
    }
  });

  test('ProviderChangePanelDialogSemanticsAndFocus', async () => {
    const panel = getElement('providerChangePanel');
    assertEquals('dialog', panel.getAttribute('role'));
    assertEquals('true', panel.getAttribute('aria-modal'));
    assertEquals('-1', panel.getAttribute('tabindex'));

    const labelledBy = panel.getAttribute('aria-labelledby');
    const describedBy = panel.getAttribute('aria-describedby');
    assertTrue(!!labelledBy, 'Expected aria-labelledby attribute');
    assertTrue(!!describedBy, 'Expected aria-describedby attribute');

    const labelEl = getElement(labelledBy);
    const bodyEl = getElement(describedBy);

    for (const type of
             [ErrorPanelType.kProviderSwitchNoticeGeminiToGeic,
              ErrorPanelType.kProviderSwitchNoticeGeicToGemini,
              ErrorPanelType.kProviderSwitchNoticeGeicToOtherGeic,
              ErrorPanelType.kAssistantChoice,
              ErrorPanelType.kPendingProviderChangeGeminiToGeicUserInitiated,
              ErrorPanelType.kPendingProviderChangeGeicToGeminiUserInitiated,
              ErrorPanelType.kPendingProviderChangeGeminiToGeic,
              ErrorPanelType.kPendingProviderChangeGeminiToGeicPriorUser,
              ErrorPanelType.kPendingProviderChangeGeicToGemini,
              ErrorPanelType.kPendingProviderChangeGeicToOtherGeic,
    ]) {
      if (document.activeElement instanceof HTMLElement) {
        document.activeElement.blur();
      }
      assertFalse(panel.contains(document.activeElement));

      remote.setOverlayState({error: type});
      await remote.$.flushForTesting();

      assertFalse(panel.hidden);
      assertEquals(panel, document.activeElement);
      assertTrue(
          (labelEl.textContent?.trim().length ?? 0) > 0,
          `Expected non-empty label text for ${type}`);
      const visibleBodyText =
          Array.from(bodyEl.children)
              .filter(child => !(child as HTMLElement).hidden)
              .map(child => child.textContent?.trim() ?? '')
              .join(' ')
              .trim();
      assertTrue(
          visibleBodyText.length > 0,
          `Expected non-empty visible body text for ${type}`);
    }

    // Incidental state refreshes while focus is inside the dialog must not
    // steal focus from the active control.
    const relaunchButton = getElement('relaunchButton');
    relaunchButton.focus();
    assertEquals(relaunchButton, document.activeElement);
    remote.setOverlayState(
        {error: ErrorPanelType.kPendingProviderChangeGeicToOtherGeic});
    await remote.$.flushForTesting();
    assertEquals(relaunchButton, document.activeElement);
  });

  test('ShowSignInPanelConsumerAndGeicVariants', async () => {
    const originalUsesGeicSignIn = loadTimeData.getBoolean('usesGeicSignIn');
    try {
      loadTimeData.overrideValues({usesGeicSignIn: false});
      remote.setOverlayState({error: ErrorPanelType.kSignIn});
      await remote.$.flushForTesting();

      const consumerPanel = getElement('signInPanel');
      const geicPanel = getElement('geicSignInPanel');
      assertFalse(consumerPanel.hidden);
      assertTrue(geicPanel.hidden);

      loadTimeData.overrideValues({usesGeicSignIn: true});
      remote.setOverlayState({error: ErrorPanelType.kSignIn});
      await remote.$.flushForTesting();

      assertTrue(consumerPanel.hidden);
      assertFalse(geicPanel.hidden);
      assertEquals('dialog', geicPanel.getAttribute('role'));
      assertEquals('true', geicPanel.getAttribute('aria-modal'));
      assertEquals(
          'geicSignInHeadline', geicPanel.getAttribute('aria-labelledby'));
      assertEquals(geicPanel, document.activeElement);
      assertEquals(
          loadTimeData.getString('geicSignInNoticeHeader'),
          getElement('geicSignInHeadline').textContent?.trim());
      assertEquals(
          loadTimeData.getString('geicSignInNoticeActionButton'),
          getElement('geicSignInButton').textContent?.trim());

      // Incidental state refreshes while focus is inside the dialog must not
      // steal focus from the active control.
      const geicSignInButton = getElement('geicSignInButton');
      geicSignInButton.focus();
      assertEquals(geicSignInButton, document.activeElement);
      remote.setOverlayState({error: ErrorPanelType.kSignIn});
      await remote.$.flushForTesting();
      assertEquals(geicSignInButton, document.activeElement);
    } finally {
      loadTimeData.overrideValues({usesGeicSignIn: originalUsesGeicSignIn});
    }
  });
});
