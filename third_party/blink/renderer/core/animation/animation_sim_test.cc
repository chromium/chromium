// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/public/web/web_script_source.h"
#include "third_party/blink/renderer/core/animation/animation.h"
#include "third_party/blink/renderer/core/animation/animation_clock.h"
#include "third_party/blink/renderer/core/animation/document_timeline.h"
#include "third_party/blink/renderer/core/animation/element_animations.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect.h"
#include "third_party/blink/renderer/core/animation/keyframe_effect_model.h"
#include "third_party/blink/renderer/core/animation/string_keyframe.h"
#include "third_party/blink/renderer/core/css/css_style_declaration.h"
#include "third_party/blink/renderer/core/css/css_style_sheet.h"
#include "third_party/blink/renderer/core/css/css_test_helpers.h"
#include "third_party/blink/renderer/core/dom/document.h"
#include "third_party/blink/renderer/core/dom/element.h"
#include "third_party/blink/renderer/core/dom/element_traversal.h"
#include "third_party/blink/renderer/core/dom/events/native_event_listener.h"
#include "third_party/blink/renderer/core/dom/shadow_root.h"
#include "third_party/blink/renderer/core/event_type_names.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame_view.h"
#include "third_party/blink/renderer/core/frame/web_local_frame_impl.h"
#include "third_party/blink/renderer/core/html/html_iframe_element.h"
#include "third_party/blink/renderer/core/html_names.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/core/svg_names.h"
#include "third_party/blink/renderer/core/testing/sim/sim_compositor.h"
#include "third_party/blink/renderer/core/testing/sim/sim_request.h"
#include "third_party/blink/renderer/core/testing/sim/sim_test.h"
#include "third_party/blink/renderer/platform/bindings/exception_state.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/exception_state_matchers.h"
#include "third_party/blink/renderer/platform/testing/unit_test_helpers.h"

namespace blink {

class AnimationSimTest : public SimTest {};

TEST_F(AnimationSimTest, CustomPropertyBaseComputedStyle) {
  // This is a regression test for bug where custom property animations failed
  // to disable the baseComputedStyle optimisation. When custom property
  // animations are in effect we lose the guarantee that the baseComputedStyle
  // optimisation relies on where the non-animated style rules always produce
  // the same ComputedStyle. This is not the case if they use var() references
  // to custom properties that are being animated.
  // The bug was that we never cleared the existing baseComputedStyle during a
  // custom property animation so the stale ComputedStyle object would hang
  // around and not be valid in the exit frame of the next custom property
  // animation.

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete("<div id=\"target\"></div>");

  Element* target = GetElementById("target");

  // CSS.registerProperty({
  //   name: '--x',
  //   syntax: '<percentage>',
  //   initialValue: '0%',
  //   inherits: false
  // })
  css_test_helpers::RegisterProperty(GetDocument(), "--x", "<percentage>", "0%",
                                     false);

  DummyExceptionStateForTesting exception_state;
  // target.style.setProperty('--x', '100%');
  target->style()->setProperty(GetDocument().GetExecutionContext(), "--x",
                               "100%", g_empty_string, exception_state);
  EXPECT_THAT(exception_state, HadNoException());

  // target.animate({'--x': '100%'}, 1000);
  auto* keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetCSSPropertyValue(AtomicString("--x"), "100%",
                                Window().GetSecureContextMode(),
                                GetDocument().ElementSheet().Contents());
  StringKeyframeVector keyframes;
  keyframes.push_back(keyframe);
  Timing timing;
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  auto* keyframe_effect = MakeGarbageCollected<KeyframeEffect>(
      target, MakeGarbageCollected<StringKeyframeEffectModel>(keyframes),
      timing);
  target->GetDocument().Timeline().Play(keyframe_effect);

  // This sets the baseComputedStyle on the animation exit frame.
  Compositor().BeginFrame(1);
  Compositor().BeginFrame(1);

  // target.style.setProperty('--x', '0%');
  target->style()->setProperty(GetDocument().GetExecutionContext(), "--x", "0%",
                               g_empty_string, exception_state);
  EXPECT_THAT(exception_state, HadNoException());

  // target.animate({'--x': '100%'}, 1000);
  keyframe = MakeGarbageCollected<StringKeyframe>();
  keyframe->SetCSSPropertyValue(AtomicString("--x"), "100%",
                                Window().GetSecureContextMode(),
                                GetDocument().ElementSheet().Contents());
  keyframes.clear();
  keyframes.push_back(std::move(keyframe));
  timing = Timing();
  timing.iteration_duration = ANIMATION_TIME_DELTA_FROM_SECONDS(1);

  keyframe_effect = MakeGarbageCollected<KeyframeEffect>(
      target, MakeGarbageCollected<StringKeyframeEffectModel>(keyframes),
      timing);
  target->GetDocument().Timeline().Play(keyframe_effect);

  // This (previously) would not clear the existing baseComputedStyle and would
  // crash on the equality assertion in the exit frame when it tried to update
  // it.
  Compositor().BeginFrame(1);
  Compositor().BeginFrame(1);
}

// An animation that doesn't tick on the main thread, e.g. because none of its
// values can change while it's in play, still needs a frame after it starts to
// dispatch animationstart, which isn't dispatched while it's pending.
TEST_F(AnimationSimTest, NonTickingAnimationDispatchesStartEventOnNextFrame) {
  class CountingEventListener final : public NativeEventListener {
   public:
    void Invoke(ExecutionContext*, Event*) override { ++count_; }
    int count() const { return count_; }

   private:
    int count_ = 0;
  };

  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      @keyframes anim {
        from { opacity: 0.5; }
        to { opacity: 0.5; }
      }
    </style>
    <div id="target"></div>
  )HTML");
  Compositor().BeginFrame();
  ASSERT_FALSE(Compositor().NeedsBeginFrame());

