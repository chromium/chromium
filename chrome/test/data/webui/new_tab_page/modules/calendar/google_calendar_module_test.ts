// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {DisableModuleEvent, GoogleCalendarModuleElement, WidgetSignInPromptElement} from 'chrome://new-tab-page/lazy_load.js';
import {googleCalendarDescriptor, GoogleCalendarProxyImpl} from 'chrome://new-tab-page/lazy_load.js';
import {$$, GoogleCalendarPageHandlerRemote} from 'chrome://new-tab-page/new_tab_page.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import type {TestMock} from 'chrome://webui-test/test_mock.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

import {installMock} from '../../test_support.js';

import {createEvents} from './test_support.js';

suite('NewTabPageModulesGoogleCalendarModuleTest', () => {
  let handler: TestMock<GoogleCalendarPageHandlerRemote>;
  let module: GoogleCalendarModuleElement;

  const disableToast = 'Google Calendar disabled';
  const title = 'Google Calendar';

  async function initializeModule(numEvents: number = 0) {
    handler.setPromiseResolveFor(
        'getEvents', {events: createEvents(numEvents)});
    module = await googleCalendarDescriptor.initialize(0) as
        GoogleCalendarModuleElement;
    document.body.append(module);
  }

  setup(() => {
    loadTimeData.overrideValues({
      isSignedIn: true,
      widgetPlatformEnabled: false,
      modulesGoogleCalendarTitle: title,
      modulesGoogleCalendarDisableToastMessage: disableToast,
    });
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    handler = installMock(GoogleCalendarPageHandlerRemote, mock => {
      GoogleCalendarProxyImpl.setInstance(new GoogleCalendarProxyImpl(mock));
    });
  });

  test('creates module', async () => {
    await initializeModule(1);
    assertTrue(!!module);

    // Assert.
    assertTrue(isVisible(module.$.moduleHeader));
    assertEquals(module.$.moduleHeader.headerText, title);
  });

  test('does not creates module if no data', async () => {
    await initializeModule(0);

    // Assert.
    assertEquals(module, null);
  });

  test(
      'creates module with zero state if no data when widget platform enabled',
      async () => {
        loadTimeData.overrideValues({
          widgetPlatformEnabled: true,
          modulesCalendarZeroStateTitle:
              'Meetings for today and tomorrow show up here',
          modulesCalendarZeroStateText:
              'Meetings for the next 7 days show up here',
        });
        await initializeModule(0);
        await microtasksFinished();

        assertTrue(!!module);
        assertEquals(0, module.$.calendar.events.length);
        assertTrue(isVisible(
            module.$.calendar.shadowRoot.querySelector('#zeroState')));
      });

  test(
      'clicking the disable button sets the correct toast message',
      async () => {
        await initializeModule(1);
        assertTrue(!!module);

        // Act.
        const whenFired = eventToPromise('disable-module', module);
        const disableButton =
            module.$.moduleHeader.shadowRoot.querySelector<HTMLElement>(
                '#disable');
        assertTrue(!!disableButton);
        disableButton.click();

        // Assert.
        const event: DisableModuleEvent = await whenFired;
        assertEquals(disableToast, event.detail.message);
      });

  test('Calendar element created and passed event data', async () => {
    await initializeModule(2);
    assertTrue(!!module);

    assertTrue(isVisible(module.$.calendar));
    assertEquals(module.$.calendar.events.length, 2);
  });

  test('displays module info', async () => {
    await initializeModule(1);
    assertTrue(!!module);
    assertFalse(!!$$(module, 'ntp-info-dialog'));

    // Act.
    ($$(module, 'ntp-module-header')!
     ).dispatchEvent(new Event('info-button-click'));
    await microtasksFinished();

    // Assert.
    assertTrue(!!$$(module, 'ntp-info-dialog'));
  });

  test(
      'shows sign-in prompt when signed out under widget platform',
      async () => {
        loadTimeData.overrideValues({
          isSignedIn: false,
          widgetPlatformEnabled: true,
          widgetSignInButton: 'Sign in',
          modulesCalendarSignInHeading: 'Sign in to see your meetings',
          modulesCalendarSignInDescription:
              'Today\'s meetings and what\'s next show up here.',
        });

        module = await googleCalendarDescriptor.initialize(0) as
            GoogleCalendarModuleElement;
        assertTrue(!!module);
        document.body.append(module);
        await microtasksFinished();

        assertEquals(0, handler.getCallCount('getEvents'));
        const calendarShadow = module.$.calendar.shadowRoot;
        const prompt = calendarShadow.querySelector<WidgetSignInPromptElement>(
            '#signInPrompt');
        assertTrue(isVisible(prompt));
        assertEquals('modules:calendar', prompt!.icon);
        assertEquals('Sign in to see your meetings', prompt!.heading);
        assertEquals(
            'Today\'s meetings and what\'s next show up here.',
            prompt!.description);
        assertFalse(!!calendarShadow.querySelector('#timeline'));
        assertFalse(!!calendarShadow.querySelector('#zeroState'));
        assertFalse(!!calendarShadow.querySelector('#seeMore'));
      });
});
