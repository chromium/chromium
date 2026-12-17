// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DismissModuleElementEvent, MostRelevantTabResumptionModuleElement, WidgetSignInPromptElement} from 'chrome://new-tab-page/lazy_load.js';
import {mostRelevantTabResumptionDescriptor, MostRelevantTabResumptionProxyImpl} from 'chrome://new-tab-page/lazy_load.js';
import type {URLVisit} from 'chrome://new-tab-page/new_tab_page.js';
import {$$, DecorationType, FormFactor, ScoredURLUserAction, TabResumptionPageHandlerRemote as PageHandlerRemote, VisitSource} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {MetricsTracker} from 'chrome://webui-test/metrics_test_support.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

function createSampleURLVisits(count: number): URLVisit[] {
  return new Array(count).fill(0).map(
      (_, i) => createSampleURLVisit({sessionName: i.toString()}));
}

function createSampleURLVisit(
    overrides?: Partial<URLVisit>,
    ): URLVisit {
  const url_visit: URLVisit = Object.assign(
      {
        decoration: {
          type: DecorationType.kVisitedXAgo,
          displayString: 'You visited 0 seconds ago',
        },
        formFactor: FormFactor.kDesktop,
        isKnownToSync: false,
        sessionName: 'Test Device',
        url: 'https://www.foo.com',
        urlKey: '',
        title: 'Test Tab Title',
        timestamp: Date.now(),
        trainingRequestId: 0,
        relativeTime: {microseconds: BigInt(0)},
        relativeTimeText: '0 seconds ago',
        source: VisitSource.kTab,
      },
      overrides);

  return url_visit;
}

