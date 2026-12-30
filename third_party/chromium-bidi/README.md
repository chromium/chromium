> [!NOTE]
> If you are viewing this on GitHub, the source was moved to [Chromium](https://chromium.googlesource.com/chromium/src/+/main/third_party/chromium-bidi). Please contribute there and [file issues on `crbug.com`](https://issues.chromium.org/issues/new?component=1608258).

# WebDriver BiDi for Chromium [![chromium-bidi on npm](https://img.shields.io/npm/v/chromium-bidi)](https://www.npmjs.com/package/chromium-bidi)

This is an implementation of the
[WebDriver BiDi](https://w3c.github.io/webdriver-bidi/) protocol with some
extensions (**BiDi+**)
for Chromium, implemented as a JavaScript layer translating between BiDi and CDP,
running inside a Chrome tab.

Current status can be checked
at [WPT WebDriver BiDi status](https://wpt.fyi/results/webdriver/tests/bidi).

## Performance Benchmarks

The project continuously monitors the performance and overhead of the WebDriver BiDi implementation.

- **Dashboard:** [Chromium-BiDi Performance Benchmarks](https://googlechromelabs.github.io/chromium-bidi/bench/)
- **Details:** Refer to [docs/benchmark.md](docs/benchmark.md) for detailed information about the benchmarking infrastructure, methodology, and statistical analysis.

Note that performance data can be sensitive to CI environment fluctuations, especially on macOS.

## BiDi+

**"BiDi+"** is an extension of the WebDriver BiDi protocol. The `goog:` commands
and events are described in [`src/protocol/goog.cddl`](src/protocol/goog.cddl),
which is the source of truth for their types. To add or change a `goog:` command
or event, edit the CDDL and regenerate the TypeScript and Zod definitions as
described in [Update CDDL types](#update-cddl-types).

The `goog:` fields that extend standard WebDriver BiDi types (for example the
`goog:` fields of `storage.setCookie` and `network.Cookie`) are described in the
same file, as `goog_<module>.<Type>` maps that start with the extended
`<module>.<Type>` (e.g. `goog_browser.CreateUserContextParameters` extending
`browser.CreateUserContextParameters`). Parse command parameters with the
generated `goog:` schema to validate these fields and keep them in the parsed
parameters.

In addition to [WebDriver BiDi](https://w3c.github.io/webdriver-bidi/) it has:

### Command `goog:cdp.sendCommand`

The command runs the
described [CDP command](https://chromedevtools.github.io/devtools-protocol)
and returns the result.

### Command `goog:cdp.getSession`

The command returns the default CDP session for the selected browsing context.

### Command `goog:cdp.resolveRealm`

The command resolves a BiDi realm to its CDP execution context ID.

### Command `goog:browsingContext.getAccessibilityTree`

The command returns the accessibility tree of the active document of a
top-level browsing context. The command implements the specification draft
[w3c/webdriver-bidi#1216](https://github.com/w3c/webdriver-bidi/pull/1216).

- The command supports only top-level browsing contexts. A non-top-level
  `context` causes an `invalid argument` error.
- The tree contains only the document of the top-level browsing context. The
  tree contains the accessibility node of an `iframe` element, but not the
  document in the iframe.
- The tree does not contain the ignored accessibility nodes. The children of an
  ignored node replace the ignored node.
- `sharedId` refers to the DOM node of the accessibility node.
- `role` can be a Chrome-internal role, for example `RootWebArea`.
- Each value in `properties` is a text. The properties include `description`
  and `value`.
- The value of a relation property in `properties`, for example `labelledby`, is
  the space-separated list of the shared IDs of the related DOM nodes.

### Module `goog:webmcp`

The module exposes the [WebMCP](https://webmachinelearning.github.io/webmcp)
tools that documents register, on top of the CDP `WebMCP` domain. It is a proof
of concept of the `webmcp` module in a draft of the WebMCP specification, with
the same shapes and the `goog:` prefix. `src/protocol/goog.cddl` defines the
types.

A browsing context is a WebDriver BiDi
[navigable](https://html.spec.whatwg.org/#navigable): a tab's top-level frame,
or an iframe. Its ID is the DevTools frame ID, which in Chromium identifies a
`FrameTreeNode`. Unlike a `RenderFrameHost`, a `Document` or a `DOMWindow`, it
stays the same when the frame navigates. Tools belong to the browsing context of
the document that registered them.

- Command `goog:webmcp.getTools` returns the tools registered in `context` and
  its descendant browsing contexts (iframes, at any depth). The tools are
  ordered by browsing context in tree order, and by registration within a
  browsing context.
- Command `goog:webmcp.invokeTool` starts an invocation of the tool `tool` in
  `context` with `input`, and returns its `invocation` ID. It does not wait for
  the result.
- Command `goog:webmcp.cancelInvocation` cancels the pending invocation
  `invocation` in `context`.
- Events `goog:webmcp.toolsAdded` and `goog:webmcp.toolsRemoved` report tools
  registered and unregistered in a browsing context.
- Events `goog:webmcp.toolInvoked` and `goog:webmcp.toolResponded` report the
  start and the result of an invocation, whoever started it. `output` is
  untrusted content of the page.

Notes and limitations:

- The mapper enables the CDP `WebMCP` domain on a target the first time a client
  subscribes to `goog:webmcp` for it, or runs a `goog:webmcp` command for it.
  Enabling the domain makes CDP report ("replay") the tools that are already
  registered, as `WebMCP.toolsAdded` events. The mapper keeps these tools for
  `goog:webmcp.getTools`, but does not emit `goog:webmcp.toolsAdded` events for
  them, since they were not just added. Subscribe first, then get the tools.
- `goog:webmcp.toolInvoked` is only emitted for registered tools. Invoking a
  tool that is not registered only emits `goog:webmcp.toolResponded` with
  status `error`.
- Tools that a same-process iframe registered before the mapper enabled the CDP
  `WebMCP` domain are missing, because `WebMCP.enable` replays only the tools of
  the target's root frame.
- When a document goes away (navigation, iframe removal), its tools are dropped
  without `goog:webmcp.toolsRemoved` events. A document restored from the
  back/forward cache doesn't get its tools back.
- An unknown `tool` or `invocation` causes an `invalid argument` error, and an
  unknown or closed `context` a `no such frame` error. A browser without the
  CDP `WebMCP` domain causes an `unsupported operation` error. With the WebMCP
  feature disabled, there are no tools, so invoking one causes an
  `invalid argument` error.

### Events `goog:cdp`

The event `goog:cdp.<CDP Event Name>` contains a CDP event.

### Capability `goog:sessionType`

`"goog:sessionType": "restricted"` in `session.new` starts a restricted session,
per the proposal
[WICG/agentic-webdriver-bidi](https://github.com/WICG/agentic-webdriver-bidi).

- A restricted session starts without access grants.
  `goog:session.requestAccess` and `goog:session.revokeAccess` change them.
  BiDi Mapper removes grants when the embedder lowers access or a top-level
  navigable closes (see Event `goog:session.changed`).
- A restricted session cannot use `acceptInsecureCerts: true`,
  `unhandledPromptBehavior`, `'goog:prerenderingDisabled': true`, or
  `'goog:disableNetworkDurableMessages': true`. Requesting them in
  `session.new` fails with `session not created`.
- The Mapper's `session.new` result contains
  `"goog:sessionType": "restricted"`.
- Other values of `goog:sessionType` are ignored: the session is not restricted,
  and the result does not contain `goog:sessionType`.
- If the Mapper is started in restricted mode (`restrictedMode` is `true` in
  `runMapperInstance`), `session.new` without
  `"goog:sessionType": "restricted"` causes a `session not created` error.
- Before `session.new`, all commands except `session.new` and `session.status`
  fail with `invalid session id`.

### Commands `goog:session.requestAccess` and `goog:session.revokeAccess`

`goog:session.requestAccess` adds access grants to a restricted session, and
`goog:session.revokeAccess` removes them, per the proposal
[WICG/agentic-webdriver-bidi](https://github.com/WICG/agentic-webdriver-bidi).
In a standard (non-restricted) session, both commands fail with
`unsupported operation`.

- `goog:session.requestAccess` takes a non-empty list of `grants`, each with
  `commands`, `events`, and an optional `context`, and an optional `reason`. It
  returns the new grants with all their fields, including the `grant` ID, one
  per item, in the same order.
- A grant with a top-level navigable in `context` allows its commands and events
  in that navigable and its child navigables. A grant without `context` (or
  with `context: null`) allows only commands without a navigable target, such as
  `browsingContext.create`. `browsingContext.getTree` fits both: without `root`
  it needs a grant without `context`, and with `root` a grant for the navigable
  of `root`.
- Supported events are `browsingContext.contextCreated`,
  `browsingContext.contextDestroyed`, `browsingContext.fragmentNavigated`,
  `browsingContext.historyUpdated`, `browsingContext.navigationCommitted`,
  `browsingContext.userPromptClosed`, `browsingContext.userPromptOpened`,
  `log.entryAdded` and the `goog:webmcp` events. All of them need a grant for a
  navigable.
- The request is all-or-nothing: an item without commands and events, with an
  unsupported command or event, out of the scope of its `context`, or with an
  unknown or non-top-level `context` fails the request and adds no grants.
- Without an embedder `aclHandler`, every valid request is granted. With an
  `aclHandler` passed to `runMapperInstance`, the mapper sends it the highest
  access level (`read` or `write`) that the request needs in each navigable.
  If the embedder refuses, the request fails with `unsupported operation` and
  adds no grants. Requests without a navigable are not sent to the embedder.
- The embedder can lower the access level of a navigable (`none`, `read` or
  `write`). The mapper removes the grants that need a higher level and emits
  `goog:session.changed`.
- `goog:session.revokeAccess` takes a non-empty list of grant IDs and ignores
  unknown IDs. A command or event stays allowed while another grant contains
  it.
- `session.subscribe` and `session.unsubscribe` need no grant. Clients can
  subscribe to any event, but get only the events the grants allow when the
  event is sent. Events are not buffered in restricted sessions (buffer size is
  0).

### Event `goog:session.changed`

Sent when the browser changes the grants of a restricted session, per the
proposal
[WICG/agentic-webdriver-bidi](https://github.com/WICG/agentic-webdriver-bidi).

- Parameters contain all `grants` of the session and an optional `reason`
  string from the browser.
- Always delivered to restricted sessions without `session.subscribe` and
  regardless of the grants. Subscribing to `goog:session.changed` via
  `session.subscribe` fails with `invalid argument`.
- Sent when the embedder lowers the access of a navigable and grants are
  removed, with the `reason` from the embedder.
- Sent when a top-level navigable with grants closes, after its
  `browsingContext.contextDestroyed`, with
  `reason: "The browsing context was closed."`. Closing removes the grants of
  the navigable and fails its pending `goog:session.requestAccess` calls.

### Field `goog:useSandboxWorld`

`script.evaluate` and `script.callFunction` accept an optional boolean
`goog:useSandboxWorld` parameter in restricted sessions:

- When `goog:useSandboxWorld` is `true` in a restricted session, `target.sandbox`
  must be a non-empty string, and the mapper creates a Blink `SandboxWorld`
  (`Page.createIsolatedWorld` with `sandboxWorld: true`) instead of a regular
  isolated world.
- In restricted sessions, `script.evaluate` and `script.callFunction` require
  `read` access when `goog:useSandboxWorld` is `true` and `userActivation` is
  not `true`, and `write` access otherwise.
- In unrestricted sessions, valid `goog:useSandboxWorld` values are ignored.

### Field `goog:channel`

Each command can be extended with a `goog:channel`:

```cddl
Command = {
   id: js-uint,
   "goog:channel"?: text,
   CommandData,
   Extensible,
}
```

If provided and non-empty string, the very same `goog:channel` is added to the response:

```cddl
CommandResponse = {
   id: js-uint,
   "goog:channel"?: text,
   result: ResultData,
   Extensible,
}

ErrorResponse = {
  id: js-uint / null,
  "goog:channel"?: text,
  error: ErrorCode,
  message: text,
  ?stacktrace: text,
  Extensible
}
```

When client uses
commands [`session.subscribe`](https://w3c.github.io/webdriver-bidi/#command-session-subscribe)
and [`session.unsubscribe`](https://w3c.github.io/webdriver-bidi/#command-session-unsubscribe)
with `goog:channel`, the subscriptions are handled per channel, and the corresponding
`goog:channel` filed is added to the event message:

```cddl
Event = {
  "goog:channel"?: text,
  EventData,
  Extensible,
}
```

## Dev Setup

All commands below are intended to be run from the `third_party/chromium-bidi` directory unless specified otherwise.

### Build Setup

The project uses Chromium build toolchains (`gn` and `ninja`/`autoninja`) for compiling TypeScript and bundling.

1. Fetch the toolchains and sync dependencies using `gclient` (requires `depot_tools` installed and in your PATH):
   ```sh
   gclient sync
   ```
2. Generate the Ninja build configuration:
   ```sh
   gn gen --root=../.. ../../out/Default
   ```
3. Build the project:
   ```sh
   autoninja -C ../../out/Default third_party/chromium-bidi:default
   ```
   To build the test runner targets as well:
   ```sh
   autoninja -C ../../out/Default third_party/chromium-bidi:webdriver_bidi_unittests third_party/chromium-bidi:webdriver_bidi_e2e_tests
   ```

### Code Formatting & Linting

We use a suite of tools to format and lint the codebase:

- [keep-sorted](https://github.com/google/keep-sorted) to automatically sort lists, imports, and keys.
- [ESLint](https://eslint.org/) to lint JavaScript and TypeScript files.
- [Prettier](https://prettier.io/) to format JavaScript, TypeScript, JSON, and Markdown files.
- [Ruff](https://docs.astral.sh/ruff/) to lint and format Python files.

#### Running Presubmit Checks

Presubmit checks run automatically before upload/commit and can be executed manually via:

```sh
git cl presubmit
```

#### Auto-formatting Code

> [!NOTE]
> `git cl format` formats Python and C++ files, but does **not** format TypeScript/JavaScript files. Use **Prettier** and **ESLint** for TypeScript and JavaScript code.

To auto-format and lint files:

- **JavaScript / TypeScript / JSON / Markdown (Prettier):**
  ```sh
  ./tools/node.py node_modules/prettier/bin/prettier.cjs --cache --write .
  ```
- **JavaScript / TypeScript (ESLint auto-fix):**
  ```sh
  ./tools/node.py node_modules/eslint/bin/eslint.js --cache --fix .
  ```
- **Python (Ruff / git cl format):**
  ```sh
  ruff check --fix . && ruff format .
  ```
  (or via `git cl format --python`)
- **keep-sorted:**
  ```sh
  find src tests docs examples -type f | xargs keep-sorted --mode=fix
  ```
  (or in git: `git ls-files | xargs keep-sorted --mode=fix`)

### Starting WebDriver BiDi Server

ChromeDriver is used as the WebDriver BiDi server.

First, build the targets:

```sh
autoninja -C ../../out/Default third_party/chromium-bidi:default chrome/test/chromedriver:chromedriver_server
```

Run the server:

```sh
./tools/run_bidi_server.py --gen-dir ../../out/Default/gen/third_party/chromium-bidi
```

By default, the server runs on port `8290`. Blink web tests do not use this port. Use the `PORT=` environment variable or `--port=` argument to run it on another port:

```sh
PORT=8291 ./tools/run_bidi_server.py --gen-dir ../../out/Default/gen/third_party/chromium-bidi
./tools/run_bidi_server.py --gen-dir ../../out/Default/gen/third_party/chromium-bidi --port=8291
```

## Running

Testing in Chromium uses GN `script_test` targets:

- `third_party/chromium-bidi:webdriver_bidi_unittests`
- `third_party/chromium-bidi:webdriver_bidi_e2e_tests`

When built, these targets produce executable runner wrappers in the build directory (`out/Default/bin/`).

### Unit tests

First, build the unit test target:

```sh
autoninja -C ../../out/Default third_party/chromium-bidi:webdriver_bidi_unittests
```

Run all unit tests:

```sh
../../out/Default/bin/run_webdriver_bidi_unittests
```

Filter unit tests by test name:

```sh
../../out/Default/bin/run_webdriver_bidi_unittests -- --test-name-pattern="<test_name>"
```

Filter unit tests by file path:

```sh
../../out/Default/bin/run_webdriver_bidi_unittests -- --test-path-pattern="<path_pattern>"
```

Filter unit tests using ResultDB / Chromium test filter (`--test-filter` / `--isolated-script-test-filter` / `--gtest_filter`):

```sh
../../out/Default/bin/run_webdriver_bidi_unittests --test-filter=':chromium-bidi!mocha:src/utils/:assert.test.ts#assert:should not throw an error when the predicate is truthy'
```

Multiple tests can be separated with `::` or `:`:

```sh
../../out/Default/bin/run_webdriver_bidi_unittests --test-filter=':chromium-bidi!mocha:src/utils/:assert.test.ts#assert:should not throw an error when the predicate is truthy:::chromium-bidi!mocha:src/utils/:DefaultMap.test.ts#DefaultMap:sets and gets properly'
```

Or using filter files (`--test-filter-file` / `--isolated-script-test-filter-file`):

```sh
../../out/Default/bin/run_webdriver_bidi_unittests --test-filter-file=path/to/filter_file.txt
```

> [!NOTE]
> When running in `zsh` or other shells that interpret `!`, `#`, or `[`/`]`, make sure to wrap the filter argument in single quotes `'...'` to prevent history expansion (`event not found`) or glob expansion (`no matches found`).
>
> When running from the Chromium repository root (`src/`), use `out/Default/bin/run_webdriver_bidi_unittests`.

### E2E tests

The e2e tests serve the following purposes:

1. Brief checks of the scenarios (the detailed check is done in WPT)
2. Test Chromium-specific behavior nuances
3. Add a simple setup for engaging the specific command

The E2E tests are written using Python (`pytest`), in order to more-or-less align with the web-platform-tests.
Python dependencies are managed automatically via `vpython3` (part of `depot_tools`).

#### Running

First, build the e2e test target:

```sh
autoninja -C ../../out/Default third_party/chromium-bidi:webdriver_bidi_e2e_tests
```

The E2E tests automatically start and connect to the BiDi server.

Run all E2E tests:

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests
```

Filter E2E tests using ResultDB / Chromium test filter (`--test-filter` / `--isolated-script-test-filter` / `--gtest_filter`):

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests --test-filter=':chromium-bidi!pytest:tests/bluetooth/:test_characteristic_emulation.py#test_bluetooth_add_same_characteristic_uuid_twice'
```

Legacy pytest node IDs, wildcards (`*`), and multiple `::` or `:` separated test IDs are also supported:

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests --isolated-script-test-filter='tests/bluetooth/test_characteristic_emulation.py::test_bluetooth_add_same_characteristic_uuid_twice::tests/browser/test_create_user_context.py::test_browser_create_user_context_proxy[True]'
```

Or using filter files (`--test-filter-file` / `--isolated-script-test-filter-file`):

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests --test-filter-file=path/to/filter_file.txt
```

> [!NOTE]
> When running in `zsh` or other shells that interpret `!`, `#`, or `[`/`]`, make sure to wrap the filter argument in single quotes `'...'` to prevent history expansion (`event not found`) or glob expansion (`no matches found`).
>
> When running from the Chromium repository root (`src/`), use `out/Default/bin/run_webdriver_bidi_e2e_tests`.

Additionally the output is recorded under `./logs/<DATE>.e2e.log`, which will contain
both the PyTest logs and in the event of `FAILED` test all the Chromium-BiDi logs.

If you need to see the logs for all tests run the command with `VERBOSE=true`:

```sh
VERBOSE=true ../../out/Default/bin/run_webdriver_bidi_e2e_tests
```

Pass a test file path to run only the selected file:

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests -- tests/<PathOrFile>
```

Run a specific test using the `-k` filter:

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests -- -k <TestName>
```

By default, the tests start the server on port `8290`. Use the `PORT` environment variable to use another port:

```sh
PORT=8291 ../../out/Default/bin/run_webdriver_bidi_e2e_tests
```

Use `HEADLESS` to run the tests in headless (new or old) or headful modes.
Values: `true`, `old`, `false`, default: `true`.

```sh
HEADLESS=true ../../out/Default/bin/run_webdriver_bidi_e2e_tests
```

> [!NOTE]
> When running from the Chromium repository root (`src/`), use `out/Default/bin/run_webdriver_bidi_e2e_tests`.

#### Updating snapshots

```sh
../../out/Default/bin/run_webdriver_bidi_e2e_tests -- --snapshot-update true
```

See https://github.com/tophat/syrupy for more information.

### Local http server

E2E tests use local http
server [`pytest-httpserver`](https://pytest-httpserver.readthedocs.io/), which is run
automatically with the tests. However,
sometimes it is useful to run the http server outside the test
case, for example for manual debugging. This can be done by running:

```sh
vpython3 tools/run_local_http_server.py
```

### Examples

Refer to [examples/README.md](examples/README.md).

## WPT (Web Platform Tests)

WPT tests for WebDriver BiDi are located in Chromium under `third_party/blink/web_tests/external/wpt/webdriver/tests/bidi/`.

First, build the WPT target:

```sh
autoninja -C ../../out/Default headless_shell_wpt
```

To run all BiDi WPT tests in Chromium:

```sh
../../third_party/blink/tools/run_wpt_tests.py -t Default --no-manifest-update external/wpt/webdriver/tests/bidi/
```

To run a specific test:

```sh
../../third_party/blink/tools/run_wpt_tests.py -t Default --no-manifest-update external/wpt/webdriver/tests/bidi/session/status/status.py
```

## How does it work?

The architecture is described in the
[WebDriver BiDi in Chrome Context implementation plan](https://docs.google.com/document/d/1VfQ9tv0wPSnb5TI-MOobjoQ5CXLnJJx9F_PxOMQc8kY)
.

There are 2 main components:

1. ChromeDriver (C++ server), which hosts the WebDriver BiDi WebSocket and HTTP endpoints and manages browser instances.
2. Front-end BiDi Mapper in `src/bidiMapper` (bundled into `mapperTab.js`). It runs inside the browser, receives BiDi commands from ChromeDriver, and translates them to CDP commands.

### Embedding Mapper

Mapper can also be embedded directly in JavaScript/TypeScript hosts (such as Puppeteer or Playwright) via `BidiMapper.BidiServer`. See [docs/embedding.md](docs/embedding.md) for the required transports and setup details.

## Contributing

The `chromium-bidi` source code lives in the Chromium repository under `third_party/chromium-bidi`.
Contributions should follow the [Chromium Contributing Guide](https://chromium.googlesource.com/chromium/src/+/main/docs/contributing.md).

Issues are tracked in the [Chromium issue tracker (`Chromium > Platform > Browser Automation > ChromeDriver`)](https://issues.chromium.org/issues?q=componentid:1608258). If you find a bug, please [file an issue on `crbug.com`](https://issues.chromium.org/issues/new?component=1608258).

The BiDi commands are processed in `src/bidiMapper/CommandProcessor.ts`. To add a
new command, add it to `_processCommand`, write and call the module processor for it.

### Updating Node dependencies

> [!NOTE]
> This does not work on Cog workspaces.

1. Check and bump dependencies:
   - Check outdated: `npm outdated`
   - Bulk upgrade `package.json` to latest: `npx npm-check-updates -u && npm install --ignore-scripts`
   - Upgrade specific package: `npm install --ignore-scripts <package>@latest`
   - Or update within semver ranges: `npm update --ignore-scripts`
2. Build and run tests to ensure dependencies work properly:
   ```sh
   autoninja -C ../../out/Default third_party/chromium-bidi:default third_party/chromium-bidi:webdriver_bidi_unittests third_party/chromium-bidi:webdriver_bidi_e2e_tests
   ../../out/Default/bin/run_webdriver_bidi_unittests
   ../../out/Default/bin/run_webdriver_bidi_e2e_tests
   ```
3. If production dependencies (in `dependencies` of `package.json`) were added or updated, update `README.chromium` and third-party license notices:
   ```sh
   ./tools/append_notices.py
   ```
4. Upload the filtered `node_modules` to Google Cloud Storage and update `DEPS` files (`DEPS` and Chromium's root `../../DEPS`):
   ```sh
   ./tools/update_node_modules.py --force
   ```
5. Upload a CL with `package.json`, `package-lock.json`, `DEPS`, `../../DEPS`, and any updated `README.chromium` / `licenses/` via `git cl upload` and submit for review.

### Publish new `npm` release

Publishing to npm is automated and is part of the [Chrome for Testing (CfT)](https://developer.chrome.com/blog/chrome-for-testing/) release pipeline, replacing the GitHub Actions workflow that was used before the move to Chromium. There are no manual steps: since `chromium-bidi` is tightly coupled with ChromeDriver, which is released through the CfT infrastructure, one `npm publish` happens per Chrome release.

**How it works.** The package is published by the [`linux64-cft`](https://ci.chromium.org/ui/p/chrome/builders/official.cft/linux64-cft) official builder (Googlers: see the `npm_archive_datas` section of `internal/testing/buildbot/archive/linux64-cft.json`). The builder does not run `npm publish` itself and holds no npm credentials; the final release is delegated to the OSS Exit Gate, an internal Google service for publishing to external registries.

**Versioning.** The published version follows the Chrome version, not the `version` field in `package.json`. The fourth component becomes a semver pre-release suffix, e.g. Chrome `153.0.8009.0` is published as `153.0.8009-0`.

**Tagging.** Every release is tagged as `latest`.

### Syncing from Chromium to GitHub

[Chromium (`third_party/chromium-bidi`)](https://chromium.googlesource.com/chromium/src/+/main/third_party/chromium-bidi) is the source of truth. Every commit on `main` that touches this directory is mirrored automatically to [GoogleChromeLabs/chromium-bidi](https://github.com/GoogleChromeLabs/chromium-bidi) by [Copybara](https://goto.google.com/copybara): one GitHub commit per Chromium commit, carrying a `GitOrigin-RevId` trailer. Chromium-specific files (`README.chromium`, `OWNERS`, `DIR_METADATA`, `licenses/`, `copy.bara.sky`) are not exported.

The workflow is defined in [`third_party/chromium-bidi/copy.bara.sky`](https://chromium.googlesource.com/chromium/src/+/main/third_party/chromium-bidi/copy.bara.sky). The automated run is registered in Copybara-as-a-Service from an internal copy of that file (Googlers: the location is documented in its header). When changing `origin_files` or `transformations`, update both copies. Sync failures are emailed to browser-automation@google.com.

#### Running Copybara manually (fallback)

Only needed if the automated sync is paused or broken.

> [!NOTE]
> Copybara processes pending Chromium commits one by one, and the first run on a machine also has to fetch Chromium, so expect tens of minutes. If a single git step exceeds the default 15-minute timeout, pass `--repo-timeout=30m`.

1. **Prerequisites (Googlers):**
   - Set up the `copybara` CLI alias (see [go/copybara-setup](https://goto.google.com/copybara-setup)).
   - Create a GitHub token for `GoogleChromeLabs/chromium-bidi` (fine-grained: `Contents` and `Workflows` set to _Read and write_; classic: `repo` and `workflow` scopes) and store it where Copybara's git looks up HTTPS credentials, `~/.googlekeys/copybara_git_credentials` (one line: `https://<github-user>:<token>@github.com`).
   - Ask a repository admin to add your GitHub account to the bypass list of the `main` branch ruleset; direct pushes to `main` are rejected otherwise.

2. **Launch directory:**
   Run Copybara from the **root of the Chromium repository** (`src/`):

   ```sh
   cd /path/to/chromium/src
   ```

3. **Sync:**
   ```sh
   copybara third_party/chromium-bidi/copy.bara.sky default --dry-run  # verify first
   copybara third_party/chromium-bidi/copy.bara.sky default            # push to GitHub
   ```

## Update CDDL types

### Prerequisites

- **cddlconv**: We use [cddlconv](https://github.com/google/cddlconv) to generate our WebDriverBiDi types.
  1. Install [Rust](https://rustup.rs/).
  2. Run `cargo install cddlconv@0.2.0`
- **parse5**: [parse5](https://github.com/inikulin/parse5) is required by the `webdriver-bidi` specification repository to extract CDDL definitions from specifications.
  1. Run `npm install -g parse5`

Run the following steps from the `third_party/chromium-bidi` directory:

1. (Optional) If you want to add a new specification, add it to the `tools/update_bidi_types.py` script.
2. Run the `tools/update_bidi_types.py` script. To only regenerate the `goog:` types from [`src/protocol/goog.cddl`](src/protocol/goog.cddl), run:
   ```sh
   tools/update_bidi_types.py --cddl-file src/protocol/goog.cddl \
     --ts-file src/protocol/generated/goog.ts \
     --zod-file src/protocol-parser/generated/goog.ts
   ./tools/node.py node_modules/prettier/bin/prettier.cjs --write \
     src/protocol/generated/goog.ts src/protocol-parser/generated/goog.ts
   ```
3. Build the project (`autoninja -C ../../out/Default third_party/chromium-bidi:default`). If a new WebDriver BiDi command was added, compilation will fail with `Switch is not exhaustive. Cases not matched ...`.
4. Add the new BiDi command to `CommandProcessor.#processCommand` in `src/bidiMapper/CommandProcessor.ts`. For now, just have it throw an UnknownErrorException.

```typescript
case '{NEW_COMMAND_NAME}':
  throw new UnknownErrorException(
    `Method ${command.method} is not implemented.`,
  );
```

5. Upload a CL and have it reviewed and landed via Gerrit.

## Adding new command

Want to add a shiny new command to WebDriver BiDi for Chromium? Here's the playbook:

### Prerequisites

#### Specification

The WebDriver BiDi [module](https://w3c.github.io/webdriver-bidi/#protocol-modules), [command](https://w3c.github.io/webdriver-bidi/#commands), or [event](https://w3c.github.io/webdriver-bidi/#events) must be specified either in the [WebDriver BiDi specification](https://w3c.github.io/webdriver-bidi) or as an extension in a separate specification (e.g., the [Permissions specification](https://www.w3.org/TR/permissions/#automation-webdriver-bidi)). The specification should include the command's type definitions in valid [CDDL](https://datatracker.ietf.org/doc/html/rfc8610) format.

#### WPT wdspec tests

You'll need tests to prove your command works as expected. These tests should be written using [WPT wdspec](https://web-platform-tests.org/writing-tests/wdspec.html) and submitted to Chromium under `third_party/blink/web_tests/external/wpt/webdriver/tests/bidi/` along with the spec itself.

#### CDP implementation

Make sure Chromium already has the CDP methods your command will rely on.

### Update CDDL types

Follow the steps in [Update CDDL types](#update-cddl-types) to update the protocol types before implementing the command.

### Implement the new command

`CommandProcessor.#processCommand` in `src/bidiMapper/CommandProcessor.ts` handles parsing parameters and running your command.

#### (only if the new command has non-empty parameters) parse command parameters

If your command has parameters, update the `BidiCommandParameterParser` interface in `src/bidiMapper/BidiParser.ts` and implement the parsing logic in `src/bidiMapper/BidiNoOpParser.ts`, `src/bidiTab/BidiParser.ts`, and `src/protocol-parser/protocol-parser.ts`.

#### Implement the new command

Write the core logic for your command in the appropriate domain processor.

#### Call the module processor's method

Call your new module processor method from `CommandProcessor.#processCommand`, passing in the parsed parameters.

#### Add e2e tests

Write end-to-end tests for your command, including the happy path and any edge cases that might trip things up. Focus on testing the code in the mapper.

Build the E2E test target and run your test:

```sh
autoninja -C ../../out/Default third_party/chromium-bidi:webdriver_bidi_e2e_tests
../../out/Default/bin/run_webdriver_bidi_e2e_tests -- -k <TestName>
```

#### Update WPT expectations

If WPT expectations or baselines need to be updated, use Chromium's standard tooling (e.g. `third_party/blink/tools/blink_tool.py rebaseline-cl` or update test expectations in `third_party/blink/web_tests/`).

#### Submit for review

Upload your change list via `git cl upload` and submit it for review.