  Element* target = GetElementById("target");
  auto* start_listener = MakeGarbageCollected<CountingEventListener>();
  target->addEventListener(event_type_names::kAnimationstart, start_listener);

  // Create the animation outside of a frame, e.g. as a forced style update
  // would.
  target->setAttribute(html_names::kStyleAttr,
                       AtomicString("animation: anim 10s"));
  GetDocument().UpdateStyleAndLayoutTree();
  ElementAnimations* element_animations = target->GetElementAnimations();
  ASSERT_TRUE(element_animations);
  ASSERT_EQ(1u, element_animations->Animations().size());
  Animation* animation = element_animations->Animations().begin()->key;
  EXPECT_TRUE(animation->pending());

  // The animation starts during this frame's paint, after events are
  // dispatched.
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  Compositor().BeginFrame();
  EXPECT_FALSE(animation->pending());
  EXPECT_TRUE(animation->AnimationHasNoEffect());
  EXPECT_EQ(0, start_listener->count());

  // The animation doesn't tick, but it needs one more frame to dispatch
  // animationstart.
  ASSERT_TRUE(Compositor().NeedsBeginFrame());
  Compositor().BeginFrame();
  EXPECT_EQ(1, start_listener->count());
  // It still doesn't need to tick until it ends.
  EXPECT_GT(animation->TimeToEffectChange().value().InSecondsF(), 9);
}

// Regression test for crbug.com/386304676: when a `display` allow-discrete
// transition (e.g. closing a `<dialog>` with `::backdrop`) reaches its end time
// during an on-demand style update before `BeginMainFrame`, the completed
// transitions must not be canceled when `display` becomes `none`.
TEST_F(AnimationSimTest, DisplayNoneTransitionFinishedOnDemand) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      dialog {
        opacity: 0;
        scale: 0.9;
        transition:
          display 200ms allow-discrete,
          opacity 200ms,
          overlay 200ms allow-discrete,
          scale 200ms;
      }
      dialog[open] {
        opacity: 1;
        scale: 1;
      }
      dialog::backdrop {
        background: rgba(0, 0, 0, 0.5);
        opacity: 0;
        transition:
          display 200ms allow-discrete,
          opacity 200ms,
          overlay 200ms allow-discrete;
      }
      dialog[open]::backdrop {
        opacity: 1;
      }
    </style>
    <dialog id="dialog">Hello</dialog>
    <div id="result"></div>
    <script>
      const dialog = document.getElementById('dialog');
      window.state = {
        resolved: [],
        rejected: [],
        transitionend: [],
        transitioncancel: [],
        finish: [],
        cancel: [],
        anims: [],
      };
      const keyFor = (a) =>
        (a.effect.pseudoElement || '') + ':' + a.transitionProperty;

      dialog.addEventListener('transitionend', (e) => {
        window.state.transitionend.push(e.pseudoElement + ':' + e.propertyName);
      });
      dialog.addEventListener('transitioncancel', (e) => {
        window.state.transitioncancel.push(
            e.pseudoElement + ':' + e.propertyName);
      });

      window.startClose = () => {
        dialog.close();
        window.state.anims = dialog.getAnimations({subtree: true});
        for (const a of window.state.anims) {
          const k = keyFor(a);
          a.finished.then(
              () => window.state.resolved.push(k),
              (err) => window.state.rejected.push(k + ':' + err.name));
          a.addEventListener('finish', () => window.state.finish.push(k));
          a.addEventListener('cancel', () => window.state.cancel.push(k));
        }
      };

      window.report = () => {
        const s = window.state;
        const summary = [
          'count=' + s.anims.length,
          'resolved=' + s.resolved.slice().sort().join(','),
          'rejected=' + s.rejected.slice().sort().join(','),
          'transitionend=' + s.transitionend.slice().sort().join(','),
          'transitioncancel=' + s.transitioncancel.slice().sort().join(','),
          'finish=' + s.finish.slice().sort().join(','),
          'cancel=' + s.cancel.slice().sort().join(','),
          'states=' +
              s.anims.map((a) => keyFor(a) + '=' + a.playState)
                  .sort()
                  .join(','),
        ].join('\n');
        document.getElementById('result').textContent = summary;
      };
    </script>
  )HTML");

  Compositor().BeginFrame(0.016);
  MainFrame().ExecuteScript(
      WebScriptSource("document.getElementById('dialog').showModal();"));
  Compositor().BeginFrame(0.016);

  MainFrame().ExecuteScript(WebScriptSource("window.startClose();"));
  Compositor().BeginFrame(0.016);

  // Advance the animation clock past the 200ms transition duration without a
  // BeginMainFrame, then trigger an on-demand style update.
  base::TimeTicks now = GetDocument().GetAnimationClock().CurrentTime();
  GetDocument().GetAnimationClock().UpdateTime(now + base::Milliseconds(250));

  MainFrame().ExecuteScript(WebScriptSource(
      "window.displayAfterFlush = "
      "getComputedStyle(document.getElementById('dialog')).display;"));
  // A frame must be scheduled to resolve promises and dispatch transitionend.
  EXPECT_TRUE(Compositor().NeedsBeginFrame());

  // Pump frames so the animation-frame update, microtasks, and queued
  // playback events all complete.
  Compositor().BeginFrame(0.016);
  test::RunPendingTasks();
  if (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame(0.016);
    test::RunPendingTasks();
  }

  MainFrame().ExecuteScript(
      WebScriptSource("window.report(); "
                      "document.getElementById('result').textContent += "
                      "'\\ndisplay=' + window.displayAfterFlush;"));

  const String expected =
      "count=5\n"
      "resolved=::backdrop:opacity,:display,:opacity,:overlay,:scale\n"
      "rejected=\n"
      "transitionend=::backdrop:opacity,:display,:opacity,:overlay,:scale\n"
      "transitioncancel=\n"
      "finish=::backdrop:opacity,:display,:opacity,:overlay,:scale\n"
      "cancel=\n"
      "states=::backdrop:opacity=finished,:display=finished,"
      ":opacity=finished,:overlay=finished,:scale=finished\n"
      "display=none";
  EXPECT_EQ(expected, GetElementById("result")->textContent());
}

