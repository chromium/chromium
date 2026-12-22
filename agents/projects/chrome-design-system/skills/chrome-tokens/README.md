# Chrome Tokens

An agent skill that gives agents cross-platform knowledge of Chrome Design
System tokens across Desktop (Views & WebUI), Clank (Android), and Bling (iOS).

## Notes and caveats

- Each platform's token map uses variables and styles defined in its Figma
  Design Kit as a base:
  - Desktop:
    [figma-variables-desktop.md](./references/figma-variables-desktop.md) →
    [tokens_desktop.md](./references/tokens_desktop.md)
  - Clank (Android):
    [figma-variables-clank.md](./references/figma-variables-clank.md) →
    [tokens_clank.md](./references/tokens_clank.md)
  - Bling (iOS):
    [figma-variables-bling.md](./references/figma-variables-bling.md) →
    [tokens_bling.md](./references/tokens_bling.md)
- Tokens defined in code that don't have a Figma equivalent are not represented.
- Each `figma-variables-*.md` file lists and categorizes the Figma variables for
  that platform, eliminating the need to read from Figma when regenerating the
  token map. While this makes token map output more deterministic, changes in
  Figma will not be picked up until the variable export is refreshed. This will
  be addressed once the CDS data pipeline is matured.
- Running the generator overwrites the target platform's `tokens_*.md` file.
