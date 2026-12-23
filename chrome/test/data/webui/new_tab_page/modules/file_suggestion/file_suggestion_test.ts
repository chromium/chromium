// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {FileSuggestionElement} from 'chrome://new-tab-page/lazy_load.js';
import {FileAction} from 'chrome://new-tab-page/lazy_load.js';
import type {File} from 'chrome://new-tab-page/new_tab_page.js';
import {RecommendationType, TimeBucket} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrAutoImgElement} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertNear, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('FileSuggestion', () => {
  let fileSuggestion: FileSuggestionElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      widgetPlatformEnabled: false,
      modulesDriveYesterday: 'Yesterday',
      modulesDriveEarlierThisWeek: 'Earlier this week',
      modulesDriveLastWeek: 'Last week',
      modulesDriveEarlierThisMonth: 'Earlier this month',
      modulesDriveEarlier: 'Earlier',
      modulesFilesZeroStateTitle: 'No files yet',
      modulesFilesZeroStateText:
          'Files you open or that are shared with you show up here.',
    });
    fileSuggestion = document.createElement('ntp-file-suggestion');
    document.body.appendChild(fileSuggestion);
  });

  function createFiles(
      numFiles: number, fileType: RecommendationType|null): File[] {
    const files: File[] = [];
    for (let i = 1; i < numFiles + 1; i++) {
      files.push({
        justificationText: `Edited ${i} days ago`,
        title: `${i} title`,
        id: `${i} id`,
        iconUrl: `https://example.com/application/vnd.google-apps.${i}`,
        itemUrl: 'https://${i}.com',
        recommendationType: fileType,
        timeBucket: TimeBucket.kToday,
        hasMention: false,
      });
    }
    return files;
  }

  test('files render correctly', async () => {
    const numFiles = 2;
    fileSuggestion.files = createFiles(numFiles, /*fileType=*/ null);
    await microtasksFinished();

    const files =
        fileSuggestion.shadowRoot.querySelectorAll<HTMLElement>('.file');
    assertEquals(numFiles, files.length);

    const file1 = files[0];
    assertTrue(!!file1);
    assertTrue(isVisible(file1));
    const img1 = file1.querySelector<CrAutoImgElement>('.file-icon');
    assertTrue(!!img1);
    assertEquals(
        'https://example.com/application/vnd.google-apps.1', img1.autoSrc);
    const title1 = file1.querySelector<HTMLElement>('.file-title');
    assertTrue(!!title1);
    assertEquals('1 title', title1.textContent);
    const description1 = file1.querySelector<HTMLElement>('.file-description');
    assertTrue(!!description1);
    assertEquals('Edited 1 days ago', description1.textContent);

    const file2 = files[1];
    assertTrue(!!file2);
    assertTrue(isVisible(file2));
    const img2 = file2.querySelector<CrAutoImgElement>('.file-icon');
    assertTrue(!!img2);
    assertEquals(
        'https://example.com/application/vnd.google-apps.2', img2.autoSrc);
    const title2 = file2.querySelector<HTMLElement>('.file-title');
    assertTrue(!!title2);
    assertEquals('2 title', title2.textContent);
    const description2 = file2.querySelector<HTMLElement>('.file-description');
    assertTrue(!!description2);
    assertEquals('Edited 2 days ago', description2.textContent);
  });

  test(
      'clicking file dispatches `usage` event and records metric', async () => {
        const numFiles = 3;
        const moduleName = 'Foo';
        const metrics = fakeMetricsPrivate();
        fileSuggestion.moduleName = moduleName;
        fileSuggestion.files = createFiles(numFiles, /*fileType=*/ null);
        await microtasksFinished();

        let files =
            fileSuggestion.shadowRoot.querySelectorAll<HTMLElement>('.file');
        const clickIndex = 1;
        assertTrue(!!files[clickIndex]);
        let usagePromise = eventToPromise('usage', fileSuggestion);

        files[clickIndex].addEventListener(
            'click', e => e.preventDefault(), {once: true});
        files[clickIndex].click();
        let usageEvent: Event = await usagePromise;
        assertTrue(!!usageEvent);
        await microtasksFinished();

        assertEquals(1, metrics.count(`NewTabPage.${moduleName}.FileClick`));
        assertEquals(
            1, metrics.count(`NewTabPage.${moduleName}.FileClick`, clickIndex));
        assertEquals(
            1,
            metrics.count(
                `NewTabPage.${moduleName}.UserAction`,
                FileAction.FILE_SUGGESTION_CLICKED));

        // Test that files with non-null `recommendationType` get a histogram
        // emission for the type.
        fileSuggestion.files =
            createFiles(numFiles, /*fileType=*/ RecommendationType.kTrending);
        await microtasksFinished();
        files =
            fileSuggestion.shadowRoot.querySelectorAll<HTMLElement>('.file');
        assertTrue(!!files[clickIndex]);
        usagePromise = eventToPromise('usage', fileSuggestion);
        files[clickIndex].addEventListener(
            'click', e => e.preventDefault(), {once: true});
        files[clickIndex].click();
        usageEvent = await usagePromise;
        assertTrue(!!usageEvent);
        await microtasksFinished();
        assertEquals(
            1,
            metrics.count(
                `NewTabPage.${moduleName}.RecommendationTypeClick`,
                RecommendationType.kTrending));
        assertEquals(
            2,
            metrics.count(
                `NewTabPage.${moduleName}.UserAction`,
                FileAction.FILE_SUGGESTION_CLICKED));
      });

  test(
      'zero state renders centered empty state when widget platform enabled',
      async () => {
        const metrics = fakeMetricsPrivate();
        fileSuggestion.files = [];
        await microtasksFinished();
        assertFalse(!!fileSuggestion.shadowRoot.querySelector('#zeroState'));

        const container = document.createElement('div');
        container.style.display = 'flex';
        container.style.flexDirection = 'column';
        container.style.width = '280px';
        container.style.height = '296px';
        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        document.body.appendChild(container);
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        fileSuggestion = document.createElement('ntp-file-suggestion');
        fileSuggestion.moduleName = 'Drive';
        fileSuggestion.files = [];
        container.appendChild(fileSuggestion);
        await microtasksFinished();

        assertFalse(!!fileSuggestion.shadowRoot.querySelector('a.file-row'));

        const filesList =
            fileSuggestion.shadowRoot.querySelector<HTMLElement>('#filesList');
        assertTrue(!!filesList);

        const zeroState =
            fileSuggestion.shadowRoot.querySelector<HTMLElement>('#zeroState');
        assertTrue(!!zeroState);
        assertTrue(isVisible(zeroState));
        assertEquals('DIV', zeroState.tagName);
        assertFalse(!!zeroState.querySelector('a'));
        assertFalse(!!zeroState.querySelector('.hover-layer'));

        const iconContainer =
            zeroState.querySelector<HTMLElement>('#zeroStateIconContainer');
        assertTrue(!!iconContainer);

        const iconBackground =
            iconContainer.querySelector('#zeroStateIconBackground');
        assertTrue(!!iconBackground);
        assertEquals('modules:cookie', iconBackground.getAttribute('icon'));

        const icon = iconContainer.querySelector('#zeroStateIcon');
        assertTrue(!!icon);
        assertEquals('modules:description', icon.getAttribute('icon'));

        const heading =
            zeroState.querySelector<HTMLElement>('#zeroStateHeading');
        assertTrue(!!heading);
        assertEquals('No files yet', heading.textContent.trim());

        const description =
            zeroState.querySelector<HTMLElement>('#zeroStateDescription');
        assertTrue(!!description);
        assertEquals(
            'Files you open or that are shared with you show up here.',
            description.textContent.trim());
        assertEquals('normal', getComputedStyle(description).whiteSpace);

        const filesListRect = filesList.getBoundingClientRect();
        const zeroStateRect = zeroState.getBoundingClientRect();
        const iconRect = iconContainer.getBoundingClientRect();
        const descriptionRect = description.getBoundingClientRect();
        assertNear(filesListRect.height, zeroStateRect.height, 1);
        assertNear(
            (zeroStateRect.left + zeroStateRect.right) / 2,
            (iconRect.left + iconRect.right) / 2, 1);
        assertNear(
            (zeroStateRect.top + zeroStateRect.bottom) / 2,
            (iconRect.top + descriptionRect.bottom) / 2, 1);

        let usageFired = false;
        fileSuggestion.addEventListener('usage', () => {
          usageFired = true;
        });
        zeroState.click();
        await microtasksFinished();
        assertFalse(usageFired);
        assertEquals(0, metrics.count('NewTabPage.Drive.FileClick'));
        assertEquals(0, metrics.count('NewTabPage.Drive.UserAction'));

        // Populating files replaces the zero state with file links.
        fileSuggestion.files = createFiles(1, /*fileType=*/ null);
        await microtasksFinished();
        assertFalse(!!fileSuggestion.shadowRoot.querySelector('#zeroState'));
        assertEquals(
            1, fileSuggestion.shadowRoot.querySelectorAll('a.file-row').length);
      });

  test(
      'see more button renders and dispatches usage event when clicked',
      async () => {
        const metrics = fakeMetricsPrivate();
        fileSuggestion.moduleName = 'Drive';
        fileSuggestion.files = createFiles(1, null);
        await microtasksFinished();

        assertFalse(!!fileSuggestion.shadowRoot.querySelector(
            '#seeMoreButtonContainer'));

        fileSuggestion.seeMoreUrl = 'https://drive.google.com';
        fileSuggestion.seeMoreText = 'See more';
        await microtasksFinished();

        const seeMoreContainer =
            fileSuggestion.shadowRoot.querySelector('#seeMoreButtonContainer');
        assertTrue(!!seeMoreContainer);

        const link = seeMoreContainer.querySelector<HTMLElement>('a');
        assertTrue(!!link);
        assertEquals('https://drive.google.com', link.getAttribute('href'));

        const usagePromise = eventToPromise('usage', fileSuggestion);
        link.addEventListener('click', e => e.preventDefault(), {once: true});
        link.click();
        const usageEvent: Event = await usagePromise;
        assertTrue(!!usageEvent);
        assertEquals(
            1,
            metrics.count(
                'NewTabPage.Drive.UserAction', FileAction.SEE_MORE_CLICKED));
      });

  suite('WidgetPlatform', () => {
    function createWidgetFile(
        index: number, overrides: Partial<File> = {}): File {
      return {
        id: `id-${index}`,
        title: `File ${index}`,
        justificationText: `You opened ${index}`,
        iconUrl: 'https://example.com/application/vnd.google-apps.spreadsheet',
        itemUrl: `https://example.com/${index}`,
        recommendationType: null,
        timeBucket: TimeBucket.kToday,
        hasMention: false,
        ...overrides,
      };
    }

    setup(() => {
      document.body.innerHTML = window.trustedTypes!.emptyHTML;
      loadTimeData.overrideValues({widgetPlatformEnabled: true});
      fileSuggestion = document.createElement('ntp-file-suggestion');
      fileSuggestion.moduleName = 'Drive';
      document.body.appendChild(fileSuggestion);
    });

    test(
        'renders first row as tinted hero card, time-bucket sections, ' +
            'mention highlight, and footer link',
        async () => {
          fileSuggestion.files = [
            createWidgetFile(0, {
              title: '2027 Budget',
              justificationText: 'Pete K. left 2 comments',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.spreadsheet',
              timeBucket: TimeBucket.kToday,
            }),
            createWidgetFile(1, {
              title: 'Earlier Doc',
              justificationText: 'Sam commented',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.document',
              timeBucket: TimeBucket.kEarlier,
            }),
            createWidgetFile(2, {
              title: 'Leads Demo',
              justificationText: 'Lynn mentioned you',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.presentation',
              timeBucket: TimeBucket.kToday,
              hasMention: true,
            }),
            createWidgetFile(3, {
              title: 'Yesterday Deck',
              justificationText: 'Edited yesterday',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.presentation',
              timeBucket: TimeBucket.kYesterday,
            }),
            createWidgetFile(4, {
              title: 'Earlier This Week Doc',
              justificationText: 'Opened Mon',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.document',
              timeBucket: TimeBucket.kEarlierThisWeek,
            }),
            createWidgetFile(5, {
              title: 'Q4 Planning Notes',
              justificationText: 'Ana commented',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.document',
              timeBucket: TimeBucket.kLastWeek,
            }),
            createWidgetFile(6, {
              title: 'Earlier This Month Sheet',
              justificationText: 'Opened Jan 5',
              iconUrl:
                  'https://example.com/application/vnd.google-apps.spreadsheet',
              timeBucket: TimeBucket.kEarlierThisMonth,
            }),
          ];
          fileSuggestion.seeMoreUrl = 'https://drive.google.com';
          fileSuggestion.seeMoreText = 'Open Drive';
          fileSuggestion.seeMoreAriaLabel = 'See more in Google Drive';
          await microtasksFinished();

          assertTrue(fileSuggestion.hasAttribute('widget-platform-enabled'));
          const headers = Array.from(
              fileSuggestion.shadowRoot.querySelectorAll('.section-header'),
              el => el.textContent.trim());
          assertEquals(5, headers.length);
          assertEquals('Yesterday', headers[0]);
          assertEquals('Earlier this week', headers[1]);
          assertEquals('Last week', headers[2]);
          assertEquals('Earlier this month', headers[3]);
          assertEquals('Earlier', headers[4]);

          const rows = Array.from(
              fileSuggestion.shadowRoot.querySelectorAll<HTMLElement>(
                  '.widget-file'));
          assertEquals(7, rows.length);
          // First row is styled as the 60px tinted hero card.
          assertEquals('sheet', rows[0]!.dataset['fileType']);
          assertNear(60, parseFloat(getComputedStyle(rows[0]!).height), 1);
          assertEquals(
              '2027 Budget',
              rows[0]!.querySelector('.widget-file-title')!.textContent.trim());
          assertEquals(
              'Pete K. left 2 comments',
              rows[0]!.querySelector(
                          '.widget-file-description')!.textContent.trim());
          // Today group preserves ML rank order and keeps mention highlighted.
          assertEquals('slide', rows[1]!.dataset['fileType']);
          assertNear(36, parseFloat(getComputedStyle(rows[1]!).height), 1);
          assertEquals(
              'Leads Demo',
              rows[1]!.querySelector('.widget-file-title')!.textContent.trim());
          assertTrue(
              rows[1]!.querySelector('.widget-file-description')!.classList
                  .contains('mention'));
          // Remaining buckets stay 36px compact rows in chronological bucket
          // order.
          assertEquals(
              'Yesterday Deck',
              rows[2]!.querySelector('.widget-file-title')!.textContent.trim());
          assertEquals(
              'Earlier This Week Doc',
              rows[3]!.querySelector('.widget-file-title')!.textContent.trim());
          assertEquals('doc', rows[4]!.dataset['fileType']);
          assertNear(36, parseFloat(getComputedStyle(rows[4]!).height), 1);
          assertEquals(
              'Q4 Planning Notes',
              rows[4]!.querySelector('.widget-file-title')!.textContent.trim());
          assertFalse(
              rows[4]!.querySelector('.widget-file-description')!.classList
                  .contains('mention'));
          assertEquals(
              'Earlier This Month Sheet',
              rows[5]!.querySelector('.widget-file-title')!.textContent.trim());
          assertNear(36, parseFloat(getComputedStyle(rows[6]!).height), 1);
          assertEquals(
              'Earlier Doc',
              rows[6]!.querySelector('.widget-file-title')!.textContent.trim());

          const link = fileSuggestion.shadowRoot.querySelector<HTMLElement>(
              '#seeMoreButtonContainer a');
          assertTrue(!!link);
          assertTrue(isVisible(link));
          assertEquals('https://drive.google.com', link.getAttribute('href'));
          assertEquals('Open Drive', link.textContent.trim());
          assertFalse(!!link.querySelector('#hoverContainer'));
        });

    // ResizeObserver callbacks run after a frame's rAF callbacks and the
    // element coalesces them into the next frame, so wait for two frames.
    async function waitForResize() {
      await new Promise(resolve => requestAnimationFrame(resolve));
      await new Promise(resolve => requestAnimationFrame(resolve));
      await microtasksFinished();
    }

    test(
        'limits visible files to what fits at smaller heights without ' +
            'orphaned section headers',
        async () => {
          const container = document.createElement('div');
          container.style.display = 'flex';
          container.style.flexDirection = 'column';
          container.style.width = '576px';
          // Reserve room for action row (32px) + ~232px list (fits 1 hero + 4
          // recent = 218px, not enough for "Last week" header + row at 282px).
          container.style.height = '264px';
          document.body.innerHTML = window.trustedTypes!.emptyHTML;
          document.body.appendChild(container);

          fileSuggestion = document.createElement('ntp-file-suggestion');
          fileSuggestion.moduleName = 'Drive';
          fileSuggestion.seeMoreUrl = 'https://drive.google.com';
          fileSuggestion.seeMoreText = 'Open Drive';
          fileSuggestion.files = [
            // 5 today (1 hero = 60px + 8px gap + 4 rows = 150px => 218px)
            ...Array.from(
                {length: 5},
                (_, i) => {
                  return createWidgetFile(i, {
                    timeBucket: TimeBucket.kToday,
                  });
                }),
            // 8 last week
            ...Array.from(
                {length: 8},
                (_, i) => {
                  return createWidgetFile(i + 5, {
                    timeBucket: TimeBucket.kLastWeek,
                  });
                }),
            // 7 earlier this month (20 total)
            ...Array.from(
                {length: 7},
                (_, i) => {
                  return createWidgetFile(
                      i + 13, {timeBucket: TimeBucket.kEarlierThisMonth});
                }),
          ];
          container.appendChild(fileSuggestion);
          await microtasksFinished();
          await waitForResize();

          const oneRowFiles = fileSuggestion.shadowRoot
                                  .querySelectorAll('.file-row:not([hidden])')
                                  .length;
          assertTrue(oneRowFiles >= 1 && oneRowFiles <= 5);
          assertEquals(
              0,
              fileSuggestion.shadowRoot
                  .querySelectorAll(
                      '.section-group:not([hidden]) .section-header')
                  .length);

          // Grow to 3-row height where all 20 files + both headers fit.
          container.style.height = '1040px';
          await waitForResize();

          assertEquals(
              20,
              fileSuggestion.shadowRoot
                  .querySelectorAll('.file-row:not([hidden])')
                  .length);
          assertEquals(
              2,
              fileSuggestion.shadowRoot
                  .querySelectorAll(
                      '.section-group:not([hidden]) .section-header')
                  .length);

          // Disconnect and reconnect (e.g., drag-and-drop reorder or Undo) and
          // verify ResizeObserver is re-attached for subsequent resizes.
          fileSuggestion.remove();
          container.appendChild(fileSuggestion);
          await microtasksFinished();

          container.style.height = '264px';
          await waitForResize();

          const shrunkFiles = fileSuggestion.shadowRoot
                                  .querySelectorAll('.file-row:not([hidden])')
                                  .length;
          assertTrue(shrunkFiles >= 1 && shrunkFiles <= 5);
          assertEquals(
              0,
              fileSuggestion.shadowRoot
                  .querySelectorAll(
                      '.section-group:not([hidden]) .section-header')
                  .length);
        });

    test('sets file type for pdf and fallback icon urls', async () => {
      fileSuggestion.files = [
        createWidgetFile(0, {iconUrl: 'https://example.com/application/pdf'}),
      ];
      await microtasksFinished();
      assertEquals(
          'pdf',
          fileSuggestion.shadowRoot.querySelector<HTMLElement>(
                                       '.widget-file')!.dataset['fileType']);

      fileSuggestion.files = [
        createWidgetFile(0, {iconUrl: 'https://example.com/unknown.png'}),
      ];
      await microtasksFinished();
      assertEquals(
          'other',
          fileSuggestion.shadowRoot.querySelector<HTMLElement>(
                                       '.widget-file')!.dataset['fileType']);
    });

    test(
        'clicking widget row and footer link records metrics and usage',
        async () => {
          const metrics = fakeMetricsPrivate();
          fileSuggestion.files = [
            createWidgetFile(0, {
              recommendationType: RecommendationType.kShared,
              timeBucket: TimeBucket.kToday,
            }),
            createWidgetFile(1, {timeBucket: TimeBucket.kEarlierThisMonth}),
            createWidgetFile(2, {timeBucket: TimeBucket.kLastWeek}),
          ];
          fileSuggestion.seeMoreUrl = 'https://drive.google.com';
          fileSuggestion.seeMoreText = 'Open Drive';
          await microtasksFinished();

          const rows = fileSuggestion.shadowRoot.querySelectorAll<HTMLElement>(
              '.widget-file');
          assertEquals(3, rows.length);
          rows[0]!.addEventListener(
              'click', e => e.preventDefault(), {once: true});
          let usagePromise = eventToPromise('usage', fileSuggestion);
          rows[0]!.click();
          await usagePromise;

          assertEquals(1, metrics.count('NewTabPage.Drive.FileClick'));
          assertEquals(1, metrics.count('NewTabPage.Drive.FileClick', 0));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Drive.RecommendationTypeClick',
                  RecommendationType.kShared));
          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Drive.UserAction',
                  FileAction.FILE_SUGGESTION_CLICKED));

          // Click the Last week row (original index 2).
          rows[1]!.addEventListener(
              'click', e => e.preventDefault(), {once: true});
          usagePromise = eventToPromise('usage', fileSuggestion);
          rows[1]!.click();
          await usagePromise;

          assertEquals(2, metrics.count('NewTabPage.Drive.FileClick'));
          assertEquals(1, metrics.count('NewTabPage.Drive.FileClick', 2));
          assertEquals(
              2,
              metrics.count(
                  'NewTabPage.Drive.UserAction',
                  FileAction.FILE_SUGGESTION_CLICKED));

          const link = fileSuggestion.shadowRoot.querySelector<HTMLElement>(
              '#seeMoreButtonContainer a');
          assertTrue(!!link);
          link.addEventListener('click', e => e.preventDefault(), {once: true});
          usagePromise = eventToPromise('usage', fileSuggestion);
          link.click();
          await usagePromise;

          assertEquals(
              1,
              metrics.count(
                  'NewTabPage.Drive.UserAction', FileAction.SEE_MORE_CLICKED));
        });
  });
});