// Regression test for crbug.com/386304676: even when a `display` allow-discrete
// transition finishes cleanly on a `BeginMainFrame`, `CSSAnimations::Cancel()`
// during the same frame's style recalc must not cancel the finished transitions
// or fire spurious `cancel` events.
TEST_F(AnimationSimTest, DisplayNoneTransitionFinishedOnAnimationFrame) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      dialog {
        opacity: 0;
        transition:
          display 200ms allow-discrete,
          opacity 200ms,
          overlay 200ms allow-discrete;
      }
      dialog[open] {
        opacity: 1;
      }
      dialog::backdrop {
        opacity: 0;
        transition: opacity 200ms;
      }
      dialog[open]::backdrop {
        opacity: 1;
      }
    </style>
    <dialog id="dialog">Hello</dialog>
    <div id="result"></div>
    <script>
      const dialog = document.getElementById('dialog');
      window.state = {
        resolved: [],
        rejected: [],
        transitionend: [],
        transitioncancel: [],
        finish: [],
        cancel: [],
        anims: [],
      };
      const keyFor = (a) =>
        (a.effect.pseudoElement || '') + ':' + a.transitionProperty;

      dialog.addEventListener('transitionend', (e) => {
        window.state.transitionend.push(e.pseudoElement + ':' + e.propertyName);
      });
      dialog.addEventListener('transitioncancel', (e) => {
        window.state.transitioncancel.push(
            e.pseudoElement + ':' + e.propertyName);
      });

      window.startClose = () => {
        dialog.close();
        window.state.anims = dialog.getAnimations({subtree: true});
        for (const a of window.state.anims) {
          const k = keyFor(a);
          a.finished.then(
              () => window.state.resolved.push(k),
              (err) => window.state.rejected.push(k + ':' + err.name));
          a.addEventListener('finish', () => window.state.finish.push(k));
          a.addEventListener('cancel', () => window.state.cancel.push(k));
        }
      };

      window.report = () => {
        const s = window.state;
        document.getElementById('result').textContent = [
          'resolved=' + s.resolved.slice().sort().join(','),
          'rejected=' + s.rejected.slice().sort().join(','),
          'transitionend=' + s.transitionend.slice().sort().join(','),
          'transitioncancel=' + s.transitioncancel.slice().sort().join(','),
          'finish=' + s.finish.slice().sort().join(','),
          'cancel=' + s.cancel.slice().sort().join(','),
          'states=' +
              s.anims.map((a) => keyFor(a) + '=' + a.playState)
                  .sort()
                  .join(','),
        ].join('\n');
      };
    </script>
  )HTML");

  Compositor().BeginFrame(0.016);
  MainFrame().ExecuteScript(
      WebScriptSource("document.getElementById('dialog').showModal();"));
  Compositor().BeginFrame(0.016);

  MainFrame().ExecuteScript(WebScriptSource("window.startClose();"));
  Compositor().BeginFrame(0.016);

  // Advance straight into a BeginMainFrame past the 200ms duration without an
  // intermediate on-demand style flush.
  base::TimeTicks now = GetDocument().GetAnimationClock().CurrentTime();
  GetDocument().GetAnimationClock().UpdateTime(now + base::Milliseconds(250));
  Compositor().BeginFrame(0.016);
  test::RunPendingTasks();
  if (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame(0.016);
    test::RunPendingTasks();
  }

  MainFrame().ExecuteScript(WebScriptSource("window.report();"));
  const String expected =
      "resolved=::backdrop:opacity,:display,:opacity,:overlay\n"
      "rejected=\n"
      "transitionend=::backdrop:opacity,:display,:opacity,:overlay\n"
      "transitioncancel=\n"
      "finish=::backdrop:opacity,:display,:opacity,:overlay\n"
      "cancel=\n"
      "states=::backdrop:opacity=finished,:display=finished,"
      ":opacity=finished,:overlay=finished";
  EXPECT_EQ(expected, GetElementById("result")->textContent());
}

