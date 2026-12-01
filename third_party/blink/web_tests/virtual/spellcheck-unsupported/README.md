# Spell check unsupported

This suite runs the tests with `--disable-blink-features=SpellCheckSupported`
to emulate an embedder that provides no spell checker. It also passes
`--enable-blink-features=SpellCheckCustomDictionaryAPI`, so the missing spell
checker is the only reason the API can be hidden. In that case
`document.spellCheckCustomDictionary` should not be exposed, so authors can
detect that supplying words would have no effect.
