---
name: crossbench-runner
description: >-
  Assists developers in configuring, executing, and analyzing Crossbench
  benchmarks (native commands and web-tests) in Chromium. Use when asked how to
  run Crossbench, browser_startup, web-tests, or Pinpoint Crossbench jobs, or
  where to find trace/CSV performance results.
---

# Crossbench Benchmark Runner

Use this skill when a developer asks for help running a Crossbench benchmark or
finding its results.

### 1. Determining the Runner Type

Crossbench tests in Chromium use one of two runners: **Native Benchmarks**
(`cb.py`) or **Web-Test CUJs** (`run.py`). Use the inventory and rules below to
identify the runner immediately without searching the repository.

#### A. Known Test Inventory

- **Native Benchmarks (`third_party/crossbench/cb.py`)**: Standard synthetic
  press suites, microbenchmarks, and core page-load/startup harnesses:
  - *Press & Synthetic*: `speedometer` (`speedometer_3.1`, `speedometer_3.0`,
    `speedometer_2.1`, `speedometer_main`), `jetstream` (`jetstream_3.0`,
    `jetstream_2.2`, `jetstream_main`), `motionmark` (`motionmark_1.4`,
    `motionmark_1.3`), `webxprt5`
  - *Startup & Page Load*: `browser-startup`, `loadline2-phone`,
    `loadline2-tablet`, `loadline-phone`, `loadline-tablet`, `loading`
  - *Resource, AI & Other*: `memory`, `powerline`, `web-power`, `blink-ai`,
    `webai`, `embedder`, `devtools-frontend`, `manual`
- **Web-Test CUJs**
  (`third_party/crossbench-web-tests/cuj/crossbench/runner/run.py`): Multi-step
  Critical User Journeys (CUJs) and interactive app/site workflows driven by
  `.page-config.hjson` action blocks:
  - *Google Workspace*: `docs`, `docs-tab-switches`, `sheets`, `slides`,
    `gmail`, `classroom`, `drive-cleanup`
  - *Conferencing & RTC*: `meet`, `meet-note`, `heavy-meet-note`,
    `meet-share-note`, `local-conference`, `videocall`, `rtc-peer-connection`
  - *Media & Social*: `youtube`, `youtube-watch-browse`, `tiktok`, `video-drm`,
    `video-drm-seek`, `video-seek`, `video-playback-*`
  - *Browsing & Stress*: `browsing`, `browsing-multitab`,
    `browsing-multiwindow`, `simultaneous-load`, `open-close`, `tab-stress`,
    `cpu-stress`, `memory-pressure`, `gpu-swap`, `click-input-latency`,
    `typing-input-latency`, `page-click`, `page-scroll`, `internet-speed-test`

#### B. Disambiguation & Naming Rules

- **Overlapping Names (Avoid Naive Repo Search)**: Several native benchmarks
  (`browser-startup`, `speedometer_*`, `jetstream_*`, `motionmark_*`,
  `loadline*`, `memory`, `web-power`, `webxprt5`) also have wrapper directories
  under `third_party/crossbench-web-tests/`. **Always default to Native
  (`cb.py`)** for these tests unless the user explicitly mentions `web-tests`,
  `CUJ`, `run.py`, `--variants`, or `--secrets`.
- **Name Normalization**: Users often reference Chromium bot config names or
  underscores (e.g., `browser_startup` or `browser_startup.crossbench` from
  `bot_platforms.py`). Map these to the canonical Crossbench CLI name (e.g.,
  `browser-startup` for `cb.py`).
- **CLI Discovery (For Unknown Tests or Variants)**: Instead of grepping the
  repo, query the runners directly to list valid names, stories, or variants:
  - List all Native Benchmarks and aliases:
    `vpython3 third_party/crossbench/cb.py describe benchmarks`
  - Inspect stories and options for a specific Native Benchmark:
    `vpython3 third_party/crossbench/cb.py describe benchmark <name>`
  - List all Web-Test CUJs and their available `--variants`:
    ```bash
    vpython3 third_party/crossbench-web-tests/cuj/crossbench/runner/run.py \
      --list
    ```

