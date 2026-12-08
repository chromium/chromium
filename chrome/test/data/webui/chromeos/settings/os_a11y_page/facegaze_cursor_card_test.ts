// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://os-settings/lazy_load.js';

import type {FaceGazeCursorCardElement} from 'chrome://os-settings/lazy_load.js';
import type {CrButtonElement, SettingsPrefsElement, SettingsSliderElement, SettingsToggleButtonElement} from 'chrome://os-settings/os_settings.js';
import {CrSettingsPrefs, Router, routes} from 'chrome://os-settings/os_settings.js';
import {assert} from 'chrome://resources/js/assert.js';
import {pressAndReleaseKeyOn} from 'chrome://resources/polymer/v3_0/iron-test-helpers/mock-interactions.js';
import {flush} from 'chrome://resources/polymer/v3_0/polymer/polymer_bundled.min.js';
import {assertEquals, assertFalse, assertNull, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {flushTasks} from 'chrome://webui-test/chromeos/polymer_test_util.js';
import {isVisible} from 'chrome://webui-test/test_util.js';

import {clearBody} from '../utils.js';

const DEFAULT_CURSOR_SPEED = 10;
const DEFAULT_PRECISION_CLICK_SPEED_FACTOR = 50;
const DEFAULT_VELOCITY_THRESHOLD = 9;

// Note that cursor speed doesn't follow a linear scale, so this value will not
// always be correct. However, this value will work for the cases we've written
// in this file. See the `cursorSpeedTicks` member for all possible cursor speed
// values.
const CURSOR_SPEED_STEP = 1;

suite('<facegaze-cursor-card>', () => {
  let faceGazeCursorCard: FaceGazeCursorCardElement;
  let prefElement: SettingsPrefsElement;

  async function initPage() {
    prefElement = document.createElement('settings-prefs');
    document.body.appendChild(prefElement);

    await CrSettingsPrefs.initialized;
    faceGazeCursorCard = document.createElement('facegaze-cursor-card');
    faceGazeCursorCard.prefs = prefElement.prefs!;
    document.body.appendChild(faceGazeCursorCard);
    flush();
  }

  async function pressArrowOnSlider(
      sliderElement: SettingsSliderElement, isRight: boolean) {
    const slider = sliderElement.shadowRoot!.querySelector('cr-slider');
    assert(slider);
    if (isRight) {
      pressAndReleaseKeyOn(
          /*target=*/ slider, /*keyCode=*/ 39, /*modifiers=*/[],
          /*key=*/ 'ArrowRight');
    } else {
      pressAndReleaseKeyOn(
          /*target=*/ slider, /*keyCode=*/ 37, /*modifiers=*/[],
          /*key=*/ 'ArrowLeft');
    }
    await flushTasks();
  }

  function getResetAlert(): HTMLSpanElement|null {
    return faceGazeCursorCard.shadowRoot!.querySelector<HTMLSpanElement>(
        '#cursorSettingsResetAlert');
  }

  setup(() => {
    clearBody();
    Router.getInstance().navigateTo(routes.MANAGE_FACEGAZE_SETTINGS);
  });

  teardown(() => {
    faceGazeCursorCard.remove();
    prefElement.remove();
    Router.getInstance().resetRouteForTesting();
  });

  test('cursor control enabled button syncs to pref', async () => {
    await initPage();



    assertTrue(
        faceGazeCursorCard
            .getPref<boolean>(
                'settings.a11y.face_gaze.cursor_control_enabled_sentinel')
            .value);

    const button = faceGazeCursorCard.shadowRoot!
                       .querySelector<SettingsToggleButtonElement>(
                           '#faceGazeCursorControlEnabledButton');
    assert(button);
    assertTrue(isVisible(button));
    assertTrue(button.checked);

    button.click();
    flush();

    assertFalse(button.checked);
    assertFalse(
        faceGazeCursorCard
            .getPref<boolean>(
                'settings.a11y.face_gaze.cursor_control_enabled_sentinel')
            .value);
  });

  test(
      'adjust cursor speed separately toggle shows and hides sliders',
      async () => {
        await initPage();



        assertFalse(faceGazeCursorCard
                        .getPref<boolean>(
                            'settings.a11y.face_gaze.adjust_speed_separately')
                        .value);

        const adjustSpeedsSeparatelyButton =
            faceGazeCursorCard.shadowRoot!
                .querySelector<SettingsToggleButtonElement>(
                    '#faceGazeCursorAdjustSeparatelyButton');
        assert(adjustSpeedsSeparatelyButton);
        assertTrue(isVisible(adjustSpeedsSeparatelyButton));
        assertFalse(adjustSpeedsSeparatelyButton.checked);

        const combinedSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#combinedSpeedSlider');
        assert(combinedSlider);
        assertTrue(isVisible(combinedSlider));
        // Has default value.
        assertEquals(combinedSlider.pref.value, DEFAULT_CURSOR_SPEED);

        // Speed adjustments also have default values.
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_up')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_down')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_left')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_right')
                .value,
            DEFAULT_CURSOR_SPEED);

        // Other sliders are hidden.
        let speedUpSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedUpSlider');
        assertNull(speedUpSlider);
        let speedDownSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedDownSlider');
        assertNull(speedDownSlider);
        let speedLeftSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedLeftSlider');
        assertNull(speedLeftSlider);
        let speedRightSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedRightSlider');
        assertNull(speedRightSlider);

        // Clicking the button hides the combined slider and shows the others.
        adjustSpeedsSeparatelyButton.click();
        flush();

        assertTrue(adjustSpeedsSeparatelyButton.checked);
        assertTrue(faceGazeCursorCard
                       .getPref<boolean>(
                           'settings.a11y.face_gaze.adjust_speed_separately')
                       .value);

        // Now the combined slider is hidden.
        assertFalse(isVisible(combinedSlider));

        // The individual sliders are all shown and have the default value.
        speedUpSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedUpSlider');
        assert(speedUpSlider);
        assertTrue(isVisible(speedUpSlider));
        assertEquals(speedUpSlider.pref.value, DEFAULT_CURSOR_SPEED);

        speedDownSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedDownSlider');
        assert(speedDownSlider);
        assertTrue(isVisible(speedDownSlider));
        assertEquals(speedDownSlider.pref.value, DEFAULT_CURSOR_SPEED);

        speedLeftSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedLeftSlider');
        assert(speedLeftSlider);
        assertTrue(isVisible(speedLeftSlider));
        assertEquals(speedLeftSlider.pref.value, DEFAULT_CURSOR_SPEED);

        speedRightSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedRightSlider');
        assert(speedRightSlider);
        assertTrue(isVisible(speedRightSlider));
        assertEquals(speedRightSlider.pref.value, DEFAULT_CURSOR_SPEED);
      });

  test('adjusting combined cursor speed adjusts all directions', async () => {
    await initPage();



    const combinedSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#combinedSpeedSlider');
    assert(combinedSlider);
    assertTrue(isVisible(combinedSlider));
    assertEquals(combinedSlider.pref.value, DEFAULT_CURSOR_SPEED);

    // Speed prefs have default value.
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_up')
            .value,
        DEFAULT_CURSOR_SPEED);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value,
        DEFAULT_CURSOR_SPEED);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_left')
            .value,
        DEFAULT_CURSOR_SPEED);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_right')
            .value,
        DEFAULT_CURSOR_SPEED);

    let value = DEFAULT_CURSOR_SPEED;
    // Adjust all of the individual prefs.
    await pressArrowOnSlider(combinedSlider, /*isRight=*/ true);

    value += CURSOR_SPEED_STEP;
    assertEquals(value, combinedSlider.pref.value);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_up')
            .value,
        value);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value,
        value);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_left')
            .value,
        value);
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_right')
            .value,
        value);

    // Showing the individual sliders shows they've taken on the value of
    // the combined slider.
    const adjustSpeedsSeparatelyButton =
        faceGazeCursorCard.shadowRoot!
            .querySelector<SettingsToggleButtonElement>(
                '#faceGazeCursorAdjustSeparatelyButton');
    assert(adjustSpeedsSeparatelyButton);
    adjustSpeedsSeparatelyButton.click();
    flush();

    // The individual sliders are all shown and have the updated value.
    const speedUpSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedUpSlider');
    assert(speedUpSlider);
    assertTrue(isVisible(speedUpSlider));
    assertEquals(speedUpSlider.pref.value, value);

    const speedDownSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedDownSlider');
    assert(speedDownSlider);
    assertTrue(isVisible(speedDownSlider));
    assertEquals(speedDownSlider.pref.value, value);

    const speedLeftSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedLeftSlider');
    assert(speedLeftSlider);
    assertTrue(isVisible(speedLeftSlider));
    assertEquals(speedLeftSlider.pref.value, value);

    const speedRightSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedRightSlider');
    assert(speedRightSlider);
    assertTrue(isVisible(speedRightSlider));
    assertEquals(speedRightSlider.pref.value, value);
  });

  test(
      'adjusting cursor speeds separately allows independent adjustments',
      async () => {
        await initPage();



        const adjustSpeedsSeparatelyButton =
            faceGazeCursorCard.shadowRoot!
                .querySelector<SettingsToggleButtonElement>(
                    '#faceGazeCursorAdjustSeparatelyButton');
        assert(adjustSpeedsSeparatelyButton);
        adjustSpeedsSeparatelyButton.click();
        flush();

        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_up')
                .value,
            DEFAULT_CURSOR_SPEED);
        const speedUpSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedUpSlider');
        assert(speedUpSlider);
        assertTrue(isVisible(speedUpSlider));
        assertEquals(speedUpSlider.pref.value, DEFAULT_CURSOR_SPEED);
        await pressArrowOnSlider(speedUpSlider, /*isRight=*/ true);
        assertEquals(
            speedUpSlider.pref.value, DEFAULT_CURSOR_SPEED + CURSOR_SPEED_STEP);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_up')
                .value,
            DEFAULT_CURSOR_SPEED + CURSOR_SPEED_STEP);

        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_down')
                .value,
            DEFAULT_CURSOR_SPEED);
        const speedDownSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedDownSlider');
        assert(speedDownSlider);
        assertTrue(isVisible(speedDownSlider));
        assertEquals(speedDownSlider.pref.value, DEFAULT_CURSOR_SPEED);
        await pressArrowOnSlider(speedDownSlider, /*isRight=*/ false);
        await pressArrowOnSlider(speedDownSlider, /*isRight=*/ false);
        assertEquals(
            speedDownSlider.pref.value,
            DEFAULT_CURSOR_SPEED - (CURSOR_SPEED_STEP * 2));
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_down')
                .value,
            DEFAULT_CURSOR_SPEED - (CURSOR_SPEED_STEP * 2));

        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_left')
                .value,
            DEFAULT_CURSOR_SPEED);
        const speedLeftSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedLeftSlider');
        assert(speedLeftSlider);
        assertTrue(isVisible(speedLeftSlider));
        assertEquals(speedLeftSlider.pref.value, DEFAULT_CURSOR_SPEED);
        await pressArrowOnSlider(speedLeftSlider, /*isRight=*/ false);
        assertEquals(
            speedLeftSlider.pref.value,
            DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_left')
                .value,
            DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);

        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_right')
                .value,
            DEFAULT_CURSOR_SPEED);
        const speedRightSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#speedRightSlider');
        assert(speedRightSlider);
        assertTrue(isVisible(speedRightSlider));
        assertEquals(speedRightSlider.pref.value, DEFAULT_CURSOR_SPEED);
        await pressArrowOnSlider(speedRightSlider, /*isRight=*/ false);
        assertEquals(
            speedRightSlider.pref.value,
            DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_right')
                .value,
            DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);

        // Turning off "adjust separately" resets to defaults.
        adjustSpeedsSeparatelyButton.click();
        flush();

        const combinedSlider =
            faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
                '#combinedSpeedSlider');
        assert(combinedSlider);
        assertTrue(isVisible(combinedSlider));
        assertEquals(combinedSlider.pref.value, DEFAULT_CURSOR_SPEED);

        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_up')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_down')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_left')
                .value,
            DEFAULT_CURSOR_SPEED);
        assertEquals(
            faceGazeCursorCard
                .getPref('settings.a11y.face_gaze.cursor_speed_right')
                .value,
            DEFAULT_CURSOR_SPEED);
      });

  test('reset alert updates appropriately', async () => {
    await initPage();

    const button =
        faceGazeCursorCard.shadowRoot!.querySelector<CrButtonElement>(
            '#cursorResetButton');
    assertTrue(!!button);
    assertFalse(button.disabled);

    let alert = getResetAlert();
    assertFalse(!!alert);

    button.click();
    flush();

    alert = getResetAlert();
    assertTrue(!!alert);
    assertEquals(alert.innerText, 'Cursor settings reset');

    button.focus();
    flush();

    alert = getResetAlert();
    assertFalse(!!alert);
  });

  test('reset button resets to defaults', async () => {
    await initPage();



    // Change the adjust speeds separately value.
    const adjustSpeedsSeparatelyButton =
        faceGazeCursorCard.shadowRoot!
            .querySelector<SettingsToggleButtonElement>(
                '#faceGazeCursorAdjustSeparatelyButton');
    assert(adjustSpeedsSeparatelyButton);
    adjustSpeedsSeparatelyButton.click();
    flush();
    assertTrue(
        faceGazeCursorCard
            .getPref<boolean>('settings.a11y.face_gaze.adjust_speed_separately')
            .value);

    // The individual sliders are all shown, change their values.
    const speedUpSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedUpSlider');
    assert(speedUpSlider);
    assertTrue(isVisible(speedUpSlider));
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value,
        DEFAULT_CURSOR_SPEED);
    pressArrowOnSlider(speedUpSlider, /*isRight=*/ true);
    flush();
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_up')
            .value,
        DEFAULT_CURSOR_SPEED + CURSOR_SPEED_STEP);

    const speedDownSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedDownSlider');
    assert(speedDownSlider);
    assertTrue(isVisible(speedDownSlider));
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value,
        DEFAULT_CURSOR_SPEED);
    pressArrowOnSlider(speedDownSlider, /*isRight=*/ false);
    flush();
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value,
        DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);

    const speedLeftSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedLeftSlider');
    assert(speedLeftSlider);
    assertTrue(isVisible(speedLeftSlider));
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_left')
            .value,
        DEFAULT_CURSOR_SPEED);
    pressArrowOnSlider(speedLeftSlider, /*isRight=*/ true);
    flush();
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_left')
            .value,
        DEFAULT_CURSOR_SPEED + CURSOR_SPEED_STEP);

    const speedRightSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#speedRightSlider');
    assert(speedRightSlider);
    assertTrue(isVisible(speedRightSlider));
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_right')
            .value,
        DEFAULT_CURSOR_SPEED);
    pressArrowOnSlider(speedRightSlider, /*isRight=*/ false);
    flush();
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_right')
            .value,
        DEFAULT_CURSOR_SPEED - CURSOR_SPEED_STEP);


    const velocityThresholdSlider =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#velocityThresholdSlider');
    assert(velocityThresholdSlider);
    assertTrue(isVisible(velocityThresholdSlider));
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.velocity_threshold')
            .value,
        DEFAULT_VELOCITY_THRESHOLD);
    pressArrowOnSlider(velocityThresholdSlider, /*isRight=*/ false);
    flush();
    assertEquals(
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.velocity_threshold')
            .value,
        DEFAULT_VELOCITY_THRESHOLD - 1);

    const accelerationButton =
        faceGazeCursorCard.shadowRoot!
            .querySelector<SettingsToggleButtonElement>('#accelerationButton');
    assert(accelerationButton);
    assertTrue(isVisible(accelerationButton));
    accelerationButton.click();
    flush();
    assertFalse(
        faceGazeCursorCard
            .getPref<boolean>('settings.a11y.face_gaze.cursor_use_acceleration')
            .value);

    const precisionClickToggle =
        faceGazeCursorCard.shadowRoot!
            .querySelector<SettingsToggleButtonElement>(
                '#faceGazePrecisionClickButton');
    assert(precisionClickToggle);
    assertTrue(isVisible(precisionClickToggle));
    assertFalse(precisionClickToggle.checked);
    assertFalse(faceGazeCursorCard
                    .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                    .value);
    precisionClickToggle.click();
    flush();
    assertTrue(precisionClickToggle.checked);
    assertTrue(faceGazeCursorCard
                   .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                   .value);

    // Now, reset everything.
    const resetButton =
        faceGazeCursorCard.shadowRoot!.querySelector<CrButtonElement>(
            '#cursorResetButton');
    assert(resetButton);
    assertTrue(isVisible(resetButton));
    resetButton.click();
    flush();

    assertFalse(
        faceGazeCursorCard
            .getPref<boolean>('settings.a11y.face_gaze.adjust_speed_separately')
            .value);
    assertEquals(
        DEFAULT_VELOCITY_THRESHOLD,
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.velocity_threshold')
            .value);
    assertTrue(
        faceGazeCursorCard
            .getPref<boolean>('settings.a11y.face_gaze.cursor_use_acceleration')
            .value);
    assertEquals(
        DEFAULT_CURSOR_SPEED,
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_up')
            .value);
    assertEquals(
        DEFAULT_CURSOR_SPEED,
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_down')
            .value);
    assertEquals(
        DEFAULT_CURSOR_SPEED,
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_left')
            .value);
    assertEquals(
        DEFAULT_CURSOR_SPEED,
        faceGazeCursorCard.getPref('settings.a11y.face_gaze.cursor_speed_right')
            .value);
    assertFalse(faceGazeCursorCard
                    .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                    .value);
    assertEquals(
        DEFAULT_PRECISION_CLICK_SPEED_FACTOR,
        faceGazeCursorCard
            .getPref('settings.a11y.face_gaze.precision_click_speed_factor')
            .value);
  });

  test('precision click toggle shows and hides dropdown', async () => {
    await initPage();

    // Verify default values.
    assertFalse(faceGazeCursorCard
                    .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                    .value);
    assertEquals(
        50,
        faceGazeCursorCard
            .getPref('settings.a11y.face_gaze.precision_click_speed_factor')
            .value);

    // Toggle should be off by default.
    const precisionClickToggle =
        faceGazeCursorCard.shadowRoot!
            .querySelector<SettingsToggleButtonElement>(
                '#faceGazePrecisionClickButton');
    assert(precisionClickToggle);
    assertTrue(isVisible(precisionClickToggle));
    assertFalse(precisionClickToggle.checked);

    // Dropdown should be hidden by default.
    let precisionClickDropDown =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#precisionClickSpeedFactorsDropdown');
    assertNull(precisionClickDropDown);

    precisionClickToggle.click();
    flush();

    assertTrue(precisionClickToggle.checked);
    assertTrue(faceGazeCursorCard
                   .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                   .value);

    // After enabling the toggle, the dropdown is shown and has the default
    // value.
    precisionClickDropDown =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#precisionClickSpeedFactorsDropdown');
    assert(precisionClickDropDown);
    assertTrue(isVisible(precisionClickDropDown));
    assertEquals(50, precisionClickDropDown.pref.value);

    precisionClickToggle.click();
    flush();

    assertFalse(precisionClickToggle.checked);
    assertFalse(faceGazeCursorCard
                    .getPref<boolean>('settings.a11y.face_gaze.precision_click')
                    .value);

    // Dropdown should be hidden again.
    precisionClickDropDown =
        faceGazeCursorCard.shadowRoot!.querySelector<SettingsSliderElement>(
            '#precisionClickSpeedFactorsDropdown');
    assertNull(precisionClickDropDown);
  });
});
