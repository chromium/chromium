// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, DriveModuleElement, WidgetSignInPromptElement} from 'chrome://new-tab-page/lazy_load.js';
import {driveModuleDescriptor, FileProxy} from 'chrome://new-tab-page/lazy_load.js';
import {$$, DriveSuggestionHandlerRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {fakeMetricsPrivate} from 'chrome://webui-test/metrics_test_support.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

suite('DriveModuleV2', () => {
  let handler: TestMock<DriveSuggestionHandlerRemote>;
  const iconUrl = 'https://example.com/application/vnd.google-apps.spreadsheet';

  suiteSetup(() => {
    loadTimeData.overrideValues({
      showDriveModuleSeeMoreLink: true,
      modulesDriveSeeMoreAcc: 'See more in Google Drive',
      modulesDriveOpenDrive: 'Open Drive',
    });
  });

  setup(() => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    loadTimeData.overrideValues({
      isSignedIn: true,
      widgetPlatformEnabled: false,
    });
    handler = installMock(DriveSuggestionHandlerRemote, FileProxy.setHandler);
  });

  test(
      'setting files via handler populates `ntp-file-suggestion`', async () => {
        const data = {
          files: [
            {
              justificationText: 'Edited last week',
              title: 'Foo',
              id: '123',
              iconUrl: iconUrl,
              itemUrl: 'https://foo.com',
            },
            {
              justificationText: 'Edited yesterday',
              title: 'Bar',
              id: '132',
              iconUrl: iconUrl,
              itemUrl: 'https://bar.com',
            },
            {
              justificationText: 'Created today',
              title: 'Baz',
              id: '213',
              iconUrl: iconUrl,
              itemUrl: 'https://baz.com',
            },
            {
              justificationText: 'Created yesterday',
              title: 'Qux',
              id: '231',
              iconUrl: iconUrl,
              itemUrl: 'https://qux.com',
            },
            {
              justificationText: 'Edited last week',
              title: 'FooBar',
              id: '312',
              iconUrl: iconUrl,
              itemUrl: 'https://foo.com',
            },
            {
              justificationText: 'Edited yesterday',
              title: 'BazQux',
              id: '321',
              iconUrl: iconUrl,
              itemUrl: 'https://bar.com',
            },
          ],
        };
        handler.setPromiseResolveFor('getFiles', data);

        const module =
            await driveModuleDescriptor.initialize(0) as DriveModuleElement;
        assertTrue(!!module);
        document.body.append(module);
        await handler.whenCalled('getFiles');
        await microtasksFinished();
        const fileSuggestion = module.$.fileSuggestion;
        const items =
            Array.from(fileSuggestion.shadowRoot.querySelectorAll('.file'));

        assertEquals(6, items.length);
      });

  test('module does not render if there are no files', async () => {
    handler.setPromiseResolveFor('getFiles', {files: []});

    const module = await driveModuleDescriptor.initialize(0);
    await handler.whenCalled('getFiles');
    assertFalse(!!module);
  });

  test('clicking the info button opens the ntp info dialog box', async () => {
    // Arrange.
    const data = {
      files: [
        {
          justificationText: 'Edited yesterday',
          title: 'Abc',
          id: '012',
          iconUrl: iconUrl,
          itemUrl: 'https://abc.com',
        },
      ],
    };
    handler.setPromiseResolveFor('getFiles', data);
    const driveModule =
        await driveModuleDescriptor.initialize(0) as DriveModuleElement;
    assertTrue(!!driveModule);
    document.body.append(driveModule);
    await microtasksFinished();
    assertFalse(!!$$(driveModule, 'ntp-info-dialog'));

    // Act.
    const infoButton =
        driveModule.$.moduleHeader.shadowRoot.querySelector<HTMLElement>(
            '#info');
    assertTrue(!!infoButton);
    infoButton.click();
    await microtasksFinished();

    // Assert.
    assertTrue(!!$$(driveModule, 'ntp-info-dialog'));
  });

  test(
      'clicking the disable button sets the correct toast message',
      async () => {
        // Arrange.
        const data = {
          files: [
            {
              justificationText: 'Edited yesterday',
              title: 'Abc',
              id: '012',
              iconUrl: iconUrl,
              itemUrl: 'https://abc.com',
            },
          ],
        };
        handler.setPromiseResolveFor('getFiles', data);
        const driveModule =
            await driveModuleDescriptor.initialize(0) as DriveModuleElement;
        document.body.append(driveModule);
        await microtasksFinished();

        // Act.
        const whenFired = eventToPromise('disable-module', driveModule);
        const disableButton =
            driveModule.$.moduleHeader.shadowRoot.querySelector<HTMLElement>(
                '#disable');
        assertTrue(!!disableButton);
        disableButton.click();

        // Assert.
        const event: DisableModuleEvent = await whenFired;
        assertEquals(
            'You won\'t see Google Drive on this page again',
            event.detail.message);
      });

  test('clicking file records correct metrics', async () => {
    const metrics = fakeMetricsPrivate();

    // Arrange.
    const data = {
      files: [
        {
          justificationText: 'Edited yesterday',
          title: 'Abc',
          id: '012',
          iconUrl: iconUrl,
          itemUrl: 'https://abc.com',
        },
      ],
    };
    handler.setPromiseResolveFor('getFiles', data);
    const driveModule =
        await driveModuleDescriptor.initialize(0) as DriveModuleElement;
    assertTrue(!!driveModule);
    document.body.append(driveModule);
    await microtasksFinished();

    // Act.
    const fileSuggestion = driveModule.$.fileSuggestion;
    const file = $$<HTMLElement>(fileSuggestion, '.file');
    assertTrue(!!file);
    file.addEventListener('click', e => e.preventDefault(), {once: true});
    file.click();
    await microtasksFinished();

    // Assert.
    assertEquals(1, metrics.count('NewTabPage.Drive.FileClick'));
    assertEquals(1, metrics.count('NewTabPage.Drive.FileClick', 0));
  });

  test('see more link is gated by showDriveModuleSeeMoreLink', async () => {
    loadTimeData.overrideValues({showDriveModuleSeeMoreLink: false});
    const data = {
      files: [
        {
          justificationText: 'Edited yesterday',
          title: 'Abc',
          id: '012',
          iconUrl: iconUrl,
          itemUrl: 'https://abc.com',
        },
      ],
    };
    handler.setPromiseResolveFor('getFiles', data);
    const driveModule =
        await driveModuleDescriptor.initialize(0) as DriveModuleElement;
    assertTrue(!!driveModule);
    document.body.append(driveModule);
    await microtasksFinished();

    const fileSuggestion = driveModule.$.fileSuggestion;
    assertEquals('', fileSuggestion.seeMoreUrl);
    assertFalse(
        !!fileSuggestion.shadowRoot.querySelector('#seeMoreButtonContainer'));
  });

  test('see more link has correct aria-label', async () => {
    loadTimeData.overrideValues({showDriveModuleSeeMoreLink: true});
    const data = {
      files: [
        {
          justificationText: 'Edited yesterday',
          title: 'Abc',
          id: '012',
          iconUrl: iconUrl,
          itemUrl: 'https://abc.com',
        },
      ],
    };
    handler.setPromiseResolveFor('getFiles', data);
    const driveModule =
        await driveModuleDescriptor.initialize(0) as DriveModuleElement;
    assertTrue(!!driveModule);
    document.body.append(driveModule);
    await microtasksFinished();

    const fileSuggestion = driveModule.$.fileSuggestion;
    const seeMoreButton =
        fileSuggestion.shadowRoot.querySelector('#seeMoreButtonContainer a');
    assertTrue(!!seeMoreButton);
    assertEquals(
        'See more in Google Drive', seeMoreButton.getAttribute('aria-label'));
  });

  test(
      'module renders zero state when widget platform is enabled and no files',
      async () => {
        loadTimeData.overrideValues({widgetPlatformEnabled: true});
        handler.setPromiseResolveFor('getFiles', {files: []});

        const module =
            await driveModuleDescriptor.initialize(0) as DriveModuleElement;
        assertTrue(!!module);
        document.body.append(module);
        await handler.whenCalled('getFiles');
        await microtasksFinished();

        assertTrue(isVisible(module.$.moduleHeader));

        const fileSuggestion = module.$.fileSuggestion;
        assertEquals(
            'https://drive-thirdparty.googleusercontent.com/32/type/' +
                'application/vnd.google-apps.document',
            fileSuggestion.zeroStateIconUrl);
        assertFalse(!!fileSuggestion.shadowRoot.querySelector('a.file-row'));
        assertTrue(
            isVisible(fileSuggestion.shadowRoot.querySelector('#zeroState')));

        const openDrive =
            fileSuggestion.shadowRoot.querySelector<HTMLAnchorElement>(
                '#seeMoreButtonContainer a');
        assertTrue(isVisible(openDrive));
        assertEquals(
            'https://drive.google.com', openDrive!.getAttribute('href'));
        assertEquals('Open Drive', openDrive!.textContent.trim());
      });

  test(
      'passes Open Drive footer to file suggestion when widget platform ' +
          'is enabled',
      async () => {
        loadTimeData.overrideValues({
          widgetPlatformEnabled: true,
          showDriveModuleSeeMoreLink: false,
        });
        handler.setPromiseResolveFor('getFiles', {
          files: [
            {
              justificationText: 'Edited yesterday',
              title: 'Abc',
              id: '012',
              iconUrl: iconUrl,
              itemUrl: 'https://abc.com',
            },
          ],
        });

        const module =
            await driveModuleDescriptor.initialize(0) as DriveModuleElement;
        assertTrue(!!module);
        document.body.append(module);
        await microtasksFinished();

        const fileSuggestion = module.$.fileSuggestion;
        assertEquals('https://drive.google.com', fileSuggestion.seeMoreUrl);
        assertEquals('Open Drive', fileSuggestion.seeMoreText);
        assertEquals(
            'See more in Google Drive', fileSuggestion.seeMoreAriaLabel);

        const link = fileSuggestion.shadowRoot.querySelector<HTMLElement>(
            '#seeMoreButtonContainer a');
        assertTrue(isVisible(link));
        assertEquals('Open Drive', link!.textContent.trim());
      });

  test(
      'shows sign-in prompt when signed out under widget platform',
      async () => {
        loadTimeData.overrideValues({
          isSignedIn: false,
          widgetPlatformEnabled: true,
          widgetSignInButton: 'Sign in',
          modulesDriveSignInHeading: 'Sign in to see your files',
          modulesDriveSignInDescription:
              'Files you open or that are shared with you show up here.',
        });

        const module =
            await driveModuleDescriptor.initialize(0) as DriveModuleElement;
        assertTrue(!!module);
        document.body.append(module);
        await microtasksFinished();

        assertEquals(0, handler.getCallCount('getFiles'));
        const fileShadow = module.$.fileSuggestion.shadowRoot;
        const prompt = fileShadow.querySelector<WidgetSignInPromptElement>(
            '#signInPrompt');
        assertTrue(isVisible(prompt));
        assertEquals('modules:description', prompt!.icon);
        assertEquals('Sign in to see your files', prompt!.heading);
        assertEquals(
            'Files you open or that are shared with you show up here.',
            prompt!.description);
        assertFalse(!!fileShadow.querySelector('#zeroState'));
        assertFalse(!!fileShadow.querySelector('a.file-row'));
        assertFalse(!!fileShadow.querySelector('#seeMoreButtonContainer'));
      });
});