// Verify that when a shorter `display` transition completes during an on-demand
// style flush while a longer transition is still running, the completed
// transition finishes cleanly while the running transition is still canceled.
TEST_F(AnimationSimTest, DisplayNoneTransitionPartialFinishOnDemand) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      #target {
        display: block;
        opacity: 1;
        transition:
          display 200ms allow-discrete,
          opacity 500ms;
      }
      #target.hidden {
        display: none;
        opacity: 0;
      }
    </style>
    <div id="target">Hello</div>
    <div id="result"></div>
    <script>
      const target = document.getElementById('target');
      window.state = {
        resolved: [],
        rejected: [],
        transitionend: [],
        transitioncancel: [],
        finish: [],
        cancel: [],
        anims: [],
      };
      target.addEventListener('transitionend', (e) => {
        window.state.transitionend.push(e.propertyName);
      });
      target.addEventListener('transitioncancel', (e) => {
        window.state.transitioncancel.push(e.propertyName);
      });

      window.startHide = () => {
        target.classList.add('hidden');
        window.state.anims = target.getAnimations();
        for (const a of window.state.anims) {
          const p = a.transitionProperty;
          a.finished.then(
              () => window.state.resolved.push(p),
              (err) => window.state.rejected.push(p + ':' + err.name));
          a.addEventListener('finish', () => window.state.finish.push(p));
          a.addEventListener('cancel', () => window.state.cancel.push(p));
        }
      };

      window.report = () => {
        const s = window.state;
        document.getElementById('result').textContent = [
          'resolved=' + s.resolved.slice().sort().join(','),
          'rejected=' + s.rejected.slice().sort().join(','),
          'transitionend=' + s.transitionend.slice().sort().join(','),
          'transitioncancel=' + s.transitioncancel.slice().sort().join(','),
          'finish=' + s.finish.slice().sort().join(','),
          'cancel=' + s.cancel.slice().sort().join(','),
          'states=' +
              s.anims.map((a) => a.transitionProperty + '=' + a.playState)
                  .sort()
                  .join(','),
        ].join('\n');
      };
    </script>
  )HTML");

  Compositor().BeginFrame(0.016);
  MainFrame().ExecuteScript(WebScriptSource("window.startHide();"));
  Compositor().BeginFrame(0.016);

  // Advance past display (200ms) but before opacity (500ms), then flush style.
  base::TimeTicks now = GetDocument().GetAnimationClock().CurrentTime();
  GetDocument().GetAnimationClock().UpdateTime(now + base::Milliseconds(250));
  MainFrame().ExecuteScript(WebScriptSource(
      "getComputedStyle(document.getElementById('target')).display;"));
  EXPECT_TRUE(Compositor().NeedsBeginFrame());

  Compositor().BeginFrame(0.016);
  test::RunPendingTasks();
  if (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame(0.016);
    test::RunPendingTasks();
  }

  MainFrame().ExecuteScript(WebScriptSource("window.report();"));
  const String expected =
      "resolved=display\n"
      "rejected=opacity:AbortError\n"
      "transitionend=display\n"
      "transitioncancel=opacity\n"
      "finish=display\n"
      "cancel=opacity\n"
      "states=display=finished,opacity=idle";
  EXPECT_EQ(expected, GetElementById("result")->textContent());
}

// Verify that a `CSSAnimation` with `fill: none` keeping an element with base
// style `display: none` visible does not get canceled when it finishes, either
// via an on-demand style flush or on a `BeginMainFrame`.
TEST_F(AnimationSimTest, DisplayNoneCSSAnimationFinished) {
  for (bool on_demand_flush : {true, false}) {
    SCOPED_TRACE(on_demand_flush ? "on_demand_flush" : "animation_frame");
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <style>
        @keyframes fade-out {
          from { display: block; opacity: 1; }
          to { display: block; opacity: 0; }
        }
        #target {
          display: block;
        }
        #target.closing {
          display: none;
          animation: fade-out 200ms;
        }
      </style>
      <div id="target">Hello</div>
      <div id="result"></div>
      <script>
        const target = document.getElementById('target');
        window.state = {
          resolved: 0,
          rejected: [],
          animationend: 0,
          animationcancel: 0,
          finish: 0,
          cancel: 0,
          anim: null,
        };
        target.addEventListener('animationend', () => {
          window.state.animationend++;
        });
        target.addEventListener('animationcancel', () => {
          window.state.animationcancel++;
        });
        window.startAnim = () => {
          target.classList.add('closing');
          const anim = target.getAnimations()[0];
          window.state.anim = anim;
          anim.finished.then(
              () => window.state.resolved++,
              (err) => window.state.rejected.push(err.name));
          anim.addEventListener('finish', () => window.state.finish++);
          anim.addEventListener('cancel', () => window.state.cancel++);
        };
        window.report = () => {
          const s = window.state;
          document.getElementById('result').textContent = [
            'resolved=' + s.resolved,
            'rejected=' + s.rejected.join(','),
            'animationend=' + s.animationend,
            'animationcancel=' + s.animationcancel,
            'finish=' + s.finish,
            'cancel=' + s.cancel,
            'playState=' + s.anim.playState,
          ].join('\n');
        };
      </script>
    )HTML");

    Compositor().BeginFrame(0.016);
    MainFrame().ExecuteScript(WebScriptSource("window.startAnim();"));
    Compositor().BeginFrame(0.016);

    base::TimeTicks now = GetDocument().GetAnimationClock().CurrentTime();
    GetDocument().GetAnimationClock().UpdateTime(now + base::Milliseconds(250));
    if (on_demand_flush) {
      MainFrame().ExecuteScript(WebScriptSource(
          "getComputedStyle(document.getElementById('target')).display;"));
      EXPECT_TRUE(Compositor().NeedsBeginFrame());
    }

    Compositor().BeginFrame(0.016);
    test::RunPendingTasks();
    if (Compositor().NeedsBeginFrame()) {
      Compositor().BeginFrame(0.016);
      test::RunPendingTasks();
    }

    MainFrame().ExecuteScript(WebScriptSource("window.report();"));
    const String expected =
        "resolved=1\n"
        "rejected=\n"
        "animationend=1\n"
        "animationcancel=0\n"
        "finish=1\n"
        "cancel=0\n"
        "playState=finished";
    EXPECT_EQ(expected, GetElementById("result")->textContent());
  }
}

