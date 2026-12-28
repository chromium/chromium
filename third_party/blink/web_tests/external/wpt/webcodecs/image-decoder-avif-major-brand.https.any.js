// META: global=window,dedicatedworker

const kMajorBrandOffset = 8;

[['avis', true], ['msf1', true], ['mif1', true], ['avif', false]].forEach(
    ([brand, animated]) => promise_test(async t => {
      assert_implements_optional(
          await ImageDecoder.isTypeSupported('image/avif'),
          'Optional codec image/avif not supported.');
      const response = await fetch('/images/animated-avif.avif');
      const data = new Uint8Array(await response.arrayBuffer());
      data.set(new TextEncoder().encode(brand), kMajorBrandOffset);

      const decoder = new ImageDecoder({data, type: 'image/avif'});
      t.add_cleanup(() => decoder.close());
      await decoder.tracks.ready;
      assert_equals(decoder.tracks.selectedTrack.animated, animated);
    }, `Test AVIF image sequence with major brand ${brand}.`));
