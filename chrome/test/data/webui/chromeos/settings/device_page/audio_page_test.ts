// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://os-settings/lazy_load.js';

import type {SettingsAudioElement} from 'chrome://os-settings/lazy_load.js';
import {AudioAndCaptionsPageBrowserProxyImpl} from 'chrome://os-settings/lazy_load.js';
import type {SettingsToggleButtonElement} from 'chrome://os-settings/os_settings.js';
import {CrToggleElement, DevicePageBrowserProxyImpl, Router, routes} from 'chrome://os-settings/os_settings.js';
import {strictQuery} from 'chrome://resources/ash/common/typescript_utils/strict_query.js';
import {assert} from 'chrome://resources/js/assert.js';
import {loadTimeData} from 'chrome://resources/js/load_time_data.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {flushTasks} from 'chrome://webui-test/chromeos/polymer_test_util.js';
import {isVisible} from 'chrome://webui-test/test_util.js';

import {TestAudioAndCaptionsPageBrowserProxy} from './test_audio_and_captions_page_browser_proxy.js';
import {TestDevicePageBrowserProxy} from './test_device_page_browser_proxy.js';

const fakeNotPresentBatteryStatus = {
  present: false,
  charging: false,
  calculating: false,
  percent: 100,
  statusText: '',
};

const fakePresentBatteryStatus = {
  present: true,
  charging: false,
  calculating: false,
  percent: 50,
  statusText: '5 hours left',
};