// Verify that retargeting a property or removing it from `transition-property`
// during an on-demand style flush after the previous transition has already
// reached its end finishes the previous transition instead of canceling it.
TEST_F(AnimationSimTest, TransitionRetargetOrRemoveAfterFinishOnDemand) {
  for (bool remove_transition_property : {false, true}) {
    SCOPED_TRACE(remove_transition_property ? "remove_transition_property"
                                            : "retarget_property");
    SimRequest main_resource("https://example.com/", "text/html");
    LoadURL("https://example.com/");
    main_resource.Complete(R"HTML(
      <style>
        #target {
          opacity: 1;
          transition: opacity 200ms;
        }
      </style>
      <div id="target">Hello</div>
      <div id="result"></div>
      <script>
        const target = document.getElementById('target');
        window.state = {
          resolved: 0,
          rejected: [],
          transitionend: 0,
          transitioncancel: 0,
          finish: 0,
          cancel: 0,
          anim: null,
        };
        target.addEventListener('transitionend', () => {
          window.state.transitionend++;
        });
        target.addEventListener('transitioncancel', () => {
          window.state.transitioncancel++;
        });
        window.startTransition = () => {
          target.style.opacity = '0';
          const anim = target.getAnimations()[0];
          window.state.anim = anim;
          anim.finished.then(
              () => window.state.resolved++,
              (err) => window.state.rejected.push(err.name));
          anim.addEventListener('finish', () => window.state.finish++);
          anim.addEventListener('cancel', () => window.state.cancel++);
        };
        window.report = () => {
          const s = window.state;
          document.getElementById('result').textContent = [
            'resolved=' + s.resolved,
            'rejected=' + s.rejected.join(','),
            'transitionend=' + s.transitionend,
            'transitioncancel=' + s.transitioncancel,
            'finish=' + s.finish,
            'cancel=' + s.cancel,
            'playState=' + s.anim.playState,
          ].join('\n');
        };
      </script>
    )HTML");

    Compositor().BeginFrame(0.016);
    MainFrame().ExecuteScript(WebScriptSource("window.startTransition();"));
    Compositor().BeginFrame(0.016);

    base::TimeTicks now = GetDocument().GetAnimationClock().CurrentTime();
    GetDocument().GetAnimationClock().UpdateTime(now + base::Milliseconds(250));
    if (remove_transition_property) {
      MainFrame().ExecuteScript(
          WebScriptSource("const t = document.getElementById('target');"
                          "t.style.transitionProperty = 'none';"
                          "getComputedStyle(t).opacity;"));
    } else {
      MainFrame().ExecuteScript(
          WebScriptSource("const t = document.getElementById('target');"
                          "t.style.opacity = '0.5';"
                          "getComputedStyle(t).opacity;"));
    }
    EXPECT_TRUE(Compositor().NeedsBeginFrame());

    Compositor().BeginFrame(0.016);
    test::RunPendingTasks();
    if (Compositor().NeedsBeginFrame()) {
      Compositor().BeginFrame(0.016);
      test::RunPendingTasks();
    }

    MainFrame().ExecuteScript(WebScriptSource("window.report();"));
    const String expected =
        "resolved=1\n"
        "rejected=\n"
        "transitionend=1\n"
        "transitioncancel=0\n"
        "finish=1\n"
        "cancel=0\n"
        "playState=finished";
    EXPECT_EQ(expected, GetElementById("result")->textContent());
  }
}

