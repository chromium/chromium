// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {loadTimeData} from './i18n_setup.js';

/**
 * Specifies page visibility based on guest mode and platform.
 */
export interface PageVisibility {
  a11y: boolean;
  ai: boolean;
  appearance: boolean;
  bookmarksBar: boolean;
  defaultBrowser: boolean;
  downloads: boolean;
  extensions: boolean;
  general: boolean;
  home: boolean;
  homeButton: boolean;
  hoverCard: boolean;
  languages: boolean;
  onStartup: boolean;
  pageZoom: boolean;
  people: boolean;
  performance: boolean;
  privacy: boolean;
  reset: boolean;
  safetyHub: boolean;
  searchPrediction: boolean;
  setTheme: boolean;
  system: boolean;
  yourSavedInfo: boolean;
}

function createAll(visible: boolean): PageVisibility {
  return {
    a11y: visible,
    ai: visible,
    appearance: visible,
    bookmarksBar: visible,
    defaultBrowser: visible,
    downloads: visible,
    extensions: visible,
    general: visible,
    home: visible,
    homeButton: visible,
    hoverCard: visible,
    languages: visible,
    onStartup: visible,
    pageZoom: visible,
    people: visible,
    performance: visible,
    privacy: visible,
    reset: visible,
    safetyHub: visible,
    searchPrediction: visible,
    setTheme: visible,
    system: visible,
    yourSavedInfo: visible,
  };
}

function createPageVisibility(): PageVisibility {
  if (!loadTimeData.getBoolean('isGuest')) {
    return createAll(true);
  }

  // <if expr="not is_chromeos">
  return createAll(false);
  // </if>
  // <if expr="is_chromeos">
  return {
    ...createAll(false),
    a11y: true,
    appearance: true,
    downloads: true,
    languages: true,
    privacy: true,
  };
  // </if>
}

/**
 * Dictionary defining page visibility.
 */
export let pageVisibility: PageVisibility = createPageVisibility();

export function resetPageVisibilityForTesting(
    testVisibility?: Partial<PageVisibility>) {
  pageVisibility = Object.assign(createPageVisibility(), testVisibility);
}
