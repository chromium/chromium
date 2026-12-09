(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const resources = 'inspector-protocol/resources';
  const pageA = `http://127.0.0.1:8000/${resources}/empty.html`;
  const pageB = `http://localhost:8000/${resources}/empty.html`;
  // Reports how the resource relates to the document that the request was
  // issued on behalf of.
  const url = 'http://localhost:8000/inspector-protocol/network/resources/' +
      'echo-headers.php?headers=HTTP_SEC_FETCH_SITE';

  const {session, dp} = await testRunner.startURL(
      pageA,
      `Tests that Network.loadNetworkResource fails if loaderId does not ` +
          `identify the current document of the frame.`);

  async function load(description, frame, loaderId) {
    const options = {disableCache: true, includeCredentials: true};
    if (loaderId !== undefined) {
      options.loaderId = loaderId;
    }
    const response =
        await dp.Network.loadNetworkResource({frameId: frame.id, url, options});
    if (response.error) {
      testRunner.log(`${description}: ${response.error.message}`);
      return;
    }
    const {resource} = response.result;
    if (!resource.success) {
      testRunner.log(`${description}: ${resource.netErrorName}`);
      return;
    }
    const content = await dp.IO.read({handle: resource.stream});
    await dp.IO.close({handle: resource.stream});
    testRunner.log(`${description}: ${content.result.data.trim()}`);
  }

  async function getFrameTree() {
    const response = await dp.Page.getFrameTree();
    return response.result.frameTree;
  }

  function logNavigation(before, after) {
    const sameFrameId = before.id === after.id;
    const sameLoaderId = before.loaderId === after.loaderId;
    testRunner.log(`Navigated, same frame id: ${sameFrameId}`);
    testRunner.log(`Navigated, same loader id: ${sameLoaderId}`);
  }

  function navigateChild(url) {
    return new Promise(resolve => {
      const iframe = document.getElementById('child');
      iframe.onload = () => {
        if (iframe.contentWindow.location.href === url) {
          resolve();
        }
      };
      iframe.src = url;
    });
  }

  await dp.Page.enable();

  testRunner.log('\nMain frame');
  const frameA = (await getFrameTree()).frame;
  await load('Loader id of the current document', frameA, frameA.loaderId);

  await session.navigate(pageB);
  const frameB = (await getFrameTree()).frame;
  logNavigation(frameA, frameB);
  await load('Loader id of the previous document', frameB, frameA.loaderId);
  await load('Loader id of the current document', frameB, frameB.loaderId);
  await load('Unknown loader id', frameB, 'unknown');
  await load('No loader id', frameB);

  testRunner.log('\nChild frame');
  await session.evaluate(() => {
    const iframe = document.createElement('iframe');
    iframe.id = 'child';
    document.body.appendChild(iframe);
  });
  const initialChild = (await getFrameTree()).childFrames[0].frame;
  await load('Loader id of the initial empty document', initialChild,
             initialChild.loaderId);
  await load('Unknown loader id on initial empty document', initialChild,
             'unknown');
  await load('Cross-frame loader id on initial empty document', initialChild,
             frameB.loaderId);

  await session.evaluate(() => {
    const childDocument = document.getElementById('child').contentDocument;
    childDocument.open();
    childDocument.write('<p>Written</p>');
    childDocument.close();
  });
  await load('Loader id of the initial empty document after document.open()',
             initialChild, initialChild.loaderId);
  await load('Cross-frame loader id after document.open()', initialChild,
             frameB.loaderId);

  await session.evaluateAsync(navigateChild, pageB);
  const child = (await getFrameTree()).childFrames[0].frame;
  logNavigation(initialChild, child);
  await load('Loader id of the previous document', child,
             initialChild.loaderId);
  await load('Loader id of the current document', child, child.loaderId);
  await load('Cross-frame loader id', child, frameB.loaderId);

  testRunner.log('\nLazy child frame (pre-navigation initial empty document)');
  await session.evaluate(url => {
    const iframe = document.createElement('iframe');
    iframe.id = 'lazy-child';
    iframe.loading = 'lazy';
    iframe.style.marginTop = '10000px';
    iframe.src = url;
    document.body.appendChild(iframe);
  }, pageA);
  const lazyChild = (await getFrameTree()).childFrames[1].frame;
  await load('Loader id of the lazy initial empty document', lazyChild,
             lazyChild.loaderId);
  await load('Unknown loader id on lazy initial empty document', lazyChild,
             'unknown');
  await load('Cross-frame loader id on lazy initial empty document', lazyChild,
             frameB.loaderId);

  testRunner.completeTest();
})
