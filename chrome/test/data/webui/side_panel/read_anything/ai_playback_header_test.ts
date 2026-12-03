// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';

import type {AiPlaybackHeaderElement} from 'chrome-untrusted://read-anything-side-panel.top-chrome/read_anything.js';
import {assertEquals, assertTrue} from 'chrome-untrusted://webui-test/chai_assert.js';
import {microtasksFinished} from 'chrome-untrusted://webui-test/test_util.js';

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
});
