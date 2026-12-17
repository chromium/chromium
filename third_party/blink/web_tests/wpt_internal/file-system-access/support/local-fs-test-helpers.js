// This file defines a directory_test() function that can be used to define
// tests that require a FileSystemDirectoryHandle backed by a local temporary
// directory, automated via content_shell's mock file dialog API.
//
// TODO(crbug.com/346563686): Remove this bridge and the wpt_internal/ copies
// once external/wpt/file-system-access/ local_* tests migrate to WebDriver
// BiDi (browser.setFileDialogBehavior and browser.createTemporaryDirectory).

function getFileSystemType() {
  return 'local';
}

let directory_promise;

function getDirectory() {
  if (!directory_promise) {
    directory_promise = (async () => {
      if (document.readyState === 'loading') {
        await new Promise(resolve => {
          window.addEventListener('DOMContentLoaded', resolve, {once: true});
        });
      }

      assert_implements(window.internals, 'window.internals is required');
      assert_implements(window.testRunner, 'window.testRunner is required');
      await internals.setSelectFileDialogResult(
          [testRunner.getWritableDirectory()]);

      await window.test_driver.bless('show a directory picker');
      const entries = await self.showDirectoryPicker();
      assert_true(entries instanceof FileSystemHandle);
      assert_true(entries instanceof FileSystemDirectoryHandle);
      for await (const entry of entries) {
        assert_unreached('Selected directory is not empty');
      }
      return entries;
    })();
  }
  return directory_promise;
}

async function cleanupDirectory(dir, ignoreRejections) {
  // Get a snapshot of the entries.
  const entries = await Array.fromAsync(dir.values());

  // Call removeEntry on all of them.
  const remove_entry_promises = entries.map(
      entry =>
          dir.removeEntry(entry.name, {recursive: entry.kind === 'directory'}));

  // Wait for them all to resolve or reject.
  if (ignoreRejections) {
    await Promise.allSettled(remove_entry_promises);
  } else {
    await Promise.all(remove_entry_promises);
  }
}

function directory_test(func, description) {
  promise_test(async t => {
    const directory = await getDirectory();

    // To be extra resilient against bad tests, cleanup before every test.
    await cleanupDirectory(directory, /*ignoreRejections=*/ false);

    // Cleanup after every test.
    t.add_cleanup(async () => {
      // Ignore any rejections since other cleanup code may have deleted them
      // before we could.
      await cleanupDirectory(directory, /*ignoreRejections=*/ true);
    });

    await func(t, directory);
  }, description);
}

directory_test(async (t, dir) => {
  assert_equals(await dir.queryPermission({mode: 'read'}), 'granted');
}, 'User successfully selected an empty directory.');

directory_test(async (t, dir) => {
  const status = await dir.queryPermission({mode: 'readwrite'});
  if (status == 'granted')
    return;

  await window.test_driver.bless('ask for write permission');
  assert_equals(await dir.requestPermission({mode: 'readwrite'}), 'granted');
}, 'User granted write access.');

/**
 * Context identifiers for executor subframes of framed tests. Individual
 * contexts (or convenience context lists below) can be used to send JavaScript
 * for evaluation in each frame (see framed_test below).
 */
const FRAME_CONTEXT = {
  firstParty: 'firstParty',
  thirdPartySameSite: 'thirdPartySameSite',
  thirdPartySameSite_AncestorBit: 'thirdPartySameSite_AncestorBit',
  thirdPartyCrossSite: 'thirdPartyCrossSite',
  anonymousFrameSameSite: 'anonymousFrameSameSite',
  anonymousFrameSameSite_AncestorBit: 'anonymousFrameSameSite_AncestorBit',
  anonymousFrameCrossSite: 'anonymousFrameCrossSite',
};

const sameSiteContexts = [
  FRAME_CONTEXT.firstParty,
  FRAME_CONTEXT.thirdPartySameSite,
];

// TODO(crbug.com/597320602): Move these upfront third-party SecurityError
// tests (which do not depend on wpt_internal's mock file dialog) to
// external/wpt/file-system-access/ alongside the broader local FS WPT export.
// Cross-site iframes, credentialless iframes (nonce-based StorageKey), and
// ancestor-bit iframes (`*_AncestorBit`, i.e. A->B->A with a cross-site
// ancestor chain) all have `IsThirdPartyContext() == true` and are denied
// local File System Access grants.
const thirdPartyStorageKeyContexts = [
  FRAME_CONTEXT.thirdPartyCrossSite,
  FRAME_CONTEXT.anonymousFrameCrossSite,
  FRAME_CONTEXT.thirdPartySameSite_AncestorBit,
  FRAME_CONTEXT.anonymousFrameSameSite_AncestorBit,
  FRAME_CONTEXT.anonymousFrameSameSite,
];

const assertNumEntries = (numFiles) => `
  const dir = await self.showDirectoryPicker();
  assert_equals(await getDirectoryEntryCount(dir), ${numFiles});
`;

const assertNoAccess = (expectedError) => `
  let error = null;
  try {
    await self.showDirectoryPicker();
  } catch (e) {
    error = e;
  }
  assert_true(error instanceof DOMException,
      'Expected DOMException, got ' + error);
  assert_equals(error.name, "${expectedError}",
      'Expected ${expectedError}, got ' + error);
`;

/**
 * Creates a directory test with same- & cross-site executor subframes.
 */
