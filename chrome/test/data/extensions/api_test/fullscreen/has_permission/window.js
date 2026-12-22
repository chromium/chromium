// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

window.onload = function() {
  function requestFullscreen() {
    document.onwebkitfullscreenchange = chrome.test.succeed;
    document.onwebkitfullscreenerror = chrome.test.fail;
    document.body.webkitRequestFullscreen();
  }
  document.addEventListener('click', requestFullscreen, {once: true});
  chrome.test.sendMessage('ready');
};
