// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import '/strings.m.js';

import {getRequiredElement} from '//resources/js/util.js';

import {setAutosizeLimits} from './skills_dialog_autosize.js';
import {SkillsWebview} from './skills_webview.js';

const webview = getRequiredElement('webview');
function fitWebviewToDialog() {
  // Use the exact width: clientWidth rounds to whole pixels, sometimes up.
  setAutosizeLimits(
      webview, document.documentElement.getBoundingClientRect().width);
}
fitWebviewToDialog();
// This page's width in CSS pixels changes with the zoom.
window.addEventListener('resize', fitWebviewToDialog);

const page = new SkillsWebview();
page.init();
