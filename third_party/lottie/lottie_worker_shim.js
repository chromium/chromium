// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// The page globals that src/build/player/lottie_light_canvas.js reads, for a
// dedicated worker. BUILD.gn puts this file first, so these names are in
// scope for the engine.

const window = self;

const document = {
  // 'complete' stops the engine's readiness timer at its first tick.
  readyState: 'complete',

  // The engine makes helper canvases. Any other element would load a URL or
  // need the DOM, so fail instead of returning a fake one.
  createElement(tagName) {
    if (tagName === 'canvas') {
      return new OffscreenCanvas(1, 1);
    }
    throw new Error('lottie worker: no <' + tagName + '> in a worker');
  },

  getElementsByTagName() {
    return [];
  },

  getElementsByClassName() {
    return [];
  },
};

// The worker must not reach the network. `fetch` lives on
// WorkerGlobalScope.prototype, so delete each name where it is defined.
for (const name of ['XMLHttpRequest', 'fetch']) {
  let owner = self;
  while (owner && !Object.prototype.hasOwnProperty.call(owner, name)) {
    owner = Object.getPrototypeOf(owner);
  }
  if (owner) {
    delete owner[name];
  }
}

// lottie_light_canvas.js v5.5.2 calls `element.initExpressions()` from
// `CanvasRenderer.prototype.buildItem()` without the plugin check that the SVG
// renderer has, and `initExpressions()` names these expression interfaces,
// which the light build does not define.
// TODO(crbug.com/590635921): Remove these stubs once src/ is v5.10.0 or newer,
// where `initExpressions()` returns early without expression interfaces.
function LayerExpressionInterface() {
  return {registerMaskInterface() {}, registerEffectsInterface() {}};
}
const EffectsExpressionInterface = {
  createEffectsInterface() {},
};
function CompExpressionInterface() {}
function ShapeExpressionInterface() {}
function TextExpressionInterface() {}
