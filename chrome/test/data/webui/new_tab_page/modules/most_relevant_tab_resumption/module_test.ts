// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DismissModuleElementEvent, MostRelevantTabResumptionModuleElement, WidgetSignInPromptElement} from 'chrome://new-tab-page/lazy_load.js';
import {mostRelevantTabResumptionDescriptor, MostRelevantTabResumptionProxyImpl} from 'chrome://new-tab-page/lazy_load.js';
import type {URLVisit} from 'chrome://new-tab-page/new_tab_page.js';
import {$$, DecorationType, FormFactor, ScoredURLUserAction, TabResumptionPageHandlerRemote as PageHandlerRemote, VisitSource} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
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

    test('Does not render widget layout when flag is off', async () => {
      loadTimeData.overrideValues({
        modulesMostRelevantTabResumptionSeeMore: 'See more',
      });
      const moduleElement = await initializeModule(createSampleURLVisits(3));

      assertTrue(!!moduleElement);
      assertFalse(moduleElement.hasAttribute('widget-platform-enabled'));
      assertEquals(null, $$(moduleElement, '#heroVisit'));
      assertEquals(null, $$(moduleElement, '#bandLabel'));
      assertEquals(null, $$(moduleElement, '#footerCount'));
      assertEquals(
          0, moduleElement.shadowRoot.querySelectorAll('.widget-row').length);
      assertEquals(
          3, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
      const seeMoreLink =
          $$(moduleElement, '#seeMoreButtonContainer')!.querySelector('a');
      assertTrue(!!seeMoreLink);
      assertEquals('See more', seeMoreLink.textContent.trim());
      assertTrue(!!seeMoreLink.querySelector('#hoverContainer'));
    });
  });

  suite('WidgetPlatform', () => {
    setup(() => {
      loadTimeData.overrideValues({
        isSignedIn: true,
        widgetPlatformEnabled: true,
        modulesTabResumptionZeroStateTitle: 'No tabs from your other devices',
        modulesTabResumptionZeroStateText:
            'Tabs you open on your phone or another computer show up here.',
        modulesTabResumptionSeeAllTabs: 'See all tabs',
        modulesTabResumptionEarlierToday: 'Earlier today',
        modulesTabResumptionWidgetMoreCount: '$1 more',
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
      const container = document.createElement('div');
      container.style.height = '328px';
      container.style.width = '280px';
      document.body.append(container);
      handler.setPromiseResolveFor('getURLVisits', {urlVisits: []});
      const moduleElement =
          await mostRelevantTabResumptionDescriptor.initialize(0) as
          MostRelevantTabResumptionModuleElement;
      assertTrue(!!moduleElement);
      container.append(moduleElement);
      await microtasksFinished();

      assertEquals(
          0, moduleElement.shadowRoot.querySelectorAll('a.url-visit').length);
      assertEquals(0, handler.getCallCount('recordAction'));

      const urlVisitsList = $$<HTMLElement>(moduleElement, '#urlVisitsList');
      assertTrue(!!urlVisitsList);

      const zeroState = $$<HTMLElement>(moduleElement, '#zeroState');
      assertTrue(!!zeroState);

      const iconContainer =
          zeroState.querySelector<HTMLElement>('#zeroStateIconContainer');
      assertTrue(!!iconContainer);
      assertEquals('true', iconContainer.getAttribute('aria-hidden'));

      const iconBackground =
          iconContainer.querySelector('#zeroStateIconBackground');
      assertTrue(!!iconBackground);
      assertEquals('modules:cookie', iconBackground.getAttribute('icon'));

      const icon = iconContainer.querySelector('#zeroStateIcon');
      assertTrue(!!icon);
      assertEquals('cr:devices', icon.getAttribute('icon'));

      const heading = zeroState.querySelector<HTMLElement>('#zeroStateHeading');
      assertTrue(!!heading);
      assertEquals(
          'No tabs from your other devices', heading.textContent.trim());

      const description =
          zeroState.querySelector<HTMLElement>('#zeroStateDescription');
      assertTrue(!!description);
      assertEquals(
          'Tabs you open on your phone or another computer show up here.',
          description.textContent.trim());
      assertEquals('normal', getComputedStyle(description).whiteSpace);

      const urlVisitsListRect = urlVisitsList.getBoundingClientRect();
      const zeroStateRect = zeroState.getBoundingClientRect();
      const iconRect = iconContainer.getBoundingClientRect();
      const descriptionRect = description.getBoundingClientRect();
      assertNear(urlVisitsListRect.height, zeroStateRect.height, 1);
      assertNear(
          (zeroStateRect.left + zeroStateRect.right) / 2,
          (iconRect.left + iconRect.right) / 2, 1);
      assertNear(
          (zeroStateRect.top + zeroStateRect.bottom) / 2,
          (iconRect.top + descriptionRect.bottom) / 2, 1);

      const seeMoreContainer =
          $$<HTMLElement>(moduleElement, '#seeMoreButtonContainer');
      assertTrue(!!seeMoreContainer);
      const seeMoreRect = seeMoreContainer.getBoundingClientRect();
      assertNear(
          moduleElement.getBoundingClientRect().bottom, seeMoreRect.bottom, 1);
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

    function getWidgetRows(
        moduleElement: MostRelevantTabResumptionModuleElement): HTMLElement[] {
      return Array.from(moduleElement.shadowRoot.querySelectorAll<HTMLElement>(
          'a.widget-row'));
    }

    function getTitle(element: HTMLElement): string {
      return element.querySelector('.url-visit-title')!.textContent.trim();
    }

    async function waitForResize() {
      for (let i = 0; i < 3; i++) {
        await new Promise(resolve => requestAnimationFrame(resolve));
      }
      await microtasksFinished();
    }

    test('Renders hero card, compact rows, and footer', async () => {
      const moduleElement = await initializeModule([
        createSampleURLVisit({
          title: 'Hero Tab',
          sessionName: 'Pixel 8',
          url: 'https://www.hero.com',
          decoration: {
            type: DecorationType.kVisitedXAgo,
            displayString: '2 min ago',
          },
        }),
        createSampleURLVisit({
          title: 'Second Tab',
          sessionName: 'MacBook',
          url: 'https://www.cnn.com',
        }),
        createSampleURLVisit({
          title: 'Third Tab',
          sessionName: null,
          url: 'https://nytimes.com/article',
          decoration: {
            type: DecorationType.kVisitedXAgo,
            displayString: 'You visited 1 hour ago',
          },
        }),
      ]);
      assertTrue(!!moduleElement);
      assertTrue(moduleElement.hasAttribute('widget-platform-enabled'));

      const hero = $$<HTMLElement>(moduleElement, '#heroVisit');
      assertTrue(!!hero);
      assertEquals('0', hero.dataset['index']);
      assertEquals('Hero Tab', getTitle(hero));
      assertEquals(
          'Pixel 8 \u00b7 2 min ago',
          hero.querySelector('.hero-subtitle')!.textContent.trim());

      const rows = getWidgetRows(moduleElement);
      assertEquals(2, rows.length);
      assertEquals('1', rows[0]!.dataset['index']);
      assertEquals('Second Tab', getTitle(rows[0]!));
      assertEquals(
          'cnn.com',
          rows[0]!.querySelector('.widget-row-domain')!.textContent.trim());
      assertEquals(
          'MacBook',
          rows[0]!.querySelector('.widget-row-meta')!.textContent.trim());
      assertEquals('2', rows[1]!.dataset['index']);
      assertEquals('Third Tab', getTitle(rows[1]!));
      assertEquals(
          'nytimes.com',
          rows[1]!.querySelector('.widget-row-domain')!.textContent.trim());
      assertEquals(
          'You visited 1 hour ago',
          rows[1]!.querySelector('.widget-row-meta')!.textContent.trim());

      const seeMoreLink =
          $$(moduleElement, '#seeMoreButtonContainer')!.querySelector('a');
      assertTrue(!!seeMoreLink);
      assertEquals('See all tabs', seeMoreLink.textContent.trim());
      assertEquals(null, seeMoreLink.getAttribute('aria-label'));
      assertEquals('chrome://history/syncedTabs', seeMoreLink.href);
      assertEquals(null, seeMoreLink.querySelector('#hoverContainer'));
      assertTrue($$<HTMLElement>(moduleElement, '#footerCount')!.hidden);
    });

    test('Dismissing the hero promotes the next visit', async () => {
      const moduleElement = await initializeModule([
        createSampleURLVisit({title: 'First'}),
        createSampleURLVisit({title: 'Second'}),
        createSampleURLVisit({title: 'Third'}),
      ]);
      assertTrue(!!moduleElement);
      const waitForDismissEvent =
          eventToPromise('dismiss-module-element', moduleElement);

      const dismissButton =
          $$<HTMLElement>(moduleElement, '#heroVisit cr-icon-button');
      assertTrue(!!dismissButton);
      dismissButton.click();
      const dismissEvent: DismissModuleElementEvent = await waitForDismissEvent;
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.TabResumption.VisitDismissIndex', 0));
      assertEquals(1, handler.getCallCount('dismissURLVisit'));
      assertEquals('First', handler.getArgs('dismissURLVisit')[0].title);
      assertEquals(
          'Second', getTitle($$<HTMLElement>(moduleElement, '#heroVisit')!));
      let rows = getWidgetRows(moduleElement);
      assertEquals(1, rows.length);
      assertEquals('1', rows[0]!.dataset['index']);
      assertEquals('Third', getTitle(rows[0]!));

      dismissEvent.detail.restoreCallback!();
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.TabResumption.VisitRestoreIndex', 0));
      assertEquals(1, handler.getCallCount('restoreURLVisit'));
      assertEquals(
          'First', getTitle($$<HTMLElement>(moduleElement, '#heroVisit')!));
      rows = getWidgetRows(moduleElement);
      assertEquals(2, rows.length);
      assertEquals('Second', getTitle(rows[0]!));
      assertEquals('Third', getTitle(rows[1]!));
    });

    test('Dismissing a compact row dismisses its visit', async () => {
      const moduleElement = await initializeModule([
        createSampleURLVisit({title: 'First'}),
        createSampleURLVisit({title: 'Second'}),
        createSampleURLVisit({title: 'Third'}),
      ]);
      assertTrue(!!moduleElement);
      const waitForDismissEvent =
          eventToPromise('dismiss-module-element', moduleElement);

      getWidgetRows(moduleElement)[1]!
          .querySelector<HTMLElement>('cr-icon-button')!.click();
      await waitForDismissEvent;
      await microtasksFinished();

      assertEquals(
          1, metrics.count('NewTabPage.TabResumption.VisitDismissIndex', 2));
      assertEquals('Third', handler.getArgs('dismissURLVisit')[0].title);
      assertEquals(
          'First', getTitle($$<HTMLElement>(moduleElement, '#heroVisit')!));
      const rows = getWidgetRows(moduleElement);
      assertEquals(1, rows.length);
      assertEquals('Second', getTitle(rows[0]!));
    });

    test('Clicking hero and compact rows records click index', async () => {
      const moduleElement = await initializeModule(createSampleURLVisits(3));
      assertTrue(!!moduleElement);

      const hero = $$<HTMLElement>(moduleElement, '#heroVisit');
      assertTrue(!!hero);
      hero.removeAttribute('href');
      hero.click();
      const row = getWidgetRows(moduleElement)[0];
      assertTrue(!!row);
      row.removeAttribute('href');
      row.click();
      await microtasksFinished();

      assertEquals(1, metrics.count('NewTabPage.TabResumption.ClickIndex', 0));
      assertEquals(1, metrics.count('NewTabPage.TabResumption.ClickIndex', 1));
      const recordActionArgs = handler.getArgs('recordAction');
      assertEquals(5, recordActionArgs.length);
      assertEquals(ScoredURLUserAction.kActivated, recordActionArgs[3][0]);
      assertEquals(ScoredURLUserAction.kActivated, recordActionArgs[4][0]);
    });

    test('Fits whole rows to the widget height', async () => {
      const container = document.createElement('div');
      container.style.height = '220px';
      container.style.width = '400px';
      document.body.append(container);
      handler.setPromiseResolveFor(
          'getURLVisits', {urlVisits: createSampleURLVisits(8)});
      const moduleElement =
          await mostRelevantTabResumptionDescriptor.initialize(0) as
          MostRelevantTabResumptionModuleElement;
      assertTrue(!!moduleElement);
      container.append(moduleElement);
      await microtasksFinished();
      await waitForResize();

      function assertRowsFit() {
        const rows = getWidgetRows(moduleElement);
        assertEquals(7, rows.length);
        const hiddenCount = rows.filter(row => row.hidden).length;
        assertTrue(hiddenCount > 0);
        // Only trailing rows are hidden, and visible rows are never clipped.
        assertTrue(rows.slice(rows.length - hiddenCount).every(r => r.hidden));
        const listBottom =
            $$(moduleElement, '#urlVisitsList')!.getBoundingClientRect().bottom;
        for (const row of rows.filter(r => !r.hidden)) {
          assertTrue(row.getBoundingClientRect().bottom <= listBottom + 0.5);
        }
        const footerCount = $$<HTMLElement>(moduleElement, '#footerCount');
        assertTrue(!!footerCount);
        assertFalse(footerCount.hidden);
        assertEquals(`${hiddenCount} more`, footerCount.textContent.trim());
        assertTrue($$<HTMLElement>(moduleElement, '#bandLabel')!.hidden);
      }

      // Short widget: overflowing rows are hidden and counted in the footer.
      assertRowsFit();

      // Tall widget: all rows fit and the band label is shown.
      container.style.height = '600px';
      await waitForResize();
      const bandLabel = $$<HTMLElement>(moduleElement, '#bandLabel');
      assertTrue(!!bandLabel);
      assertFalse(bandLabel.hidden);
      assertEquals('Earlier today', bandLabel.textContent.trim());
      assertTrue(getWidgetRows(moduleElement).every(row => !row.hidden));
      assertTrue($$<HTMLElement>(moduleElement, '#footerCount')!.hidden);

      // Moving the element in the DOM reconnects the resize observer.
      moduleElement.remove();
      container.style.height = '220px';
      container.append(moduleElement);
      await microtasksFinished();
      await waitForResize();
      assertRowsFit();
    });
  });
});
