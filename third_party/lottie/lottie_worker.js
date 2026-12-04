// The Chromium wrapper that handles the messages sent to the worker thread.
// The engine, src/build/player/lottie_light_canvas.js, sets `lottie` on the
// worker global. BUILD.gn puts it before this file.
const lottiejs = globalThis.lottie;

/**
 * An instance of the currently running lottie animation.
 * @type {?AnimationItem}
 */
let currentAnimation = null;

/**
 * The segments currently being played.
 * @type {Array<number>|null}
 */
let currentSegments = null;

/**
 * Events sent back to the parent thread.
 */
const events = {
  INITIALIZED: 'initialized',  // Send when the animation was successfully
                               // initialized.
  RESIZED: 'resized',          // Sent when the animation has been resized.
  PLAYING: 'playing',          // Send when the animation started playing.
  PAUSED: 'paused',            // Sent when the animation has paused.
  STOPPED: 'stopped',          // Sent when the animation has stopped.
  COMPLETED: 'completed',      // Sent when the animation has completed.
};

/**
 * Returns the size of the canvas on which the current animation is running on.
 * @return {Object<string, number>} Returns the current size of canvas
 */
function getCurrentCanvasSize() {
  const canvas = currentAnimation.renderer.canvasContext.canvas;
  return {
    height: canvas.height,
    width: canvas.width,
  };
}

/**
 * Informs the parent thread that the canvas has been resized and also sends the
 * new size.
 */
function sendResizeEvent() {
  const canvas = currentAnimation.renderer.canvasContext.canvas;
  postMessage({
    name: events.RESIZED,
    size: getCurrentCanvasSize(),
  });
}

/**
 * Informs the parent thread that the animation is playing.
 */
function sendPlayEvent() {
  postMessage({name: events.PLAYING, segments: currentSegments});
}

/**
 * Informs the parent thread that the animation is paused.
 */
function sendPauseEvent() {
  postMessage({name: events.PAUSED});
}

/**
 * Informs the parent thread that the animation is stopped.
 */
function sendStopEvent() {
  postMessage({name: events.STOPPED});
}

/**
 * Informs the parent thread that the animation has completed.
 */
function sendCompletedEvent() {
  postMessage({name: events.COMPLETED});
}

/**
 * Informs the parent thread that the animation has finished initializing.
 */
function sendInitializedEvent() {
  const canvas = currentAnimation.renderer.canvasContext.canvas;
  postMessage({
    name: events.INITIALIZED,
    success: currentAnimation.isLoaded,
  });
}

/**
 * Initializes the animation using the animation data sent from the parent
 * thread along with the init parameters. If an animation is already initialized
 * this is a no-op.
 * @param {JSON} animationData JSON data for the animation.
 * @param {Object} initParams Parameters to initialize the animation with.
 * @param {OffscreenCanvas} canvas The offsccreen canvas that will display the
 *     animation.
 */
function initAnimation(animationData, initParams, canvas) {
  if (!animationData || !initParams) {
    return;
  }

  const ctx = canvas.getContext('2d');

  currentAnimation = lottiejs.loadAnimation({
    renderer: 'canvas',
    loop: initParams.loop,
    autoplay: initParams.autoplay,
    animationData: animationData,
    rendererSettings: {
      context: ctx,
      scaleMode: 'noScale',
      clearCanvas: true,
    },
  });

  // Listen for the 'complete' event and send it back to the parent thread.
  // If the animation is set to loop, the 'complete' event would be sent after
  // each loop repetition, so we only listen for it if looping is disabled.
  if (!initParams.loop) {
    currentAnimation.addEventListener('complete', sendCompletedEvent);
  }

  sendInitializedEvent();

  // Play the animation if its not already playing.
  if (initParams.autoplay) {
    currentAnimation.play();
  }

  if (currentAnimation.isLoaded && !currentAnimation.isPaused) {
    sendPlayEvent();
  }
}

