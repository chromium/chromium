// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, LaunchpadTaskData, LaunchpadWidgetElement} from 'chrome://new-tab-page/lazy_load.js';
import {launchpadDescriptor, ModuleRegistry} from 'chrome://new-tab-page/lazy_load.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertLT, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('NewTabPageModulesLaunchpadWidgetTest', () => {
  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
  });

  async function createLaunchpadWidget(): Promise<LaunchpadWidgetElement> {
    const module =
        await launchpadDescriptor.initialize(0) as LaunchpadWidgetElement;
    assertTrue(!!module);
    document.body.append(module);
    await microtasksFinished();
    return module;
  }

  test('shows zero state greeting by default', async () => {
    const module = await createLaunchpadWidget();

    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(
        loadTimeData.getString('modulesLaunchpadTitle'),
        module.$.moduleHeader.headerText);
    assertTrue(isVisible(module.$.greeting));
    assertEquals(
        loadTimeData.getString('modulesLaunchpadZeroStateGreeting'),
        module.$.greeting.textContent.trim());
    assertFalse(isVisible(module.$.taskList));
  });

  test(
      'renders task cards when tasks are provided and resets to zero state',
      async () => {
        const module = await createLaunchpadWidget();
        const tasks: LaunchpadTaskData[] = [
          {
            id: '1',
            title: 'Check in for your flight from LAX-OGG',
            description:
                'Qatar Airways QR 572, confirmation ABJE48, passport required',
            ctaLabel: 'Check-in',
            canAutoBrowse: true,
          },
          {
            id: '2',
            title: 'RSVP to Maya\'s birthday party',
            description: 'Saturday, June 7 at 6 PM',
            ctaLabel: 'RSVP',
            canAutoBrowse: true,
          },
        ];
        module.tasks = tasks;
        await microtasksFinished();

        assertFalse(isVisible(module.$.greeting));
        assertTrue(isVisible(module.$.taskList));

        const items = module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item');
        assertEquals(tasks.length, items.length);

        for (let i = 0; i < tasks.length; i++) {
          const item = items[i]!;
          const expected = tasks[i]!;
          assertTrue(isVisible(item.$.completeButton));
          assertEquals('Mark complete', item.$.completeButton.title);
          assertEquals(
              `Mark ${expected.title} as complete`,
              item.$.completeButton.getAttribute('aria-label'));
          assertEquals(expected.title, item.$.title.textContent.trim());
          assertEquals(
              expected.description, item.$.description.textContent.trim());

          const autoBrowseButton =
              item.shadowRoot.querySelector<HTMLElement>('#autoBrowseButton');
          assertTrue(isVisible(autoBrowseButton));
          assertEquals(
              'Use Chrome Autobrowse to complete task',
              autoBrowseButton!.title);
          assertEquals(
              `Use Chrome Autobrowse to complete ${expected.title}`,
              autoBrowseButton!.getAttribute('aria-label'));
          const autoBrowseIcon = autoBrowseButton!.querySelector('cr-icon');
          assertTrue(!!autoBrowseIcon);
          assertEquals('true', autoBrowseIcon.getAttribute('aria-hidden'));

          assertTrue(isVisible(item.$.ctaButton));
          assertEquals(expected.ctaLabel, item.$.ctaButton.textContent.trim());
          assertEquals(
              'title', item.$.ctaButton.getAttribute('aria-describedby'));

          assertTrue(isVisible(item.$.moreActionsButton));
          assertEquals('More actions', item.$.moreActionsButton.title);
          assertEquals(
              `More actions for ${expected.title}`,
              item.$.moreActionsButton.getAttribute('aria-label'));
        }

        module.tasks = [];
        await microtasksFinished();
        assertTrue(isVisible(module.$.greeting));
        assertFalse(isVisible(module.$.taskList));
      });

  test('hides autobrowse button when task does not support it', async () => {
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTaskData[] = [
      {
        id: '3',
        title: 'Register Breville espresso machine recall',
        description:
            'Model 1G2G heating element recall, qualifies for free replacement',
        ctaLabel: 'Register now',
        canAutoBrowse: false,
      },
    ];
    module.tasks = tasks;
    await microtasksFinished();

    const items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(1, items.length);
    const item = items[0]!;
    assertEquals(null, item.shadowRoot.querySelector('#autoBrowseButton'));
    assertTrue(isVisible(item.$.taskActions));
    assertTrue(isVisible(item.$.ctaButton));
    assertEquals('Register now', item.$.ctaButton.textContent.trim());
  });

  test('hides cta button when ctaLabel is empty', async () => {
    const module = await createLaunchpadWidget();
    const tasks: LaunchpadTaskData[] = [
      {
        id: '4',
        title: 'Task with autobrowse only',
        description: 'No primary CTA label',
        ctaLabel: '',
        canAutoBrowse: true,
      },
      {
        id: '5',
        title: 'Task without actions',
        description: 'No primary CTA label or autobrowse',
        ctaLabel: '',
        canAutoBrowse: false,
      },
    ];
    module.tasks = tasks;
    await microtasksFinished();

    const items = module.$.taskList.shadowRoot.querySelectorAll(
        'ntp-launchpad-task-item');
    assertEquals(2, items.length);

    assertTrue(isVisible(items[0]!.$.taskActions));
    assertTrue(isVisible(
        items[0]!.shadowRoot.querySelector<HTMLElement>('#autoBrowseButton')));
    assertFalse(isVisible(items[0]!.$.ctaButton));

    assertFalse(isVisible(items[1]!.$.taskActions));
    assertEquals(null, items[1]!.shadowRoot.querySelector('#autoBrowseButton'));
    assertFalse(isVisible(items[1]!.$.ctaButton));
  });

  test('preserves special characters in task title aria-labels', async () => {
    const module = await createLaunchpadWidget();
    const title = '<CLOH< Check in & confirm';
    const tasks: LaunchpadTaskData[] = [
      {
        id: '6',
        title,
        description: 'Details',
        ctaLabel: 'Open',
        canAutoBrowse: true,
      },
    ];
    module.tasks = tasks;
    await microtasksFinished();

    const item =
        module.$.taskList.shadowRoot.querySelector('ntp-launchpad-task-item')!;
    const autoBrowseButton =
        item.shadowRoot.querySelector<HTMLElement>('#autoBrowseButton')!;
    assertEquals(
        `Mark ${title} as complete`,
        item.$.completeButton.getAttribute('aria-label'));
    assertEquals(
        `Use Chrome Autobrowse to complete ${title}`,
        autoBrowseButton.getAttribute('aria-label'));
    assertEquals(
        `More actions for ${title}`,
        item.$.moreActionsButton.getAttribute('aria-label'));
  });

  test(
      'adapts task card layout and reading flow across responsive widths',
      async () => {
        const module = await createLaunchpadWidget();
        const tasks: LaunchpadTaskData[] = [
          {
            id: '7',
            title: 'Book Grandview Complex apartment tour on Zillow',
            description: '2BR/2BA matches your saved filters, Fri 2:00 PM open',
            ctaLabel:
                'A very long localized call to action label that must truncate',
            canAutoBrowse: true,
          },
          {
            id: '8',
            title: 'Check in for your flight from LAX-OGG',
            description: 'Qatar Airways QR 572, confirmation ABJE48',
            ctaLabel:
                'Another long localized call to action label that truncates',
            canAutoBrowse: true,
          },
        ];
        module.tasks = tasks;
        await microtasksFinished();

        const items = Array.from(module.$.taskList.shadowRoot.querySelectorAll(
            'ntp-launchpad-task-item'));
        assertEquals(tasks.length, items.length);

        const initialAutoBrowseButtons = items.map(
            item => item.shadowRoot.querySelector<HTMLElement>(
                '#autoBrowseButton')!);
        const initialMoreButtons = items.map(item => item.$.moreActionsButton);

        // Wide NTP width (728px): horizontal flex layout with 180px CTA cap.
        module.style.width = '728px';
        const wideCtaWidths: number[] = [];
        for (let i = 0; i < items.length; i++) {
          const item = items[i]!;
          const autoBrowseButton = initialAutoBrowseButtons[i]!;
          const cardStyle = getComputedStyle(item.$.taskCard);
          assertEquals('flex', cardStyle.display);
          assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
          assertEquals(
              'normal',
              getComputedStyle(item.$.taskActions)
                  .getPropertyValue('reading-flow'));
          assertEquals('0', getComputedStyle(autoBrowseButton).order);
          const wideCardRect = item.$.taskCard.getBoundingClientRect();
          const wideAutoBrowseRect = autoBrowseButton.getBoundingClientRect();
          const wideCtaRect = item.$.ctaButton.getBoundingClientRect();
          const wideMoreRect = item.$.moreActionsButton.getBoundingClientRect();
          assertTrue(wideAutoBrowseRect.right <= wideCtaRect.left + 1);
          assertTrue(wideMoreRect.left >= wideCtaRect.right - 1);
          assertTrue(wideMoreRect.right <= wideCardRect.right + 1);
          wideCtaWidths.push(wideCtaRect.width);
        }

        // 2-column widths including lower boundary (608px, 460px): horizontal
        // flex layout with tighter 140px CTA cap than 728px wide.
        for (const width of ['608px', '460px']) {
          module.style.width = width;
          for (let i = 0; i < items.length; i++) {
            const item = items[i]!;
            const autoBrowseButton = initialAutoBrowseButtons[i]!;
            const cardStyle = getComputedStyle(item.$.taskCard);
            assertEquals('flex', cardStyle.display);
            assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
            assertEquals(
                'normal',
                getComputedStyle(item.$.taskActions)
                    .getPropertyValue('reading-flow'));
            assertEquals('0', getComputedStyle(autoBrowseButton).order);
            const twoColCardRect = item.$.taskCard.getBoundingClientRect();
            const twoColAutoBrowseRect =
                autoBrowseButton.getBoundingClientRect();
            const twoColCtaRect = item.$.ctaButton.getBoundingClientRect();
            const twoColMoreRect =
                item.$.moreActionsButton.getBoundingClientRect();
            assertTrue(twoColAutoBrowseRect.right <= twoColCtaRect.left + 1);
            assertLT(twoColCtaRect.width, wideCtaWidths[i]!);
            assertTrue(twoColMoreRect.right <= twoColCardRect.right + 1);
          }
        }

        // 1-column widths including upper boundary (459px, medium 360px,
        // narrow 312px): stacked grid with reading-flow matching visual order.
        for (const width of ['459px', '360px', '312px']) {
          module.style.width = width;
          for (let i = 0; i < items.length; i++) {
            const item = items[i]!;
            const autoBrowseButton = initialAutoBrowseButtons[i]!;
            const cardStyle = getComputedStyle(item.$.taskCard);
            assertEquals('grid', cardStyle.display);
            assertEquals(
                'grid-rows', cardStyle.getPropertyValue('reading-flow'));
            assertEquals(
                'flex-visual',
                getComputedStyle(item.$.taskActions)
                    .getPropertyValue('reading-flow'));
            assertEquals('1', getComputedStyle(autoBrowseButton).order);
            const cardRect = item.$.taskCard.getBoundingClientRect();
            const completeRect = item.$.completeButton.getBoundingClientRect();
            const titleRect = item.$.title.getBoundingClientRect();
            const ctaRect = item.$.ctaButton.getBoundingClientRect();
            const autoBrowseRect = autoBrowseButton.getBoundingClientRect();
            const moreRect = item.$.moreActionsButton.getBoundingClientRect();

            assertTrue(moreRect.top < titleRect.top);
            assertTrue(moreRect.left >= completeRect.right - 1);
            assertTrue(titleRect.top >= completeRect.bottom - 1);
            assertTrue(ctaRect.top >= titleRect.bottom - 1);
            assertTrue(ctaRect.right <= autoBrowseRect.left + 1);
            assertTrue(autoBrowseRect.right <= cardRect.right + 1);
            assertTrue(moreRect.right <= cardRect.right + 1);
          }
        }

        // Expanding back above the compact threshold restores flex layout while
        // keeping the same button elements mounted.
        module.style.width = '728px';
        for (let i = 0; i < items.length; i++) {
          const item = items[i]!;
          assertEquals(
              initialAutoBrowseButtons[i],
              item.shadowRoot.querySelector('#autoBrowseButton'));
          assertEquals(initialMoreButtons[i], item.$.moreActionsButton);
          const cardStyle = getComputedStyle(item.$.taskCard);
          assertEquals('flex', cardStyle.display);
          assertEquals('normal', cardStyle.getPropertyValue('reading-flow'));
          assertEquals(
              '0', getComputedStyle(initialAutoBrowseButtons[i]!).order);
        }
      });

  test('clicking the disable button fires a disable module event', async () => {
    const module = await createLaunchpadWidget();

    const whenFired = eventToPromise('disable-module', module);
    const disableButton =
        module.$.moduleHeader.shadowRoot.querySelector<HTMLElement>('#disable');
    assertTrue(!!disableButton);
    disableButton.click();

    const event: DisableModuleEvent = await whenFired;
    assertEquals(
        loadTimeData.getStringF(
            'disableModuleToastMessage',
            loadTimeData.getString('modulesLaunchpadTitle')),
        event.detail.message);
  });

  test('registers descriptor in module registry', async () => {
    const module =
        await ModuleRegistry.getInstance().initializeModuleById('launchpad', 0);
    assertTrue(!!module);
    assertEquals(launchpadDescriptor, module.descriptor);
    assertEquals(1, module.elements.length);
  });
});