#### C. Runner Commands

**Native Benchmarks (e.g., `browser-startup`, `speedometer_3.1`)**

- **Path**: `third_party/crossbench/cb.py`
- **Command**:
  ```bash
  vpython3 third_party/crossbench/cb.py <benchmark_name> \
    --browser=chrome \
    --repeat=1
  ```

**Web-Tests (e.g., `heavy-meet-note`, `docs`)**

- **Path**: `third_party/crossbench-web-tests/cuj/crossbench/runner/run.py`
- **Command**:
  ```bash
  cd third_party/crossbench-web-tests/cuj/crossbench/runner/
  vpython3 run.py --platform local --tests <test_name> \
    --variants <variant_name>
  ```

### 2. Troubleshooting Local Execution (CloudTop / Linux Desktop)

If the developer encounters crashes running locally, check for these common
environmental limitations:

- **No Display / Headless Crash**: If the browser exits immediately
  (`Could not start WebDriver: session not created: Chrome instance exited`),
  they are likely on a headless VM or missing display environment variables.
  Tell them to:
  - Pass `--headless` (or `--browser=chrome-headless`) for functional smoke
    checks. For `browser-startup` (where `--headless` bypasses normal
    `BrowserView` and compositor presentation callbacks), run headed inside an
    `xvfb-run` subshell with a window manager and forward `--ozone-platform=x11`
    after `--` (or in `browser.config.hjson`):
    ```bash
    xvfb-run -a -s "-screen 0 1920x1080x24" sh -c \
      "openbox & vpython3 third_party/crossbench/cb.py browser-startup ... -- --ozone-platform=x11"
    ```
  - When running headed on CloudTop/CRD with an active session, export
    `WAYLAND_DISPLAY=wayland-0 XDG_RUNTIME_DIR=/run/user/$(id -u)` (or `DISPLAY`
    for X11).
- **Unsupported `downloads` Probe**: The `downloads` probe is only supported on
  Android and ChromeOS. If running on local Linux/Mac, it will throw
  `NotImplementedError: Probe(DownloadsProbe): Unsupported browser`. Advise them
  to pass `--no-probe=downloads` on the CLI or use a custom `probe-config.hjson`
  that omits the `downloads` probe (or override the template inheritance).
- **Hanging `screenshot` Probe**: If the test hangs indefinitely on a
  VM/CloudTop, the `screenshot` probe is likely waiting for `gnome-screenshot`
  (which requires a physical GNOME desktop). Advise them to pass
  `--no-probe=screenshot` or remove the `screenshot` probe from their config.

### 3. Analyzing the Results

When the developer asks where to find the data after a successful run, guide
them to the `third_party/crossbench/results/` directory generated at the end of
the execution.

**Aggregated Results (High Level)**

- Located at `third_party/crossbench/results/latest/cb.results.json`.
- This file contains merged statistical summaries (min, max, average).
- *Warning*: The generic `trace_processor` probe strips story metadata
  (`cb_story`) during JSON aggregation. Do not rely on this file if you need
  metrics separated by individual stories (e.g., `blank` vs. `newtab`).

**Unmerged Metrics (By Story)**

- To see exact timings separated by story, look at the raw Trace Processor CSVs
  (note that there is no `output/` intermediate directory).
- **Path**:
  `third_party/crossbench/results/latest/trace_processor/<metric_name>.csv`.
- This file retains the `cb_story` and `cb_run` columns, allowing developers to
  see exact latencies for each scenario and repetition.

**Perfetto Traces (For UI Inspection)**

- The raw `.pb.gz` traces are saved per-browser, per-story, per-repetition, and
  per-cache-temperature (`0_default`).