suite('NewTabPageModulesMostRelevantTabResumptionModuleTest', () => {
  let handler: TestMock<PageHandlerRemote>;
  let metrics: MetricsTracker;

  suiteSetup(() => {
    loadTimeData.overrideValues({
      isSignedIn: true,
      modulesRedesignedEnabled: true,
      modulesMostRelevantTabResumptionSeeMoreAcc: 'See more tabs',
      widgetPlatformEnabled: false,
    });
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(PageHandlerRemote, mock => {
      MostRelevantTabResumptionProxyImpl.setInstance(
          new MostRelevantTabResumptionProxyImpl(mock));
    });
    metrics = fakeMetricsPrivate();
  });

  async function initializeModule(urlVisits: URLVisit[]):
      Promise<MostRelevantTabResumptionModuleElement> {
    handler.setPromiseResolveFor('getURLVisits', {urlVisits});
    const moduleElement = await mostRelevantTabResumptionDescriptor.initialize(
                              0) as MostRelevantTabResumptionModuleElement;
    document.body.append(moduleElement);

    await microtasksFinished();
    return moduleElement;
  }

  suite('Core', () => {
    test('No module created if no tab resumption data', async () => {
      // Arrange.
      const moduleElement = await initializeModule([]);

      // Assert.
      assertEquals(null, moduleElement);
    });

    test('Module instance created successfully', async () => {
      const moduleElement = await initializeModule(createSampleURLVisits(1));
      assertTrue(!!moduleElement);
    });

    test('Header element populated with correct data', async () => {
      // Arrange.
      const moduleElement = await initializeModule(createSampleURLVisits(1));

      // Assert.
      assertTrue(!!moduleElement);
      const headerElement = $$(moduleElement, 'ntp-module-header');
      assertTrue(!!headerElement);
      const actionMenu = $$(headerElement, 'cr-action-menu');
      assertTrue(!!actionMenu);

      const actionMenuItems =
          [...actionMenu.querySelectorAll('button.dropdown-item')];
      assertEquals(3, actionMenuItems.length);
      ['disable', 'info', 'customize-module'].forEach((action, index) => {
        assertEquals(
            action, actionMenuItems[index]!.getAttribute('data-action'));
      });
    });

    test('Header info button click opens info dialog', async () => {
      // Arrange.
      const moduleElement = await initializeModule(createSampleURLVisits(1));

      // Assert.
      assertTrue(!!moduleElement);
      const headerElement = $$(moduleElement, 'ntp-module-header');
      assertTrue(!!headerElement);
      const infoButton = $$<HTMLElement>(headerElement, '#info');
      assertTrue(!!infoButton);
      infoButton.click();
      await microtasksFinished();

      assertTrue(!!$$(moduleElement, 'ntp-info-dialog'));
    });

    test('Tab dismiss button dispatches dismiss tab event', async () => {
      // Arrange.
      const moduleElement = await initializeModule(createSampleURLVisits(2));

      // Assert.
      assertTrue(!!moduleElement);
      const waitForDismissEvent =
          eventToPromise('dismiss-module-element', moduleElement);
      const dismissButton = $$<HTMLElement>(moduleElement, 'cr-icon-button');
      assertTrue(!!dismissButton);
      dismissButton.click();
      await microtasksFinished();

      const dismissEvent: DismissModuleElementEvent = await waitForDismissEvent;
      assertEquals('Tab hidden', dismissEvent.detail.message);
      assertEquals(
          1, metrics.count('NewTabPage.TabResumption.VisitDismissIndex', 0));
      assertEquals(1, handler.getCallCount('dismissURLVisit'));

      // Act.
      const restoreCallback = dismissEvent.detail.restoreCallback!;
      restoreCallback();
      assertTrue(!!moduleElement);
      assertEquals(
          1, metrics.count('NewTabPage.TabResumption.VisitRestoreIndex', 0));
    });

    test('Tab click fires usage event', async () => {
      // Arrange.
      const moduleElement = await initializeModule(createSampleURLVisits(1));

      // Assert.
      assertTrue(!!moduleElement);
      const urlVisitElement = $$<HTMLElement>(moduleElement, '.url-visit');
      assertTrue(!!urlVisitElement);
      const waitForUsageEvent = eventToPromise('usage', moduleElement);
      urlVisitElement.removeAttribute('href');
      urlVisitElement.click();
      await microtasksFinished();
      assertEquals(1, metrics.count('NewTabPage.TabResumption.ClickIndex'));
      assertEquals(
          1,
          metrics.count(
              'NewTabPage.TabResumption.Visit.ClickSource', VisitSource.kTab));
      assertEquals(
          ScoredURLUserAction.kSeen, handler.getArgs('recordAction')[0][0]);
      assertEquals(
          ScoredURLUserAction.kActivated,
          handler.getArgs('recordAction')[1][0]);

      await waitForUsageEvent;
    });

    test('See More click fires usage event', async () => {
      // Arrange.
      const moduleElement = await initializeModule(createSampleURLVisits(1));

      // Assert.
      assertTrue(!!moduleElement);
      const seeMoreButtonElement =
          ($$(moduleElement,
              '#seeMoreButtonContainer'))!.querySelector<HTMLElement>('a');
      assertTrue(!!seeMoreButtonElement);
      assertEquals(
          'See more tabs', seeMoreButtonElement.getAttribute('aria-label'));
      const waitForUsageEvent = eventToPromise('usage', moduleElement);
      seeMoreButtonElement.removeAttribute('href');
      seeMoreButtonElement.click();
      assertEquals(1, metrics.count('NewTabPage.TabResumption.SeeMoreClick'));
      await waitForUsageEvent;
    });

    test(
        'Caps rendered and recorded visits at max when flag is off',
        async () => {
          const moduleElement =
              await initializeModule(createSampleURLVisits(8));

          assertTrue(!!moduleElement);
          assertEquals(
              5,
              moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
          assertEquals(5, handler.getCallCount('recordAction'));
          for (const args of handler.getArgs('recordAction')) {
            assertEquals(ScoredURLUserAction.kSeen, args[0]);
          }
          assertEquals(null, $$(moduleElement, '#zeroState'));
        });

    test(
        'Dismissing last visit fires dismiss-module-instance when flag is off',
        async () => {
          const moduleElement =
              await initializeModule(createSampleURLVisits(1));
          assertTrue(!!moduleElement);
          let elementDismissed = false;
          moduleElement.addEventListener('dismiss-module-element', () => {
            elementDismissed = true;
          });
          const waitForDismissInstanceEvent =
              eventToPromise('dismiss-module-instance', moduleElement);

          const dismissButton =
              $$<HTMLElement>(moduleElement, 'cr-icon-button');
          assertTrue(!!dismissButton);
          dismissButton.click();
          await waitForDismissInstanceEvent;
          await microtasksFinished();

          assertFalse(elementDismissed);
          assertEquals(null, $$(moduleElement, '#zeroState'));
        });
  });

  suite('WidgetPlatform', () => {
    setup(() => {
      loadTimeData.overrideValues({
        isSignedIn: true,
        widgetPlatformEnabled: true,
        modulesTabResumptionZeroStateTitle: 'No recent tabs yet',
        modulesTabResumptionZeroStateText:
            'Tabs you recently visited across your devices show up here',
      });
    });

    teardown(() => {
      loadTimeData.overrideValues({
        isSignedIn: true,
        widgetPlatformEnabled: false,
      });
    });

    test('Renders and records all visits beyond the max', async () => {
      const moduleElement = await initializeModule(createSampleURLVisits(8));

      assertTrue(!!moduleElement);
      assertEquals(
          8, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
      assertEquals(8, handler.getCallCount('recordAction'));
      for (const args of handler.getArgs('recordAction')) {
        assertEquals(ScoredURLUserAction.kSeen, args[0]);
      }
      assertEquals(null, $$(moduleElement, '#zeroState'));
    });

    test('Renders zero state when there are no visits', async () => {
      const moduleElement = await initializeModule([]);

      assertTrue(!!moduleElement);
      const zeroState = $$(moduleElement, '#zeroState');
      assertTrue(!!zeroState);
      assertEquals(
          'No recent tabs yet',
          zeroState.querySelector('.url-visit-title')!.textContent.trim());
      assertEquals(
          'Tabs you recently visited across your devices show up here',
          zeroState.querySelector(
                       '.url-visit-description')!.textContent.trim());
      assertEquals(
          0, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
      assertEquals(0, handler.getCallCount('recordAction'));
    });

    test('Dismissing the last visit shows zero state', async () => {
      const moduleElement = await initializeModule(createSampleURLVisits(1));
      assertTrue(!!moduleElement);
      let instanceDismissed = false;
      moduleElement.addEventListener('dismiss-module-instance', () => {
        instanceDismissed = true;
      });
      const waitForDismissEvent =
          eventToPromise('dismiss-module-element', moduleElement);

      const dismissButton = $$<HTMLElement>(moduleElement, 'cr-icon-button');
      assertTrue(!!dismissButton);
      dismissButton.click();
      const dismissEvent: DismissModuleElementEvent = await waitForDismissEvent;
      await microtasksFinished();

      assertFalse(instanceDismissed);
      assertTrue(!!$$(moduleElement, '#zeroState'));
      assertEquals(
          0, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);

      dismissEvent.detail.restoreCallback!();
      await microtasksFinished();

      assertEquals(null, $$(moduleElement, '#zeroState'));
      assertEquals(
          1, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
      assertEquals(1, handler.getCallCount('restoreURLVisit'));
    });

    test('Shows sign-in prompt when signed out', async () => {
      loadTimeData.overrideValues({
        isSignedIn: false,
        widgetSignInButton: 'Sign in',
        modulesTabResumptionSignInHeading: 'Sign in to see tabs',
        modulesTabResumptionSignInDescription:
            'Tabs on your other devices show up here.',
      });

      const moduleElement =
          await mostRelevantTabResumptionDescriptor.initialize(0) as
          MostRelevantTabResumptionModuleElement;
      assertTrue(!!moduleElement);
      document.body.append(moduleElement);
      await microtasksFinished();

      assertEquals(0, handler.getCallCount('getURLVisits'));
      const prompt =
          moduleElement.shadowRoot.querySelector<WidgetSignInPromptElement>(
              '#signInPrompt');
      assertTrue(isVisible(prompt));
      assertEquals('cr:devices', prompt!.icon);
      assertEquals('Sign in to see tabs', prompt!.heading);
      assertEquals(
          'Tabs on your other devices show up here.', prompt!.description);
      assertEquals(null, $$(moduleElement, '#zeroState'));
      assertEquals(null, $$(moduleElement, '#seeMoreButtonContainer'));
    });
  });
});