function framed_test(func, description) {
  const same_site_origin = get_host_info().HTTPS_ORIGIN;
  const cross_site_origin = get_host_info().HTTPS_NOTSAMESITE_ORIGIN;

  directory_test(async (t) => {
    const runScript =
        async (context, id, js, {requireActivation = false} = {}) => {
      const queue = token();
      const body = `try {\n${js}\nawait send("${queue}", "done");\n} ` +
          `catch (e) { await send("${queue}", "ERROR: " + e); }`;
      const js_string = requireActivation ?
          `if (!navigator.userActivation.isActive) {\n` +
              `  await send("${queue}", "inactive");\n` +
              `} else {\n${body}\n}` :
          body;
      send(id, js_string);
      const res = await receive(queue);
      if (res === 'done') {
        return true;
      }
      if (requireActivation && res === 'inactive') {
        return false;
      }
      throw new Error(`Script failed in frame ${context}: ${res}`);
    };

    const createExecutorIframe = (origin, credentialless) => {
      const id = token();
      const iframe = document.createElement('iframe');
      // Give the iframe an explicit hit-testable size so `test_driver.click()`
      // can target it to grant transient user activation.
      iframe.width = '100';
      iframe.height = '100';
      iframe.src = origin + executor_path + `&uuid=${id}`;
      iframe.credentialless = credentialless;
      document.body.appendChild(iframe);
      t.add_cleanup(() => iframe.remove());
      return {id, iframe};
    };

    const createNestedExecutorIframe =
        async (context, outerOrigin, innerOrigin, credentialless) => {
      const outer = createExecutorIframe(outerOrigin, credentialless);
      const innerId = token();
      const innerUrl = innerOrigin + executor_path + `&uuid=${innerId}`;
      // Stretch the inner iframe to completely cover its cross-site parent so
      // `runScriptWithActivation()`'s `test_driver.click(outer.iframe)` lands
      // inside and grants transient user activation to the inner frame.
      await runScript(`${context} (outer)`, outer.id, `
        const iframe = document.createElement('iframe');
        iframe.src = "${innerUrl}";
        iframe.credentialless = ${credentialless};
        iframe.style.cssText =
            'position:fixed;inset:0;width:100%;height:100%;border:0;';
        await new Promise((resolve) => {
          iframe.onload = resolve;
          document.body.appendChild(iframe);
        });
      `);
      return {id: innerId, iframe: outer.iframe};
    };

    const frameSpecs = new Map([
      [
        FRAME_CONTEXT.thirdPartySameSite,
        {origin: same_site_origin, credentialless: false, nested: false},
      ],
      [
        FRAME_CONTEXT.thirdPartySameSite_AncestorBit,
        {origin: same_site_origin, credentialless: false, nested: true},
      ],
      [
        FRAME_CONTEXT.thirdPartyCrossSite,
        {origin: cross_site_origin, credentialless: false, nested: false},
      ],
      [
        FRAME_CONTEXT.anonymousFrameSameSite,
        {origin: same_site_origin, credentialless: true, nested: false},
      ],
      [
        FRAME_CONTEXT.anonymousFrameSameSite_AncestorBit,
        {origin: same_site_origin, credentialless: true, nested: true},
      ],
      [
        FRAME_CONTEXT.anonymousFrameCrossSite,
        {origin: cross_site_origin, credentialless: true, nested: false},
      ],
    ]);

    // Lazily create and initialize each subframe on first use so same-site
    // tests do not spawn unused cross-site or nested iframes.
    const childFrames = new Map();
    const getOrCreateChildFrame = async (context) => {
      if (childFrames.has(context)) {
        return childFrames.get(context);
      }
      const spec = frameSpecs.get(context);
      if (!spec) {
        throw new Error(`Cannot execute in context: ${context}`);
      }
      const frame = spec.nested ?
          await createNestedExecutorIframe(context, cross_site_origin,
                                           spec.origin, spec.credentialless) :
          createExecutorIframe(spec.origin, spec.credentialless);
      const expectedAncestors = spec.nested ?
          [cross_site_origin, same_site_origin] :
          [same_site_origin];
      await runScript(context, frame.id, `
        const importScript = ${importScript};
        await importScript("/resources/testharness.js");
        await importScript("/file-system-access/resources/test-helpers.js");
        assert_equals(location.origin, "${spec.origin}",
            'Expected subframe origin to match');
        assert_equals(window.credentialless, ${spec.credentialless},
            'Expected subframe credentialless state to match');
        assert_array_equals(Array.from(location.ancestorOrigins),
            ${JSON.stringify(expectedAncestors)},
            'Expected subframe ancestor origins to match');
      `);
      childFrames.set(context, frame);
      return frame;
    };

    const runScriptWithActivation = async (context, id, iframe, js) => {
      // Retry until a synthetic click reaches the target frame and grants
      // transient user activation (handles both top-level A->B and nested
      // B->A cross-process hit-testing readiness). Check activation and run
      // `js` in the same dispatcher round-trip so transient activation cannot
      // expire between a separate check and script execution.
      for (let attempt = 0; attempt < 10; attempt++) {
        await window.test_driver.click(iframe);
        if (await runScript(context, id, js, {requireActivation: true})) {
          return;
        }
        await new Promise((resolve) => requestAnimationFrame(
                              () => requestAnimationFrame(resolve)));
      }
      assert_unreached(`Failed to activate subframe ${context}`);
    };

    const sendTo = async (contexts, js) => {
      // Run sequentially so user activation clicks in different frames do
      // not race with each other.
      for (const context of contexts) {
        if (context === FRAME_CONTEXT.firstParty) {
          await window.test_driver.bless('activate first-party frame');
          // Code is executed directly in this frame via eval() rather
          // than in a new context to avoid differences in API access.
          await eval(`(async () => {\n${js}\n})()`);
        } else {
          const {id, iframe} = await getOrCreateChildFrame(context);
          await runScriptWithActivation(context, id, iframe, js);
        }
      }
    };

    await func(t, sendTo);
  }, description);
}
