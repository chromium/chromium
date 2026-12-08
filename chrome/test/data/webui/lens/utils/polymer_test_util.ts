// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {afterNextRender, beforeNextRender, flush} from '//resources/polymer/v3_0/polymer/polymer_bundled.min.js';

/**
 * Converts beforeNextRender() API to promise-based.
 */
export function waitBeforeNextRender(element: HTMLElement): Promise<void> {
  return new Promise(resolve => {
    beforeNextRender(element, resolve);
  });
}

/**
 * Converts afterNextRender() API to promise-based.
 */
export function waitAfterNextRender(element: HTMLElement): Promise<void> {
  return new Promise(resolve => {
    afterNextRender(element, resolve);
  });
}

/*
 * Waits for queued up tasks to finish before proceeding. Inspired by:
 * https://github.com/Polymer/web-component-tester/blob/master/browser/environment/helpers.js#L97
 */
export function flushTasks(): Promise<void> {
  flush();
  // Promises have microtask timing, so we use setTimeout to explicitly force
  // a new task.
  return new Promise(function(resolve) {
    window.setTimeout(resolve, 1);
  });
}