// Regression test for crbug.com/595872189.
TEST_F(AnimationSimTest, SVGUseAnimationAndTransitionEventsSanitizeTarget) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      @keyframes pulse {
        from { opacity: 0.5; }
        to { opacity: 1; }
      }
      #r {
        transition: fill 1s linear;
        animation: pulse 1s linear;
      }
      #light {
        color: rgb(255, 0, 0);
        transition: color 1s linear;
        animation: pulse 1s linear;
      }
    </style>
    <svg width="200" height="200">
      <defs>
        <rect id="r" width="50" height="50"></rect>
        <rect id="r2" width="50" height="50"></rect>
        <g id="g">
          <use id="inner-use" href="#r"></use>
        </g>
      </defs>
      <use id="u" href="#r" style="fill: red"></use>
      <use id="outer-use" href="#g" style="fill: red"></use>
    </svg>
    <div id="light"></div>
    <div id="result"></div>
    <script>
      const r = document.getElementById('r');
      const innerUse = document.getElementById('inner-use');
      const u = document.getElementById('u');
      const outerUse = document.getElementById('outer-use');
      const light = document.getElementById('light');

      window.state = {
        directUseEvents: [],
        nestedUseEvents: [],
        leakedUseTargets: 0,
        commitStylesRejected: true,
        lightRectAnimationEvents: 0,
        savedUseEvents: [],
        lightTransitionAnimOk: false,
        lightAnimationAnimOk: false,
        savedLightTransitionEvent: null,
        savedLightAnimationEvent: null,
      };

      const checkCommitStylesRejected = (anim) => {
        try {
          anim.commitStyles();
          return false;
        } catch (err) {
          return err.name === 'NoModificationAllowedError';
        }
      };

      const recordUseEvent = (e) => {
        const expectedCtor = e.type === 'animationstart'
            ? CSSAnimation : CSSTransition;
        const target = e.animation && e.animation.effect
            ? e.animation.effect.target : null;
        if (!(e.animation instanceof expectedCtor) || !target ||
            (target.getRootNode() instanceof ShadowRoot)) {
          window.state.leakedUseTargets++;
          return;
        }
        if (target === u) {
          window.state.directUseEvents.push(e.type);
          window.state.savedUseEvents.push({ event: e, expected: u });
          if (!checkCommitStylesRejected(e.animation)) {
            window.state.commitStylesRejected = false;
          }
        } else if (target === outerUse) {
          window.state.nestedUseEvents.push(e.type);
          window.state.savedUseEvents.push({ event: e, expected: outerUse });
          if (!checkCommitStylesRejected(e.animation)) {
            window.state.commitStylesRejected = false;
          }
        } else if (target === innerUse && e.type === 'animationstart') {
          window.state.savedUseEvents.push({ event: e, expected: innerUse });
        } else if (target === r && e.type === 'animationstart') {
          window.state.lightRectAnimationEvents++;
        } else {
          window.state.leakedUseTargets++;
        }
      };
      for (const type of ['transitionrun', 'transitionstart',
                          'transitioncancel', 'animationstart']) {
        r.addEventListener(type, recordUseEvent);
      }

      light.addEventListener('transitionrun', (e) => {
        window.state.lightTransitionAnimOk =
            e.animation instanceof CSSTransition &&
            e.animation.effect.target === light;
        window.state.savedLightTransitionEvent = e;
      });
      light.addEventListener('animationstart', (e) => {
        window.state.lightAnimationAnimOk =
            e.animation instanceof CSSAnimation &&
            e.animation.effect.target === light;
        window.state.savedLightAnimationEvent = e;
      });

      window.triggerChanges = () => {
        u.style.fill = 'blue';
        outerUse.style.fill = 'green';
        light.style.color = 'rgb(0, 0, 255)';
      };

      window.cancelUseTransitions = () => {
        u.setAttribute('href', '#r2');
        outerUse.setAttribute('href', '#r2');
        getComputedStyle(u).fill;
        getComputedStyle(outerUse).fill;
      };

      window.report = () => {
        const s = window.state;
        const postDispatchUseLeaks = s.savedUseEvents.filter(({ event, expected }) => {
          const target = event.animation && event.animation.effect
              ? event.animation.effect.target : null;
          return target !== expected ||
              (target.getRootNode() instanceof ShadowRoot);
        }).length;
        const postDispatchLightOk =
            s.savedLightTransitionEvent &&
            s.savedLightTransitionEvent.animation instanceof CSSTransition &&
            s.savedLightTransitionEvent.animation.effect.target === light &&
            s.savedLightAnimationEvent &&
            s.savedLightAnimationEvent.animation instanceof CSSAnimation &&
            s.savedLightAnimationEvent.animation.effect.target === light;
        const allTypes = ['transitionrun', 'transitionstart',
                          'transitioncancel', 'animationstart'];
        document.getElementById('result').textContent = [
          'directUseAllTypes=' +
              allTypes.every(t => s.directUseEvents.includes(t)),
          'nestedUseAllTypes=' +
              allTypes.every(t => s.nestedUseEvents.includes(t)),
          'leakedUseTargets=' + s.leakedUseTargets,
          'postDispatchUseLeaks=' + postDispatchUseLeaks,
          'commitStylesRejected=' + s.commitStylesRejected,
          'lightRectAnimationEvents=' + s.lightRectAnimationEvents,
          'lightTransitionAnimOk=' + s.lightTransitionAnimOk,
          'lightAnimationAnimOk=' + s.lightAnimationAnimOk,
          'postDispatchLightOk=' + Boolean(postDispatchLightOk),
          'docAnimationsCount=' + document.getAnimations().length,
        ].join('\n');
      };
    </script>
  )HTML");

  Compositor().BeginFrame();
  Compositor().BeginFrame();

  MainFrame().ExecuteScript(WebScriptSource("window.triggerChanges();"));
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  MainFrame().ExecuteScript(WebScriptSource("window.cancelUseTransitions();"));
  Compositor().BeginFrame();
  Compositor().BeginFrame();

  MainFrame().ExecuteScript(WebScriptSource("window.report();"));
  const String expected =
      "directUseAllTypes=true\n"
      "nestedUseAllTypes=true\n"
      "leakedUseTargets=0\n"
      "postDispatchUseLeaks=0\n"
      "commitStylesRejected=true\n"
      "lightRectAnimationEvents=1\n"
      "lightTransitionAnimOk=true\n"
      "lightAnimationAnimOk=true\n"
      "postDispatchLightOk=true\n"
      "docAnimationsCount=3";
  EXPECT_EQ(expected, GetElementById("result")->textContent());
}

