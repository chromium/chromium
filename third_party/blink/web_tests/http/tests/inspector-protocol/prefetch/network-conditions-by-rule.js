(async function(/** @type {import('test_runner').TestRunner} */ testRunner) {
  const {session, dp} = await testRunner.startURL(
      'https://127.0.0.1:8443/inspector-protocol/resources/empty.html',
      'Tests that Network.emulateNetworkConditionsByRule applies to Speculation Rules prefetch requests.');

  await dp.Network.enable();
  await dp.Preload.enable();

  async function setConditions(conditions) {
    const matchedNetworkConditions = conditions.map(condition => ({
                                                      latency: 0,
                                                      downloadThroughput: -1,
                                                      uploadThroughput: -1,
                                                      ...condition,
                                                    }));
    await dp.Network.emulateNetworkConditionsByRule({
      matchedNetworkConditions,
    });
  }

  async function runPrefetch(url) {
    const statusPromise = dp.Preload.oncePrefetchStatusUpdated(
        e => e.params.prefetchUrl === url &&
            (e.params.status === 'Ready' || e.params.status === 'Failure'));
    await session.evaluate(prefetchUrl => {
      const script = document.createElement('script');
      script.type = 'speculationrules';
      script.textContent = JSON.stringify({
        prefetch: [{source: 'list', urls: [prefetchUrl]}],
      });
      document.head.appendChild(script);
    }, url);
    const event = await statusPromise;
    return {
      status: event.params.status,
      prefetchStatus: event.params.prefetchStatus,
    };
  }

  // 1. Blocklist: offline rule blocks matching same-site and cross-site
  // prefetches while allowing non-matching ones.
  testRunner.log('--- Blocklist ---');
  await setConditions([
    {urlPattern: '*://*:*/*target_prefetch.html?*blocked*', offline: true},
  ]);

  const sameSiteBlocked =
      'https://127.0.0.1:8443/inspector-protocol/prefetch/resources/target_prefetch.html?blocked-same-site';
  const sameSiteAllowed =
      'https://127.0.0.1:8443/inspector-protocol/prefetch/resources/target_prefetch.html?allowed-same-site';
  const crossSiteBlocked =
      'https://localhost:8443/inspector-protocol/prefetch/resources/target_prefetch.html?blocked-cross-site';
  const crossSiteAllowed =
      'https://localhost:8443/inspector-protocol/prefetch/resources/target_prefetch.html?allowed-cross-site';

  testRunner.log({sameSiteBlocked: await runPrefetch(sameSiteBlocked)});
  testRunner.log({sameSiteAllowed: await runPrefetch(sameSiteAllowed)});
  testRunner.log({crossSiteBlocked: await runPrefetch(crossSiteBlocked)});
  testRunner.log({crossSiteAllowed: await runPrefetch(crossSiteAllowed)});

  // 2. Blocklist on redirect: allowed initial URL redirecting to a blocked URL.
  testRunner.log('--- Blocklist redirect ---');
  const redirectTarget =
      'https://127.0.0.1:8443/inspector-protocol/prefetch/resources/target_prefetch.html?blocked-redirect-target';
  const redirectStart = `https://127.0.0.1:8443/resources/redirect.php?url=${
      encodeURIComponent(redirectTarget)}`;
  testRunner.log({redirectToBlocked: await runPrefetch(redirectStart)});

  // 3. Allowlist: allow specific pattern and block everything else.
  testRunner.log('--- Allowlist ---');
  await setConditions([
    {urlPattern: '*://*:*/*target_prefetch.html?*allowlisted*', offline: false},
    {urlPattern: '', offline: true},
  ]);

  const allowlistedSameSite =
      'https://127.0.0.1:8443/inspector-protocol/prefetch/resources/target_prefetch.html?allowlisted-same-site';
  const deniedSameSite =
      'https://127.0.0.1:8443/inspector-protocol/prefetch/resources/target_prefetch.html?denied-same-site';
  const deniedCrossSite =
      'https://localhost:8443/inspector-protocol/prefetch/resources/target_prefetch.html?denied-cross-site';

  testRunner.log({allowlistedSameSite: await runPrefetch(allowlistedSameSite)});
  testRunner.log({deniedSameSite: await runPrefetch(deniedSameSite)});
  testRunner.log({deniedCrossSite: await runPrefetch(deniedCrossSite)});

  testRunner.completeTest();
});
