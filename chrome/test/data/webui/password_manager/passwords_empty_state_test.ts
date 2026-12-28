// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome://password-manager/password_manager.js';

import type {PasswordsEmptyStateElement} from 'chrome://password-manager/password_manager.js';
import {assertEquals, assertTrue} from 'chrome://webui-test/chai_assert.js';
import {eventToPromise, isVisible, microtasksFinished} from 'chrome://webui-test/test_util.js';

suite('PasswordsEmptyStateTest', function() {
  let emptyState: PasswordsEmptyStateElement;

  setup(async function() {
    document.body.replaceChildren();
    emptyState = document.createElement('passwords-empty-state');
    document.body.appendChild(emptyState);
    await microtasksFinished();
  });

  test('renders illustration, copy, value props, and actions', function() {
    assertTrue(isVisible(emptyState.shadowRoot.querySelector('#illustration')));
    const use = emptyState.shadowRoot.querySelector('svg#illustration use');
    // <if expr="_google_chrome">
    assertEquals(
        './images/passwords_empty_state.svg#EXPORT_passwordsEmptyState',
        use?.getAttribute('href'));
    // </if>
    // <if expr="not _google_chrome">
    assertEquals(
        './images/passwords_empty_state_non_branded.svg' +
            '#EXPORT_passwordsEmptyState',
        use?.getAttribute('href'));
    // </if>

    const title = emptyState.shadowRoot.querySelector('#title');
    assertTrue(!!title);
    assertTrue(isVisible(title));
    assertTrue(title.textContent.includes('&'));
    assertTrue(isVisible(emptyState.shadowRoot.querySelector('#subtitle')));

    const expectedIcons = ['passwords-icon:encrypted', 'cr:devices'];
    const valueProps = emptyState.shadowRoot.querySelectorAll('#valueProps li');
    assertEquals(expectedIcons.length, valueProps.length);
    expectedIcons.forEach((icon, index) => {
      assertTrue(isVisible(valueProps[index]!));
      const crIcon = valueProps[index]!.querySelector('cr-icon');
      assertEquals(icon, crIcon?.icon);
      assertTrue(!!crIcon?.shadowRoot.querySelector('svg'));
    });

    assertTrue(isVisible(emptyState.$.addPasswordButton));
    assertTrue(isVisible(emptyState.$.importPasswordsButton));
  });

  test(
      'clicking add password button fires add-password-click',
      async function() {
        const addPasswordPromise =
            eventToPromise('add-password-click', emptyState);
        emptyState.$.addPasswordButton.click();
        await addPasswordPromise;
      });

  test(
      'clicking import passwords button fires import-passwords-click',
      async function() {
        const importPasswordsPromise =
            eventToPromise('import-passwords-click', emptyState);
        emptyState.$.importPasswordsButton.click();
        await importPasswordsPromise;
      });
});
