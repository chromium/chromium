// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import 'chrome/browser/resources/history/history.js';

import type {HistorySearchedLabelElement} from 'chrome/browser/resources/history/history.js';
import {assertEquals} from 'chrome/test/data/webui/chai_assert.js';
import {microtasksFinished} from 'chrome/test/data/webui/test_util.js';

suite('<history-searched-label> unit test', function() {
  let label: HistorySearchedLabelElement;

  setup(function() {
    document.body.innerHTML = window.trustedTypes!.emptyHTML;
    label = document.createElement('history-searched-label');
    document.body.appendChild(label);
  });

  test('matching query sets bold', async () => {
    assertEquals(0, document.querySelectorAll('b').length);
    // Note: When the page is reloaded with a search query, |searchTerm| will be
    // initialized before |title|. Keep this ordering as a regression test for
    // https://crbug.com/41435337.
    label.searchTerm = 'f';
    label.title = 'foo';
    await microtasksFinished();

    const boldItems = document.querySelectorAll('b');
    assertEquals(1, boldItems.length);
    assertEquals(label.searchTerm, boldItems[0]!.textContent);

    label.searchTerm = 'g';
    await microtasksFinished();
    assertEquals(0, document.querySelectorAll('b').length);
  });
});
