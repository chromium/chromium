# Readability tools

`../src/` contains Chromium's locally modified version of Mozilla's
`Readability.js` and `Readability-readerable.js`. These scripts are used by
the DOM Distiller component to extract the main content of web pages for
Reader Mode.

Crowbar rebuilds `../src/` from upstream and `../patches/`, so the next build
overwrites hand edits there. To change the code, edit `../src/`, test it with
the tool below, then save the edit as a new patch from the chromium/src root:

```bash
git diff --relative=third_party/readability --src-prefix=a/ --dst-prefix=b/ \
  -- third_party/readability/src > third_party/readability/patches/NNNN-name.patch
```

Give the patch a header that says what it does and why. List it last in
`../copy.bara.sky` and under Local Modifications in `../README.chromium`.
Commit the `src/` edit, the patch and both lists, then run
`crowbar build ./third_party/readability`. It must report `already up-to-date`.
More on patches is in
[crowbar-workflow.md](/docs/managing-third-party/crowbar-workflow.md#apply-and-maintain-patches).

Always ensure that regexes and common logic are kept in sync between
`Readability.js` and `Readability-readerable.js`.

## Running Upstream Tests

Upstream's test suite is not checked in. To run it against `../src/`, clone
upstream at the Revision in `../README.chromium` and copy the files over:

```bash
git clone https://github.com/mozilla/readability /tmp/readability
git -C /tmp/readability checkout <Revision from ../README.chromium>
cp third_party/readability/src/Readability*.js /tmp/readability/
cd /tmp/readability && npm install && npm test
```

Some tests fail on purpose, because of the changes listed under Local
Modifications in `../README.chromium`, for example the lead `<figure>` that
Chromium adds to the content.

## Readability Debugging Tool

This directory provides `run_readability.cjs`, a lightweight command-line
script to test and debug the distillation logic against arbitrary HTML files
without needing a full Chromium build.

### Prerequisites

The runner requires `jsdom` to simulate a browser environment in Node.js. To
install it locally within this directory (without committing to the tree), run:

```bash
cd third_party/readability/tools
npm install --prefix . jsdom
```

### Usage

Run the script using `node` (specifically `.cjs` for CommonJS compatibility).

**Tip:** Save your test page as `input.html` and distilled results as
`output.html` in this directory. These filenames are already ignored by git.

```bash
cd third_party/readability/tools
node run_readability.cjs input.html output.html
```

*   `<input.html>`: Path to the raw HTML file you wish to distill.
*   `[output.html]`: (Optional) Path to save the distilled HTML content.
    If omitted, content is printed to standard output.

### Capturing Debug Output

Readability's internal debug logs (which trace scoring and node removal) are
printed to `stderr` during execution. Capture them by redirecting output:

```bash
node run_readability.cjs input.html output.html 2> debug.log
```

### AI-Assisted Debugging

This script is ideal for command-line AI agents (like Gemini CLI) to
autonomously test distillation fixes:
1. Obtain the raw HTML of the problematic page.
2. Run `run_readability.cjs input.html output.html 2> debug.log`.
3. Analyze `debug.log` to understand node scoring or regex matching.
4. Modify `../src/Readability.js` and re-run to verify the fix.
5. Save the change as a patch (see above).

### Caveats
*   **No JavaScript Execution:** `jsdom` does not execute scripts. `<noscript>`
    tags may be treated as active content.
*   **Post-processing:** This script *only* runs `Readability.js`. Downstream
    Chromium post-processing steps are not applied.
*   **No Shadow DOM:** In production, `web_distiller.js` runs
    Readability over a *flattened-tree* clone so that content inside open
    shadow roots is visible. `jsdom` has no shadow DOM and this script clones
    nothing, so a page whose article body lives inside a web component will
    distill differently here than it does in Chrome.