// Regression test for crbug.com/595872189.
TEST_F(AnimationSimTest, KeyframeEffectSanitizesUAShadowTargetAcrossOrphaning) {
  SimRequest main_resource("https://example.com/", "text/html");
  LoadURL("https://example.com/");
  main_resource.Complete(R"HTML(
    <style>
      @keyframes pulse {
        from { opacity: 0.4; }
        to { opacity: 1; }
      }
      #input::placeholder {
        animation: pulse 10s linear infinite;
      }
      #rect {
        animation: pulse 10s linear infinite;
      }
    </style>
    <input id="input" placeholder="hint">
    <input id="waapi-input" placeholder="hint2">
    <marquee id="marquee">hello</marquee>
    <svg width="100" height="100">
      <defs style="display: none">
        <rect id="rect" width="20" height="20"></rect>
        <rect id="rect2" width="20" height="20"></rect>
        <g id="group"><use id="inner-use" href="#rect"></use></g>
      </defs>
      <use id="use" href="#rect"></use>
      <use id="outer-use" href="#group"></use>
    </svg>
    <div id="result"></div>
    <script>
      const waapiInput = document.getElementById('waapi-input');
      const anim = waapiInput.animate(
          { opacity: [0.2, 0.8] },
          { duration: 1000, pseudoElement: '::placeholder' });
      // Orphan the UA shadow placeholder element synchronously, then verify
      // target and copy-construction remain sanitized and do not fail checks.
      waapiInput.type = 'checkbox';
      const copy = new KeyframeEffect(anim.effect);
      document.getElementById('result').textContent =
          (anim.effect.target === waapiInput) + ',' +
          (copy.target === waapiInput);
    </script>
  )HTML");

  Compositor().BeginFrame();
  Compositor().BeginFrame();

  EXPECT_EQ("true,true", GetElementById("result")->textContent());

  // Only the script-created WAAPI animation on #waapi-input::placeholder
  // should appear in document.getAnimations(); internal UA shadow animations
  // (<input>::placeholder CSS animation, <marquee>, and <use> clones) must
  // remain excluded.
  EXPECT_EQ(1u, GetDocument().getAnimations().size());

  // Locate the UA shadow placeholder element animating via CSS.
  Element* input = GetElementById("input");
  ASSERT_TRUE(input);
  ShadowRoot* input_ua_root = input->UserAgentShadowRoot();
  ASSERT_TRUE(input_ua_root);
  Element* placeholder_el = nullptr;
  ElementAnimations* placeholder_animations = nullptr;
  for (Element& descendant : ElementTraversal::DescendantsOf(*input_ua_root)) {
    ElementAnimations* animations = descendant.GetElementAnimations();
    if (animations && !animations->Animations().empty()) {
      placeholder_el = &descendant;
      placeholder_animations = animations;
      break;
    }
  }
  ASSERT_TRUE(placeholder_el);
  Animation* placeholder_anim =
      placeholder_animations->Animations().begin()->key;
  auto* placeholder_effect = To<KeyframeEffect>(placeholder_anim->effect());
  EXPECT_EQ(placeholder_el, placeholder_effect->EffectTarget());
  EXPECT_EQ(input, placeholder_effect->target());

  // Orphan the UA shadow placeholder element by switching input type.
  input->setAttribute(html_names::kTypeAttr, AtomicString("checkbox"));
  EXPECT_FALSE(placeholder_el->isConnected());
  EXPECT_EQ(nullptr, placeholder_el->ContainingShadowRoot());

  // Even after orphaning, target() remains the host <input>,
  // document.getAnimations() still excludes it, and commitStyles() rejects
  // cleanly without crashing.
  EXPECT_EQ(input, placeholder_effect->target());
  EXPECT_EQ(1u, GetDocument().getAnimations().size());
  {
    DummyExceptionStateForTesting exception_state;
    placeholder_anim->commitStyles(exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kNoModificationAllowedError),
              exception_state.Code());
  }

  // Verify direct and nested <use> clones retain the outermost <use> as
  // target() (including after detachment), remain discoverable via
  // clone->getAnimations(), and reject commitStyles() cleanly.
  Element* use = GetElementById("use");
  Element* outer_use = GetElementById("outer-use");
  ASSERT_TRUE(use);
  ASSERT_TRUE(outer_use);
  ShadowRoot* use_ua_root = use->UserAgentShadowRoot();
  ASSERT_TRUE(use_ua_root);
  auto* direct_clone = DynamicTo<Element>(use_ua_root->firstChild());
  ASSERT_TRUE(direct_clone);
  HeapVector<Member<Animation>> direct_animations =
      direct_clone->getAnimations();
  ASSERT_EQ(1u, direct_animations.size());
  Animation* use_anim = direct_animations[0];
  auto* use_effect = To<KeyframeEffect>(use_anim->effect());
  EXPECT_EQ(direct_clone, use_effect->EffectTarget());
  EXPECT_EQ(use, use_effect->target());

  ShadowRoot* outer_use_ua_root = outer_use->UserAgentShadowRoot();
  ASSERT_TRUE(outer_use_ua_root);
  auto* outer_group_clone = DynamicTo<Element>(outer_use_ua_root->firstChild());
  ASSERT_TRUE(outer_group_clone);
  auto* nested_use = DynamicTo<Element>(outer_group_clone->firstChild());
  ASSERT_TRUE(nested_use);
  ShadowRoot* nested_use_ua_root = nested_use->UserAgentShadowRoot();
  ASSERT_TRUE(nested_use_ua_root);
  auto* nested_clone = DynamicTo<Element>(nested_use_ua_root->firstChild());
  ASSERT_TRUE(nested_clone);
  HeapVector<Member<Animation>> nested_animations =
      nested_clone->getAnimations();
  ASSERT_EQ(1u, nested_animations.size());
  Animation* nested_anim = nested_animations[0];
  auto* nested_effect = To<KeyframeEffect>(nested_anim->effect());
  EXPECT_EQ(nested_clone, nested_effect->EffectTarget());
  EXPECT_EQ(outer_use, nested_effect->target());

  // Orphan the <use> clones and re-verify target() and
  // document.getAnimations().
  use->setAttribute(svg_names::kHrefAttr, AtomicString("#rect2"));
  outer_use->setAttribute(svg_names::kHrefAttr, AtomicString("#rect2"));
  GetDocument().UpdateStyleAndLayoutTree();
  EXPECT_FALSE(direct_clone->isConnected());
  EXPECT_FALSE(nested_clone->isConnected());
  EXPECT_EQ(use, use_effect->target());
  EXPECT_EQ(outer_use, nested_effect->target());
  EXPECT_EQ(1u, GetDocument().getAnimations().size());
  {
    DummyExceptionStateForTesting exception_state;
    use_anim->commitStyles(exception_state);
    EXPECT_TRUE(exception_state.HadException());
    EXPECT_EQ(ToExceptionCode(DOMExceptionCode::kNoModificationAllowedError),
              exception_state.Code());
  }
}

