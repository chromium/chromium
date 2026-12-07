# Top Chrome WebUI

This directory holds the infrastructure for integrating and preloading WebUIs in
Top Chrome (non-tab browser UI surfaces such as bubbles and side panels).

For a guide on WebUI preloading and prewarming trade-offs, profile and browser
context handling, and common edge cases, see
[Preloading and Prewarming WebUIs](/docs/webui/preloading_web_uis.md).

## Directory Overview

* **Configs and Controllers**:
  `top_chrome_webui_config.{h,cc}`, `top_chrome_web_ui_controller.{h,cc}`, and
  `untrusted_top_chrome_web_ui_controller.{h,cc}` define `TopChromeWebUIConfig`
  (process model, preloadability, engagement alias URL) and the controller
  base classes (`Embedder` interface, shared data-source helpers).
* **Embedding Wrapper**:
  `webui_contents_wrapper.{h,cc}` owns a Top Chrome `WebContents` (created or
  adopted via `WebUIContentsPreloadManager`), hooks up auto-resize, draggable
  regions, and modal dialog delegates, and manages reloads.
* **Preloading and Prerendering**:
  `webui_contents_preload_manager.{h,cc}`,
  `webui_contents_preload_state.{h,cc}`, and
  `webui_contents_prerenderer.{h,cc}` manage preloaded and spare prerendered
  `WebContents` (`WebUIContentsPreloadManager` holds at most one preloaded
  `WebContents` globally across profiles; `WebUIContentsPrerenderer` manages
  a single spare per consumer).
* **Candidate Selection**:
  `preload_candidate_selector.{h,cc}`,
  `profile_preload_candidate_selector.{h,cc}`, `preload_context.{h,cc}`, and
  `per_profile_webui_tracker.{h,cc}` choose which eligible WebUI to preload
  next based on usage signals and engagement.
* **Profile Helpers and Metrics**:
  `top_chrome_webui_profile.{h,cc}` and `top_chrome_webui_user_profile.{h,cc}`
  provide shared-profile helpers; `webui_contents_warmup_level.{h,cc}` and
  `webui_contents_warmup_level_recorder.{h,cc}` compute warmup levels for
  latency histograms; and `top_chrome_webui_metrics_mapping.{h,cc}` registers
  subprocess histogram name-mapping rules (`WebiumMetricsMapping`).
* **Test Support**:
  `webui_contents_preload_manager_test_api.{h,cc}` and
  `top_chrome_web_ui_controller_test_support.{h,cc}` expose preload state and
  test doubles for unit and browser tests.
