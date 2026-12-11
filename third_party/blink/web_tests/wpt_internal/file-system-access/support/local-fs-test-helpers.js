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
  thirdPartyCrossSite: 'thirdPartyCrossSite',
  anonymousFrameSameSite: 'anonymousFrameSameSite',
  anonymousFrameCrossSite: 'anonymousFrameCrossSite',
};

// Credentialless iframes (`anonymousFrameSameSite`) have a nonce-based
// StorageKey (`IsThirdPartyContext() == true`) and are therefore denied local
// File System Access grants.
const sameSiteContexts = [
  FRAME_CONTEXT.firstParty,
  FRAME_CONTEXT.thirdPartySameSite,
];

const crossSiteContexts = [
  FRAME_CONTEXT.thirdPartyCrossSite,
  FRAME_CONTEXT.anonymousFrameCrossSite,
];

const assertNumEntries = (numFiles) => `
  const dir = await self.showDirectoryPicker();
  assert_equals(await getDirectoryEntryCount(dir), ${numFiles});
`;

const assertNoAccess = (expectedError) => `
  assert_true(navigator.userActivation.isActive,
      'Expected transient user activation before showDirectoryPicker');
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
    const createExecutorIframe = (origin, credentialless) => {
      const id = token();
      const iframe = document.createElement('iframe');
      iframe.src = origin + executor_path + `&uuid=${id}`;
      iframe.credentialless = credentialless;
      document.body.appendChild(iframe);
      t.add_cleanup(() => iframe.remove());
      return {id, iframe};
    };

    const childFrames = new Map([
      [FRAME_CONTEXT.thirdPartySameSite,
       createExecutorIframe(same_site_origin, /*credentialless=*/ false)],
      [FRAME_CONTEXT.thirdPartyCrossSite,
       createExecutorIframe(cross_site_origin, /*credentialless=*/ false)],
      [FRAME_CONTEXT.anonymousFrameSameSite,
       createExecutorIframe(same_site_origin, /*credentialless=*/ true)],
      [FRAME_CONTEXT.anonymousFrameCrossSite,
       createExecutorIframe(cross_site_origin, /*credentialless=*/ true)],
    ]);

    const sendTo = async (contexts, js) => {
      // Run sequentially so user activation clicks in different frames do
      // not race with each other.
      for (const context of contexts) {
        const queue = token();
        const js_string = `try {\n${js}\nawait send("${queue}", "done");\n} ` +
            `catch (e) { await send("${queue}", "ERROR: " + e); }`;
        if (context === FRAME_CONTEXT.firstParty) {
          await window.test_driver.bless('activate first-party frame');
          // Code is executed directly in this frame via eval() rather
          // than in a new context to avoid differences in API access.
          eval(`(async () => {${js_string}})()`);
        } else if (childFrames.has(context)) {
          const {id, iframe} = childFrames.get(context);
          await window.test_driver.click(iframe);
          send(id, js_string);
        } else {
          throw new Error(`Cannot execute in context: ${context}`);
        }
        const res = await receive(queue);
        if (res !== 'done') {
          throw new Error(`Script failed in frame ${context}: ${res}`);
        }
      }
    };

    await sendTo([...childFrames.keys()], `
      const importScript = ${importScript};
      await importScript("/resources/testharness.js");
      await importScript("/file-system-access/resources/test-helpers.js");
    `);

    await func(t, sendTo);
  }, description);
}