suite('<settings-audio>', () => {
  let page: SettingsAudioElement;
  let audioAndCaptionsPageBrowserProxy: TestAudioAndCaptionsPageBrowserProxy;
  let devicePageBrowserProxy: TestDevicePageBrowserProxy;

  function getFakePrefs() {
    return {
      ash: {
        low_battery_sound: {
          enabled: {
            key: 'ash.low_battery_sound.enabled',
            type: chrome.settingsPrivate.PrefType.BOOLEAN,
            value: true,
          },
        },
        charging_sounds: {
          enabled: {
            key: 'ash.charging_sounds.enabled',
            type: chrome.settingsPrivate.PrefType.BOOLEAN,
            value: false,
          },
        },
        audio_focus_enforcement_enabled: {
          key: 'ash.audio_focus_enforcement_enabled',
          type: chrome.settingsPrivate.PrefType.BOOLEAN,
          value: true,
        },
      },
    };
  }

  async function initPage(isBatteryStatusPresent: boolean) {
    devicePageBrowserProxy.setBatteryStatus(
        isBatteryStatusPresent ? fakePresentBatteryStatus :
                                 fakeNotPresentBatteryStatus);

    page = document.createElement('settings-audio');
    page.set('prefs', getFakePrefs());
    document.body.appendChild(page);
    await flushTasks();
    assertEquals(1, devicePageBrowserProxy.getCallCount('updatePowerStatus'));
  }

  setup(() => {
    // Enable the audio focus setting flag for testing.
    loadTimeData.overrideValues({
      enableAudioFocusSetting: true,
    });
    // Set up test browser proxies.
    audioAndCaptionsPageBrowserProxy =
        new TestAudioAndCaptionsPageBrowserProxy();
    AudioAndCaptionsPageBrowserProxyImpl.setInstanceForTesting(
        audioAndCaptionsPageBrowserProxy);

    devicePageBrowserProxy = new TestDevicePageBrowserProxy();
    DevicePageBrowserProxyImpl.setInstanceForTesting(devicePageBrowserProxy);

    Router.getInstance().navigateTo(routes.AUDIO);
  });

  teardown(() => {
    page.remove();
    Router.getInstance().resetRouteForTesting();
  });

  suite('battery status is present', () => {
    setup(async () => {
      await initPage(/*isBatteryStatusPresent=*/ true);
    });

    test(
        'low battery sound toggle button should reflect pref value', () => {
          const lowBatterySoundToggle =
              page.shadowRoot!.querySelector<SettingsToggleButtonElement>(
                  '#lowBatterySoundToggle');
          assert(lowBatterySoundToggle);
          assertTrue(isVisible(lowBatterySoundToggle));

          assertTrue(lowBatterySoundToggle.checked);
          assertTrue(
              page.getPref<boolean>('ash.low_battery_sound.enabled').value);

          lowBatterySoundToggle.click();
          assertFalse(lowBatterySoundToggle.checked);
          assertFalse(
              page.getPref<boolean>('ash.low_battery_sound.enabled').value);
        });

    test(
        'charging sounds toggle button should reflect pref value', () => {
          const chargingSoundsToggle =
              page.shadowRoot!.querySelector<SettingsToggleButtonElement>(
                  '#chargingSoundsToggle');
          assert(chargingSoundsToggle);
          assertTrue(isVisible(chargingSoundsToggle));

          assertFalse(chargingSoundsToggle.checked);
          assertFalse(
              page.getPref<boolean>('ash.charging_sounds.enabled').value);

          chargingSoundsToggle.click();
          assertTrue(chargingSoundsToggle.checked);
          assertTrue(
              page.getPref<boolean>('ash.charging_sounds.enabled').value);
        });

    test(
        'clicking on the device startup sound toggle or row updates the state',
        () => {
          const deviceStartupSoundToggle = strictQuery(
              '#deviceStartupSoundToggle', page.shadowRoot, CrToggleElement);
          assertTrue(isVisible(deviceStartupSoundToggle));
          assertFalse(deviceStartupSoundToggle.checked);

          deviceStartupSoundToggle.click();
          assertTrue(deviceStartupSoundToggle.checked);

          deviceStartupSoundToggle.click();
          assertFalse(deviceStartupSoundToggle.checked);

          const deviceStartupSoundToggleRow = strictQuery(
              '#deviceSoundsSection > .settings-box', page.shadowRoot,
              HTMLDivElement);

          // Clicking on the row should toggle the checkbox.
          deviceStartupSoundToggleRow.click();
          assertTrue(deviceStartupSoundToggle.checked);

          deviceStartupSoundToggleRow.click();
          assertFalse(deviceStartupSoundToggle.checked);
        });

    test(
        'audio focus enforcement toggle button should reflect pref value',
        () => {
          // Get the audio focus enforcement toggle button.
          const audioFocusEnforcementToggle =
              page.shadowRoot!.querySelector<SettingsToggleButtonElement>(
                  '#audioFocusEnforcementToggle');
          assert(audioFocusEnforcementToggle);
          assertTrue(isVisible(audioFocusEnforcementToggle));

          // Verify the toggle is checked by default and matches the pref value.
          assertTrue(audioFocusEnforcementToggle.checked);
          assertTrue(
              page.getPref<boolean>('ash.audio_focus_enforcement_enabled')
                  .value);

          // Click the toggle and verify it is unchecked and updates the pref
          // value.
          audioFocusEnforcementToggle.click();
          assertFalse(audioFocusEnforcementToggle.checked);
          assertFalse(
              page.getPref<boolean>('ash.audio_focus_enforcement_enabled')
                  .value);
        });
  });

  suite('battery status is not present', () => {
    setup(async () => {
      await initPage(/*isBatteryStatusPresent=*/ false);
    });

    test(
        'charging sounds toggle and low battery sound are not visible', () => {
          const chargingSoundsToggle =
              page.shadowRoot!.querySelector<SettingsToggleButtonElement>(
                  '#chargingSoundsToggle');
          assertFalse(isVisible(chargingSoundsToggle));

          const lowBatterySoundToggle =
              page.shadowRoot!.querySelector<SettingsToggleButtonElement>(
                  '#lowBatterySoundToggle');
          assertFalse(isVisible(lowBatterySoundToggle));
        });
  });
});