- **Path**:
  `third_party/crossbench/results/latest/<browser_dir>/stories/<story_name>/<repetition>/0_default/perfetto.trace.pb.gz`
  (convenience symlinks `first_run/` and `last_run/` are also created alongside
  the `<repetition>` directories, e.g.,
  `.../stories/<story_name>/first_run/0_default/perfetto.trace.pb.gz`).
- Advise the developer to download this file and open it in
  `https://ui.perfetto.dev/` to debug trace events manually.

### 4. Advanced Configuration Tips

- **Multi-Arm Comparisons**: Developers can define multiple browsers/variants in
  a `browser.config.hjson` file and pass it via `--browser-config`. Crossbench
  natively interleaves the runs and outputs a comparative JSON report. Note:
  `--browser` and `--browser-config` are mutually exclusive in the CLI.
- **Startup & Instant Events in SQL**: Avoid using `paint.ts - min(ts)` in
  `trace_processor` SQL queries to measure startup latency, as `min(ts)`
  reflects when tracing started rather than browser startup. Instead, prefer
  recording Chromium UMA histograms via the `org.chromium.histogram_sample`
  Perfetto data source and querying `chrome_histogram_sample.sample` from
  `slice` + `args` (as done in
  `third_party/crossbench/config/benchmark/browser_startup/probe.hjson`). Only
  use timestamp deltas (`paint.ts - start.ts`) when an explicit start slice
  exists in the trace rather than querying the `dur` column on instant events
  (which have `dur = 0`).

### 5. `browser-startup` A/B Benchmarking Best Practices

When running `browser-startup` locally to compare browser binaries or feature
flags:

- **Verify Release Build Settings**: Before benchmarking, check `gn args` in the
  target output directory to ensure `is_debug = false` and
  `dcheck_always_on = false`. Debug or DCHECK-enabled builds add significant
  variance and overhead to startup paths.
- **Story Selection & Isolation**: `story.hjson` defines `newtab_startup`,
  `blank_startup`, `google_startup`, and `new_window`. `browser-startup` enables
  `--separate` by default (`*_startup` stories launch directly to
  `startup_urls`; `new_window` opens a second window whose Window-2 metrics use
  `new_window_*.csv`). Filter with `--stories=<name>`.
- **Avoid Skipping `fieldtrial_testing_config.json` Studies**: Passing
  `--enable-features` / `--disable-features` for any feature in a
  `testing/variations/fieldtrial_testing_config.json` study (with
  `--enable-field-trial-config` / `--enable-field-trials`) skips the entire
  study, dropping sibling features and params. For desktop InitialWebUI, pass
  `--initial-webui-features=enabled` symmetrically on **both** local A/B arms
  (after `--` or in `browser.config.hjson`): it expands `kInitialWebUIFeatures`
  before Variations (superseding `WebUIReloadButtonStudy`) while preserving
  explicit feature overrides.
- **Keep Verbose Trace Categories Off During Timing Runs**: Do not enable
  high-frequency categories (`"browser"`, `--trace-startup=*`) during A/B timing
  runs—extra instrumentation skews startup latency. Keep default `probe.hjson`
  categories for timing; add extra ones only when profiling.
- **Bypass Local Environment Checks**: Pass `--env-validation=warn` when running
  on local workstations or CloudTop VMs so Crossbench does not abort on running
  background processes or CPU governors.
- **Prevent Hardlink (`cp -al`) Binary Aliasing**: When snapshotting a baseline
  build directory using hardlinks (`cp -al out/Release out/Release_Base`),
  always run `rm -f out/Release/chrome` before rebuilding the experiment arm and
  verify distinct inodes (`ls -li out/Release_Base/chrome out/Release/chrome`)
  so both arms do not point to the same binary.
- **Separate Cold Run `0` from Warm Runs `1..N-1`**: Even though every
  repetition uses a fresh `--user-data-dir` under `0_default`, repetition `0`
  (`cb_run == 0`) is an OS page-cache, dylib, and GPU shader cold start
  (`~20-30%` slower), whereas repetitions `1..N-1` (`cb_run >= 1`) reflect warm
  OS-cache runs. Separate `cb_run == 0` from `cb_run >= 1` (or use paired
  per-repetition diffs matched by `cb_run`) when computing steady-state medians
  and comparing traces.