TEST_F(AnimationSimTest,
       CommitStylesInDisplayLockedSubframeFromResizeObserver) {
  SimRequest main_resource("https://example.com/main.html", "text/html");
  SimRequest sub_resource("https://example.com/sub.html", "text/html");
  LoadURL("https://example.com/main.html");
  main_resource.Complete(R"HTML(
    <div id="ro_box" style="width: 10px; height: 10px;"></div>
    <div id="box">
      <iframe id="sub" src="https://example.com/sub.html"
              style="width: 400px; height: 400px;"></iframe>
    </div>
    <div id="result"></div>
  )HTML");
  sub_resource.Complete(R"HTML(
    <style>
      #target, #hidden_target { position: relative; left: 0px; --b: 10px; }
    </style>
    <div id="host">
      <template shadowrootmode="open">
        <slot name="s1"></slot>
        <slot name="s2"></slot>
      </template>
      <div id="slotted" slot="s1"></div>
    </div>
    <div id="target"></div>
    <div id="hidden_target"></div>
  )HTML");
  Compositor().BeginFrame();

  Document* sub_doc =
      To<HTMLIFrameElement>(GetElementById("sub"))->contentDocument();
  ASSERT_TRUE(sub_doc);
  Element* target = sub_doc->getElementById(AtomicString("target"));
  ASSERT_TRUE(target);

  MainFrame().ExecuteScript(WebScriptSource(R"JS({
    const subDoc = document.getElementById('sub').contentDocument;
    const anim = subDoc.getElementById('target').animate(
        [{ left: 'var(--b)' }, { left: '30px' }],
        { duration: 1000, fill: 'forwards' });
    anim.pause();
    anim.currentTime = 500;

    const hiddenAnim = subDoc.getElementById('hidden_target').animate(
        [{ left: '0px' }, { left: '50px' }],
        { duration: 1000, fill: 'forwards' });
    hiddenAnim.pause();
    hiddenAnim.currentTime = 500;

    window.subAnims = { anim, hiddenAnim };
  })JS"));
  Compositor().BeginFrame();
  if (Compositor().NeedsBeginFrame()) {
    Compositor().BeginFrame();
  }

  GetElementById("box")->setAttribute(
      html_names::kStyleAttr, AtomicString("content-visibility: hidden"));
  Compositor().BeginFrame();
  ASSERT_TRUE(sub_doc->View()->IsDisplayLockThrottled());
  ASSERT_TRUE(target->GetLayoutObject());

  MainFrame().ExecuteScript(WebScriptSource(R"JS({
    const subDoc = document.getElementById('sub').contentDocument;
    const target = subDoc.getElementById('target');
    const hiddenTarget = subDoc.getElementById('hidden_target');
    const roBox = document.getElementById('ro_box');
    const ro = new ResizeObserver(() => {
      ro.disconnect();
      subDoc.getElementById('slotted').slot = 's2';
      target.style.setProperty('--b', '20px');
      window.subAnims.anim.commitStyles();
      hiddenTarget.style.display = 'none';
      let hiddenError = 'none';
      // commitStyles() must flush display: none and throw InvalidStateError.
      try {
        window.subAnims.hiddenAnim.commitStyles();
      } catch (e) {
        hiddenError = e.name;
      }
      document.getElementById('result').textContent = hiddenError;
    });
    ro.observe(roBox);
    roBox.style.width = '20px';
  })JS"));
  Compositor().BeginFrame();

  EXPECT_EQ("InvalidStateError", GetElementById("result")->textContent());
  EXPECT_EQ("25px", target->style()->getPropertyValue("left"));
  EXPECT_FALSE(sub_doc->IsSlotAssignmentDirty());
  EXPECT_TRUE(sub_doc->View()->ShouldThrottleRenderingForTest());
}

}  // namespace blink
