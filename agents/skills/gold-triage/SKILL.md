---
name: gold-triage
description: >-
  Triage Skia Gold failures ("Untriaged or negative image", "Skia Gold reported
  failure for RenderTest", or pixel/render baseline mismatches) in Chromium CI
  and CQ builds: compare against positives, present Gold diff links and an
  optional self-contained HTML report, and triage only after user approval. Use
  when a render or pixel test fails on Skia Gold or the user shares a Gold
  /detail, /diff, or /cl/ link. Don't use for other test failures.
---

# Skia Gold triage for Chromium render and pixel tests

Script paths below are relative to this skill directory.

> [!IMPORTANT] Triage is an externally visible write to a shared baseline.
> **Never triage (approve, reject, or reset) without explicit user approval.**
> Analyze, show diffs/links (or an HTML report), recommend, then wait. Use
> `--dry-run` to show the payload first.

## Platforms and corpora

The scripts work for any corpus on the `chrome` Gold instance (the default in
`build/skia_gold_common/skia_gold_session_manager.py`). The scripts default to
`android-render-tests`; pass `--corpus` (or `"corpus"` in a manifest) for
others. A wrong corpus returns no data rather than an error.

- Android render tests (`RenderTestRule`): `android-render-tests`, or
  `android-render-tests-internal` (`ui/android/.../RenderTestRule.java`).
- Desktop/views gtest pixel tests (`SkiaGoldPixelDiff`): `gtest-pixeltests`
  (`ui/base/test/skia_gold_pixel_diff.cc`). Respect fuzzy matching keys
  (`image_matching_algorithm`, `fuzzy_max_different_pixels`) and
  `disallow_triaging` in `paramset`. For Kombucha `Screenshot` /
  `DialogBrowserTest` tests that bake `baseline_cl` into the test name, an
  intentional UI change must also bump `baseline_cl` / `set_baseline` in C++
  (and note `pixel_browser_tests` / `pixel_interactive_ui_tests` precommit
  tryjobs may pass `--bypass-skia-gold-functionality`, surfacing new goldens on
  Windows CI instead; see [pixel-test](../pixel-test/SKILL.md)).
- GPU pixel tests: `chrome-gpu` (`content/test/gpu/gpu_tests/`
  `skia_gold_integration_test_base.py`,
  `docs/gpu/gpu_pixel_testing_with_gold.md`). Gold also lists a
  `chrome-gpu-gtest` corpus. Neither has been live-tested end-to-end with these
  scripts yet.

Section 4 covers Android-specific behavior. The rest is general.

Instances:

- `https://chrome-public-gold.skia.org`: the default. Public corpora are
  readable without auth.
- `https://chrome-gold.skia.org`: pass `--internal`. It needs a Google account
  with access.

Triage needs a token
(`luci-auth login -scopes https://www.googleapis.com/auth/userinfo.email`) and
an account that is allowed to triage on that instance.

## Workflow

1. **Collect the failures.** Run
   `scripts/result_links.py <build_id> [<build_id> ...]` (one or more CI or CQ
   Buildbucket IDs, e.g. from `bb ls` or the build page). It merges failed
   results across builds by `(test, corpus, digest)`: reading `summaryHtml`
   directly on CI, falling back to ResultDB `snippet`/`Test Log` artifacts for
   Desktop `gtest-pixeltests`, and reading Swarming shard stdout when CQ tryjobs
   put only `/cl/gerrit/<cl>` in `summaryHtml`. It sets `"flaky": true` when the
   same `(build, testId)` also had a `PASS` result on retry, sets
   `"exonerated": true` when exonerated in ResultDB, and omits single-CL `"cl"`
   pinning when a digest is flaky, exonerated, or spans multiple CLs. Then check
   current `status` and `trace_summary` with
   `scripts/gold_api.py details --manifest links.json` (adding `--cl <id>` for
   unexonerated, non-flaky single-CL tryjobs) and drop digests already
   `positive` or `negative`: other people triage in parallel.

2. **Verify HEAD status & find a reference positive** for each untriaged digest:

   - **Check `trace_summary` and `"flaky"` before considering approval:**
     - If `result_links.py` marked `"flaky": true` or `details` reports
       `trace_summary.flaky_on_main: true`, the test already passes with an
       existing positive on retry — **never approve**; recommend `negative` or
       fixing the test.
     - For `main`-baseline triage, check `trace_summary.at_head` (and the latest
       completed CI build via `bb ls`). If `at_head: false` (e.g. `recent` went
       `["this", ..., "positive"]`), the culprit CL was already reverted or the
       test flaked — **never approve**; verify `git log` for a revert.
   - If the user gave a Gold `/diff?...&left=<d1>&right=<d2>` URL, check both
     digests with `details` (`https://<host>/img/images/<d>.png` stays
     downloadable even after a digest ages out of Gold's window).
   - Otherwise start with `details`: its `closest` field is Gold's own closest
     positive (and negative), with `pixelDiffPercent` and `dimDiffer`. Gold
     leaves `closest` empty (`{}`) when a digest is outside Gold's current
     window, when all of its traces carry `ignore: ["1"]` (e.g. disabled tests
     on reviver bots or unsupported configs), or before a fresh CL digest is
     indexed, and a different-size image can win — always verify it.
   - `scripts/gold_api.py digests <test>` lists the digests in Gold's current
     window (without status); `scripts/gold_api.py details <test> <d>` shows
     `status`, `paramset` (device/OS keys), `triage_history`, and
     `trace_summary` (pass `--cl <id>` for CL-only digests).
   - `details` returns empty fields (and warns) for digests outside Gold's
     current window; their status is unknown, so don't treat them as positives.
   - Prefer a positive of the same test name with the same image size. If the
     test has no positive (for example after a `.rev_N` bump), compare against
     the previous revision's positives and set `positive_test` in the manifest.
     A revision bump means someone intended the change. If no positive can be
     found, say so and send the image for human review.

3. **Compare and present diffs.** Run
   `scripts/compare_pair.py pos.png unt.png [--diff-out d.png --composite cmp.png]`
   to get sizes, content bounding boxes, top-aligned and content-aligned pixel
   diffs, and exact (no-fuzz) diff stats. See section 3 for more ImageMagick
   checks.

   - **Default (works immediately from any laptop or remote session):** Always
     include clickable Skia Gold `/diff` links
     (`https://<host>/diff?grouping=name%3D<test>%26source_type%3D<corpus>&left=<pos>&right=<unt>`,
     or `/detail?...&digest=<unt>` when no positive exists, adding
     `&changelist_id=<cl>&crs=gerrit` for CL-only digests) alongside the
     `compare_pair.py` metrics. If your client renders images or markdown
     artifacts inline, embed `--composite` PNGs too.

   - **Optional HTML report (`scripts/make_report.py`):** Useful for larger
     batches, subtle sub-1% fuzz diffs that need pixel-level zoom, or flicker
     comparison. Write a manifest (JSON list):

     ```json
     [{"test": "Suite.name.rev_N", "untriaged": "<d>", "positive": "<d>",
       "corpus": "android-render-tests", "untriaged_label": "CI build 123",
       "positive_label": "rev_N positive", "note": "your analysis",
       "positive_test": "optional; Suite.name.rev_N-1 if positive is from it",
       "cl": "optional; Gerrit CL number for tryjob Gold links"}]
     ```

     Use `"positive": null` for new tests or when no positive exists. Generate
     the read-only, self-contained HTML file (all PNGs base64-embedded):

     ```bash
     scripts/make_report.py manifest.json -o /tmp/gold/report/report.html \
       --title "Suite: N untriaged images" --cache-dir /tmp/gold/cache
     ```

     For many images, split into two reports: low-risk approvals vs. items
     needing review, sorted high to low risk (section 5).

     Deliver the single HTML file in whichever way fits the user's environment
     (don't assume a local browser on the workstation):

     - If your environment has a static-hosting tool or HTML artifact viewer,
       offer to publish/attach it there (ask before uploading externally).
     - On a local machine, open `report.html` directly or serve only the report
       directory on loopback
       (`cd /tmp/gold/report && python3 -m http.server 4653 --bind 127.0.0.1`
       and share `127.0.0.1:4653/report.html`, avoiding `localhost`).
     - From a laptop over SSH, mention
       `scp <workstation>:/path/to/report.html .` or
       `ssh -L 4653:127.0.0.1:4653 <workstation>` with the loopback URL.

4. **Recommend** approve or review for each group, flagging high-risk diffs
   (section 5), and **wait for the user's decision**.

5. After explicit approval, triage (section 1) — `--manifest` re-checks each
   digest's current `status`, skips any already triaged in parallel, and sends
   one multi-delta request — then verify with `details`.

## 1. Gold API (`scripts/gold_api.py`)

```bash
G=scripts/gold_api.py
scripts/result_links.py <build_id> [<b2> ...]   # CI or CQ build Gold failures
$G digests  "<test>" [--corpus C]               # digests in current window
$G details  "<test>" <digest> [--cl N] [--full] # status, paramset, history
$G details  --manifest manifest.json [--cl N]   # parallel batch details
$G download <digest> out.png                    # no auth; verifies PNG magic
$G --internal details "<test>" <digest>         # chrome-gold.skia.org
$G triage "<test>" <digest> positive --dry-run           # print payload only
$G triage "<test>" <digest> positive --yes               # main baseline
$G triage "<test>" <digest> positive --cl 1234567 --yes  # CL baseline
$G triage --manifest approve.json positive [--cl N] --yes  # multi-delta batch
```

- **CL vs. main baseline.** Without `--cl`, the triage goes to the main baseline
  (`POST /json/v3/triage`; exits non-zero unless Gold returns `status: "ok"`).
  Digests produced only by a tryjob belong to that CL's baseline (`triage`
  refuses manifests carrying `"cl"` unless a matching `--cl` is passed
  explicitly). CI digests go to the main baseline.
- A `paramset` with `ignore: ["1"]` means ignore rules hide those traces from
  the untriaged views. Triage still changes their expectations.

## 2. Pair comparison (`scripts/compare_pair.py`)

```bash
scripts/compare_pair.py pos.png unt.png
scripts/compare_pair.py pos.png unt.png --diff-out diff.png --composite cmp.png
```

It prints sizes, non-transparent bounding boxes, top-aligned AE and
content-aligned AE (both with 1% fuzz), and the exact diff: how many pixels
changed in RGB or alpha, the largest channel change (0-255) and the changed
region. It uses temporary directories, so concurrent runs are safe. It prefers
ImageMagick 7 `magick` and falls back to ImageMagick 6 (`convert`, `compare`,
`identify`).

If the AE is 0 at 1% fuzz but the digests differ, the change is below the fuzz
and invisible side by side. Use the exact diff to find it (in the report: "Every
changed pixel" and the zoomed region). A few pixels changed by 1-2/255 along an
edge, such as an icon's anti-aliasing, is rendering noise.

## 3. Dissecting differences with ImageMagick

```bash
magick identify -format "%w x %h\n" img.png                  # canvas size
magick img.png -alpha extract -bordercolor black -border 1 -format "%@\n" info:  # content bbox (+1,+1 border offset)
magick img.png -crop 1x1+X+Y -format "%[pixel:p{0,0}]\n" info:   # sample a pixel
magick compare -alpha set -metric AE -fuzz 1% a.png b.png null:  # differing pixels
# What changed between two states of the same run:
magick before.png after.png -compose difference -composite -threshold 1% -format "%@\n" info:
```

Night-mode captures often have a transparent background and look broken (light
text on white) in a plain image viewer. Flatten them onto mid-grey before
eyeballing: `magick img.png -background '#808080' -flatten out.png`. The report
already draws a checkerboard behind images.

Before explaining a **size difference**, measure it across configs. List all
digests of the test, read each one's device/OS keys from `details`, download
them and compare sizes and bboxes (most CI screenshots are opaque, so their bbox
is the whole canvas). Then find where the size changes, and check whether a
Chrome-side change explains it on every config.

## 4. Android render tests

- **Only supported configs fail.** `RENDER_TEST_MODEL_SDK_CONFIGS` in
  `build/android/pylib/local/device/local_device_instrumentation_test_run.py`
  lists the device model/SDK pairs where a Gold mismatch fails the test (e.g.
  `'sdk_gphone64_x86_64': [32, 36]`, so API 36 emulator builders such as
  `android-16-x64-rel` fail). Elsewhere — and on builders that pass
  `--skia-gold-consider-unsupported`, including `-dbg` builders and
  preview/canary OS builders whose `ro.build.version.sdk` still matches a
  supported SDK — results are uploaded with `ignore: ["1"]` and mismatches do
  not fail the test unless it calls `setFailOnUnsupportedConfigs(true)`. So
  "fails only on one config" usually means "that is the only supported config it
  ran on".
- **Release vs. debug drawables.** Release builds convert PNG resources to
  lossless WebP (`png_to_webp` in `build/config/android/config.gni`), so a view
  that draws PNG drawables can render slightly differently between release and
  local/debug builds of the same config.
- **CQ Regression Test Selection (RTS).** CQ tryjobs with RTS
  (`rts_was_used: true`) often skip render tests when shared UI or theme code
  changes, so untriaged Gold mismatches frequently appear first on post-submit
  CI rather than on the CL's CQ run.
- Keys in `paramset`: `model`, `sdk_version`, `revision_description`,
  `bug_component`. The internal instance (`--internal`) shows more configs in a
  digest's paramset than the public one; use it when measuring across configs if
  you have access. Positives can have an empty paramset; date them with
  `triage_history`.
- **Distinguishing emulator-image drift from Chrome changes:** when a height
  delta appears only between older and newer `sdk_version`s on `sdk_gphone64`
  emulators, it reflects emulator window insets; when the same height delta
  appears across every SDK, it came from a Chrome change.

## 5. Risk rubric for recommendations

- **Approve (low risk):**
  - Differences within 1% fuzz, or text anti-aliasing only.
  - Size or offset changes explained by the config (window size, insets, popup
    width), with the same content.
  - The intended change of a revision bump, judged against the previous
    revision.
  - New tests that render what their name says.
- **Review (medium risk):** spacing or layout shifts, icon or background
  changes, or a sheet height change with the same content.
- **Negative / Do not approve (high risk):**
  - **Retry-masked flakes (`"flaky": true` or `flaky_on_main: true`)**: the test
    failed on one attempt and passed with an existing positive on retry — e.g.
    `@Batch` state leaks (night mode, sync passphrase), uncached
    `BooleanCachedFeatureParam` defaults (such as omnibox hint text), async
    image/avatar loads, or missing elements/red failure squares. **Never approve
    even if the diff lies outside the sub-view under test**; recommend triaging
    `negative` (so future triagers see `closest.neg` at `0%` diff) and fixing
    the test.
  - **Reverted culprits (`trace_summary.at_head: false`)**: the `main` trace
    already returned to a `positive` digest at HEAD after a revert; recommend
    triaging `negative` or leaving untriaged.
  - Missing or extra UI elements (a settings row, a button).
  - Changed navigation affordances (close vs. back).
  - Changes in what the test exists to check (e.g. padding in an edge-to-edge
    test).
  - A revision with no positive on any config, unless you can confirm the intent
    from the CL that bumped it.

## 6. Checklist before recommending approval

- [ ] **Not a retry-masked flake or reverted culprit:** `"flaky"` is not `true`
  in `result_links.py`, and for `main`-baseline triage `trace_summary` shows
  `at_head: true` and `flaky_on_main: false` (cross-checked against the latest
  completed CI build).
- [ ] Size and offset deltas are explained: you measured across configs and, for
  Android, checked the supported configs.
- [ ] The feature under test renders correctly. Sample key pixels and diff
  before/after states.
- [ ] The same untriaged digest recurs across runs, so the test isn't flaky:
  compare the digests from the last 2-3 builds. Different digests (or image
  heights) for the same test mean a timing problem; get it fixed instead of
  approving every variant.
- [ ] Main vs. CL baseline is decided.
- [ ] The user has explicitly approved the triage.