- **Account for Startup Bimodality**: Local and bot startup paint metrics
  exhibit a bimodal distribution (`~9%` relative stddev). Run `--repeat=30` to
  `100` and compare medians (`P50`), `P90`, Hodges-Lehmann estimators, or paired
  per-repetition diffs matched by `cb_run` across interleaved runs rather than
  relying on small-N means.
- **Startup Guardrail Metrics & CPU vs. Screen `FirstPaint`**:
  `Startup.BrowserWindow.FirstPaint` (`browser_window_first_paint_ms`) is
  recorded in `BrowserView::PaintChildren` when CPU display-list recording
  (`LayerTreeHost::DoUpdateLayers`) finishes—not when pixels appear on screen.
  On macOS (`mac-m1-pro-perf`), an async scheduling race between
  `VizCompositorThread` `CVDisplayLink` initialization (`WindowServer` RPC) and
  `CrBrowserMain`'s `BrowserCrApplication::sendEvent` can shift CPU `FirstPaint`
  by `~25-30 ms` between bimodal clusters while actual screen presentation
  shifts by `<0.5 VSync`. Always cross-check these `probe.hjson` guardrail UMA
  histograms (the `"initial_webui"` category, formerly `"waap"`, enables
  matching async slices; check
  `SubmitCompositorFrameToPresentationCompositorFrame` separately via viz
  traces):
  - `InitialWebUI.Startup.BrowserWindow.FirstPaint`
    (`initial_webui_browser_window_first_paint.csv`; screen presentation in
    `BrowserView::OnFirstPresentation`),
  - `InitialWebUI.Startup.ReloadButton.FirstContentfulPaint`
    (`reload_button_fcp.csv`; `InitialWebUI` + `WebUIReloadButton` only), and
  - `Startup.FirstWebContents.NonEmptyPaint3`
    (`first_web_contents_non_empty_paint.csv`; main web contents paint).
- **Default ChromeDriver Isolation**: Note that ChromeDriver automatically
  passes `--disable-extensions`, `--disable-sync`, and creates a fresh temporary
  `--user-data-dir` per run by default.

### 6. Chromium Infrastructure Integration (Shard Maps)

When a Crossbench benchmark is added or modified in Chromium's
`tools/perf/core/bot_platforms.py` or its `schedule` CSV files, the changes will
not reach the swarming bots automatically.

- **Required Action**: You must regenerate the JSON shard maps by running
  `vpython3 tools/perf/generate_perf_sharding.py update -o` (and verify with
  `validate`) from the Chromium root. The resulting JSON changes in
  `tools/perf/core/shard_maps/` must be included in the CL.

### 7. Pinpoint & Trybot Executions

- **Launching `browser_startup.crossbench` Pinpoint Jobs**: Supported directly
  on `linux-r350-perf`, `mac-m1-pro-perf`, and `win-10-perf` (shard-map defaults
  in `tools/perf/core/bot_platforms.py`: `--repeat=10`,
  `--enable-field-trials=benchmarking`,
  `--extra-browser-args=--initial-webui-features=enabled`):
  ```bash
  pinpoint experiment-telemetry-start \
    -benchmark=browser_startup.crossbench -story=default -attempts=10 \
    -cfg=linux-r350-perf,mac-m1-pro-perf,win-10-perf \
    -base-commit=<sha> -exp-commit=<sha> -exp-patch-url=<cl_url>
  ```
  - `-attempts=10` gives 90 warm runs/story but `<= 10` Cold Run `0`
    (`cb_run == 0`) samples across all bots; use `-attempts=20+` for cold or
    stratified `win-10-perf` runs.
  - Put extra Crossbench flags after `--` (applied to **both** arms—use a CL
    patch for arm-specific diffs), wrapping raw Chrome switches in
    `--extra-browser-args="..."` after `--` (e.g.,
    `... -- --disable-features=Foo --extra-browser-args="--my-switch"`). Because
    `--extra-browser-args` is additive, a second `--initial-webui-features=...`
    collides in Crossbench; override features with `--disable-features` /
    `--enable-features` instead.
