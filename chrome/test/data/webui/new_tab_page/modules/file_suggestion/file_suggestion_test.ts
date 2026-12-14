// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {FileSuggestionElement} from 'chrome://new-tab-page/lazy_load.js';
import {FileAction} from 'chrome://new-tab-page/lazy_load.js';
import type {File} from 'chrome://new-tab-page/new_tab_page.js';
import {RecommendationType, TimeBucket} from 'chrome://new-tab-page/new_tab_page.js';
import type {CrAutoImgElement} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('FileSuggestion', () => {
  let fileSuggestion: FileSuggestionElement;

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      widgetPlatformEnabled: false,
      modulesFilesZeroStateTitle: 'No files yet',
      modulesFilesZeroStateText:
          'Files you open or that are shared with you show up here',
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
        timeBucket: TimeBucket.kRecent,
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
      'zero state renders non-linking file row when widget platform enabled',
      async () => {
        const metrics = fakeMetricsPrivate();
        fileSuggestion.files = [];
        await microtasksFinished();
        assertFalse(!!fileSuggestion.shadowRoot.querySelector('#zeroState'));

        document.body.innerHTML = window.trustedTypes!.emptyHTML;
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        fileSuggestion = document.createElement('ntp-file-suggestion');
        fileSuggestion.moduleName = 'Drive';
        fileSuggestion.zeroStateIconUrl =
            'https://example.com/application/vnd.google-apps.document';
        fileSuggestion.files = [];
        document.body.appendChild(fileSuggestion);
        await microtasksFinished();

        assertFalse(!!fileSuggestion.shadowRoot.querySelector('a.file'));

        const row =
            fileSuggestion.shadowRoot.querySelector<HTMLElement>('#zeroState');
        assertTrue(!!row);
        assertTrue(isVisible(row));
        assertEquals('DIV', row.tagName);
        assertTrue(row.classList.contains('file'));
        assertFalse(!!row.querySelector('a'));
        assertFalse(!!row.querySelector('#hover-layer'));

        const img = row.querySelector<CrAutoImgElement>('.file-icon');
        assertTrue(!!img);
        assertEquals(
            'https://example.com/application/vnd.google-apps.document',
            img.autoSrc);

        const title = row.querySelector<HTMLElement>('.file-title');
        assertTrue(!!title);
        assertEquals('No files yet', title.textContent.trim());

        const description = row.querySelector<HTMLElement>('.file-description');
        assertTrue(!!description);
        assertEquals(
            'Files you open or that are shared with you show up here',
            description.textContent.trim());

        let usageFired = false;
        fileSuggestion.addEventListener('usage', () => {
          usageFired = true;
        });
        row.click();
        await microtasksFinished();
        assertFalse(usageFired);
        assertEquals(0, metrics.count('NewTabPage.Drive.FileClick'));
        assertEquals(0, metrics.count('NewTabPage.Drive.UserAction'));

        // Populating files replaces the zero-state row with file links.
        fileSuggestion.files = createFiles(1, /*fileType=*/ null);
        await microtasksFinished();
        assertFalse(!!fileSuggestion.shadowRoot.querySelector('#zeroState'));
        assertEquals(
            1, fileSuggestion.shadowRoot.querySelectorAll('a.file').length);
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
});
