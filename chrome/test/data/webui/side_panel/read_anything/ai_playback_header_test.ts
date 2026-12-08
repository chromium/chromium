// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {CrIconButtonElement} from '//resources/cr_elements/cr_icon_button/cr_icon_button.js';
import {loadTimeData} from '//resources/js/load_time_data.js';
import type {AiPlaybackHeaderElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {AiFeedbackState, ToolbarEvent} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertFalse, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {eventToPromise, microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

suite('AiPlaybackHeader', () => {
  let header: AiPlaybackHeaderElement;

  setup(async () => {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    header = document.createElement('ai-playback-header');
    document.body.appendChild(header);
    await microtasksFinished();
  });

  test('renders decorative spark icon and title', () => {
    const icon = header.shadowRoot.querySelector('#icon');
    const title = header.shadowRoot.querySelector('#title');
    assertTrue(!!icon);
    assertEquals('read-anything-20:spark', icon.getAttribute('icon'));
    assertEquals('true', icon.getAttribute('aria-hidden'));
    assertTrue(!!title);
    assertTrue(!!title.textContent.trim());
  });

  test('hides when hidden attribute is set', async () => {
    assertEquals('flex', window.getComputedStyle(header).display);

    header.hidden = true;
    await microtasksFinished();
    assertEquals('none', window.getComputedStyle(header).display);
  });

  test('keeps title font fixed when host font styles change', () => {
    const title = header.shadowRoot.querySelector<HTMLElement>('#title');
    assertTrue(!!title);
    const initialSize = window.getComputedStyle(title).fontSize;
    const initialFamily = window.getComputedStyle(title).fontFamily;

    header.style.fontSize = '40px';
    header.style.fontFamily = 'Comic Neue';

    assertEquals(initialSize, window.getComputedStyle(title).fontSize);
    assertEquals(initialFamily, window.getComputedStyle(title).fontFamily);
  });

  test('renders accessible feedback controls and reflects state', async () => {
    const separator = header.shadowRoot.querySelector('.separator');
    assertTrue(!!separator);
    assertEquals('true', separator.getAttribute('aria-hidden'));

    const actions = header.shadowRoot.querySelector('#feedbackActions');
    assertTrue(!!actions);
    assertEquals('group', actions.getAttribute('role'));
    assertEquals('title', actions.getAttribute('aria-labelledby'));

    const thumbsUp =
        header.shadowRoot.querySelector<CrIconButtonElement>('#thumbsUp');
    const thumbsDown =
        header.shadowRoot.querySelector<CrIconButtonElement>('#thumbsDown');
    assertTrue(!!thumbsUp);
    assertTrue(!!thumbsDown);
    const usefulLabel = loadTimeData.getString('aiPlaybackFeedbackUseful');
    const notUsefulLabel =
        loadTimeData.getString('aiPlaybackFeedbackNotUseful');
    assertEquals(usefulLabel, thumbsUp.getAttribute('aria-label'));
    assertEquals(usefulLabel, thumbsUp.getAttribute('title'));
    assertEquals(notUsefulLabel, thumbsDown.getAttribute('aria-label'));
    assertEquals(notUsefulLabel, thumbsDown.getAttribute('title'));
    assertEquals('dialog', thumbsDown.getAttribute('aria-haspopup'));

    function assertFeedbackButtons(upSelected: boolean, downSelected: boolean) {
      assertEquals(
          upSelected ? 'cr:thumb-up-filled' : 'cr:thumb-up',
          thumbsUp!.ironIcon);
      assertEquals(
          downSelected ? 'cr:thumb-down-filled' : 'cr:thumb-down',
          thumbsDown!.ironIcon);
    }

    assertFeedbackButtons(false, false);

    header.feedbackState = AiFeedbackState.THUMBS_UP;
    await microtasksFinished();
    assertFeedbackButtons(true, false);

    header.feedbackState = AiFeedbackState.THUMBS_DOWN;
    await microtasksFinished();
    assertFeedbackButtons(false, true);

    header.feedbackState = AiFeedbackState.NONE;
    await microtasksFinished();
    assertFeedbackButtons(false, false);
  });

  test('fires click events for thumbs up and thumbs down', async () => {
    const thumbsUp =
        header.shadowRoot.querySelector<CrIconButtonElement>('#thumbsUp');
    const thumbsDown =
        header.shadowRoot.querySelector<CrIconButtonElement>('#thumbsDown');
    assertTrue(!!thumbsUp);
    assertTrue(!!thumbsDown);

    const whenUp = eventToPromise(ToolbarEvent.AI_THUMBS_UP, header);
    thumbsUp.click();
    await whenUp;

    const whenDown = eventToPromise(ToolbarEvent.AI_THUMBS_DOWN, header);
    thumbsDown.click();
    await whenDown;
  });

  test('omits feedback controls when feedback is disallowed', async () => {
    loadTimeData.overrideValues({aiPlaybackFeedbackAllowed: false});
    try {
      header.remove();
      header = document.createElement('ai-playback-header');
      document.body.appendChild(header);
      await microtasksFinished();

      assertTrue(!!header.shadowRoot.querySelector('#title'));
      assertFalse(!!header.shadowRoot.querySelector('.separator'));
      assertFalse(!!header.shadowRoot.querySelector('#feedbackActions'));
    } finally {
      loadTimeData.overrideValues({aiPlaybackFeedbackAllowed: true});
    }
  });
});