- **Restricted / CI-Only Bots (Other Benchmarks)**: For waterfall bots returning
  "No props found" / "Bot invalid", use an equivalent Pinpoint bot (e.g.,
  `mac-m1_mini_2020-perf`), a perf trybot (`linux-perf-rel`), or CAS traces
  below (these lack `browser_startup.crossbench` shard-map defaults).
- **Analyzing Pinpoint Results (`bot_id` Pairing & Stratification)**:
  1. Fetch job metadata and per-attempt CAS traces / CSVs:
     ```bash
     pinpoint get-job -name=<job_id> -json > <out_dir>/job.json
     pinpoint get-job -name=<job_id> -download-artifacts -work-dir=<out_dir>
     ```
  2. Pair strictly across physical Swarming `bot_id`s (`bot` in `job.json`)
     succeeding in **both** arms—aggregating per `(bot_id, story, arm)` when
     attempt counts differ—never comparing unpaired (`N_A != N_B`) medians or
     positionally zipping Pinpoint's `results2` arrays after a failed attempt.
  3. Separate Cold Run `0` (`cb_run == 0` per attempt) from Warm Runs `1..N-1`
     (Section 5) and compute paired diffs and cluster-bootstrap 95% CIs grouped
     by `bot_id` (keeping all stories on a bot in one cluster for cross-story
     summaries).
  4. On heterogeneous pools like `win-10-perf` (`< 1 s` fast-disk vs.
     multi-second slow-disk), stratify strictly by external/pre-treatment
     arm-independent metadata (Swarming hardware/disk dimensions or prior A/A
     history—never baseline-arm latency alone, nor within-job combined latency
     when counts or variances differ across arms) and run an A/A job to bound
     cold-run noise.
- **Verify CI Step Execution (`--ignore-benchmark-exit-code`)**: ChromiumPerf
  testers pass `--ignore-benchmark-exit-code`, leaving the top-level step green
  even if Crossbench crashed (`Duration: N/A`). Check per-benchmark duration,
  `benchmark_log.txt`, and `skia_results.json` upload on any companion
  `-processor-perf` builder.
- **Fetching CI Bot Perfetto Traces via CAS**: To inspect traces from a CI
  waterfall regression on a restricted bot without Pinpoint:
  1. Query the build steps and properties to locate the Swarming task ID for the
     benchmark shard: `bb get <build_id> -A -json` (or
     `bb get <build_id> -steps -json`)
  2. Fetch the task's CAS output root digest:
     `swarming collect -server https://chrome-swarming.appspot.com -task-summary-json summary.json <task_id>`
  3. Download the isolated artifacts:
     `cas download -cas-instance projects/chrome-swarming/instances/default_instance -digest <hash>/<size> -dir <out_dir>`
     (where per-repetition `perfetto.trace.pb.gz` and `trace_processor/*.csv`
     files are preserved under `<benchmark>/output/`).

### 8. Common Trace Processor Gotchas

- **Missing Trace Events (Empty CSVs)**: If a `trace_processor` SQL query
  returns empty results, the event was likely dropped by Perfetto. Verify that
  the event's category (e.g., `startup`) is explicitly listed in the
  `enabled_categories` of the `perfetto` probe config.
- **Dashboard Story Merging**: `crossbench_result_converter.py` reads
  `trace_processor` query CSVs directly (not `cb.results.json` from Section 3),
  preserving `cb_story` while pooling `cb_run` per story (use CAS CSVs per
  Sections 5 & 7 for per-run analysis). JSON-only probes without `cb_story`
  still collapse into `"Default"` on Skia Perf (requiring separate
  `bot_platforms.py` registrations or a custom converter).