/**
 * Updates the canvas draw size. If an animation is already initialized or
 * playing, this would update the canvas for that as well.
 * @param {OffscreenCanvas} canvas Draw size for this canvas is updated.
 * @param {Object<string, number>} size Draw size to update the canvas to.
 */
function updateCanvasSize(canvas, size) {
  if (!size || !canvas) {
    return;
  }

  if (size.height > 0 && size.width > 0) {
    canvas.height = size.height;
    canvas.width = size.width;
  }

  // If an animation is already initialized then update its canvas size.
  if (currentAnimation) {
    currentAnimation.resize();
    sendResizeEvent();
  }
}

/**
 * The 2D context properties that lottie_light_canvas.js caches in its
 * `CVContextData` `applied*` fields. The player sets one again only when the
 * cached value changes, but setting the canvas size resets them on the context,
 * so the frame drawn after a resize would use the defaults, for example black
 * fills and 1 px wide strokes. A roll that adds an `applied*` field there needs
 * its property here.
 */
const CACHED_CONTEXT_PROPERTIES = [
  'fillStyle',
  'strokeStyle',
  'lineWidth',
  'lineCap',
  'lineJoin',
  'miterLimit',
];

/**
 * Keeps the cached 2D state across every size change of `canvas`, both in
 * `updateCanvasSize()` and in the player's `resize()`, which draws the current
 * frame right after setting the size.
 * @param {OffscreenCanvas} canvas
 */
function keepContextStateOnResize(canvas) {
  const context = canvas.getContext('2d');
  for (const dimension of ['width', 'height']) {
    const descriptor =
        Object.getOwnPropertyDescriptor(OffscreenCanvas.prototype, dimension);
    Object.defineProperty(canvas, dimension, {
      configurable: true,
      get: descriptor.get,
      set(value) {
        const kept = {};
        for (const name of CACHED_CONTEXT_PROPERTIES) {
          kept[name] = context[name];
        }
        descriptor.set.call(this, value);
        Object.assign(context, kept);
      },
    });
  }
}

/**
 * Updates the animation state to play or pause. Informs the parent thread if
 * the state has changed.
 * @param {Object<string, bool>} control Has information about playing or
 *     pausing the animation.
 * @param {HTMLCanvasElement} canvas the canvas on which the animation is drawn.
 */
function updateAnimationState(control, canvas) {
  if (!control || !currentAnimation) {
    return;
  }

  if (control.playSegments) {
    currentSegments = control.playSegments;
    const wasPaused = currentAnimation.isPaused;
    currentAnimation.playSegments(control.playSegments, /* forceFlag= */ true);

    // Send event only when playSegments unpauses the animation.
    if (wasPaused) {
      sendPlayEvent();
    }
    return;
  }

  if (control.stop) {
    currentAnimation.stop();
    canvas.getContext('2d').clearRect(0, 0, canvas.width, canvas.height);
    sendStopEvent();
    return;
  }

  if (control.play && currentAnimation.isPaused) {
    currentAnimation.play();
    sendPlayEvent();
  } else if (!control.play && !currentAnimation.isPaused) {
    currentAnimation.pause();
    sendPauseEvent();
  }
}

onmessage = function(evt) {
  if (!evt || !evt.data) return;

  let canvas = null;
  if (currentAnimation) {
    canvas = currentAnimation.renderer.canvasContext.canvas;
  } else if (evt.data.canvas) {
    canvas = evt.data.canvas;
    keepContextStateOnResize(canvas);
  } else {
    return;
  }

  // Stop and clear the current animation to initialize a new one with the
  // provided animation data.
  if (currentAnimation && evt.data.animationData) {
    currentAnimation.stop();
    currentAnimation = null;
  }

  updateCanvasSize(canvas, evt.data.drawSize);
  initAnimation(evt.data.animationData, evt.data.params, canvas);
  updateAnimationState(evt.data.control, canvas);
};
