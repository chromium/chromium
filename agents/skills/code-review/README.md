# Chromium Code Review Skill

This directory contains the shared Chromium owners code review skill.

## Files

- [SKILL.md](SKILL.md): Core owners code review workflow.
- [references/gerrit_review.md](references/gerrit_review.md): Gerrit fetch,
  direct review UI linking, prototyping, and follow-up patchset instructions.
- [references/review-new-gerrit-patchset.md](references/review-new-gerrit-patchset.md):
  Commands for inspecting a new Gerrit patchset in a mutable checkout.

## Opt-In Evaluation Workflow

Keep this workflow outside `SKILL.md` so evaluation docs add zero runtime prompt
tokens during normal reviews. For automated promptfoo evaluations, see the
[Prompt Evaluation guide](/agents/testing/README.md)
(`agents/testing/eval_prompts.py`).

To compare prompt edits quickly before uploading a change, run a lightweight
side-by-side (SxS) check against `origin/main` on 5 to 10 merged public Chromium
CLs:

1. **Sample diverse merged CLs:** Include small bugfixes, pure file or config
   deletions (to test `#b<line>` base anchors), and multi-file refactors. Fetch
   each pre-merge patchset with the
   [`gerrit-cli` skill](/agents/shared/skills/gerrit-cli/SKILL.md) so the diff
   matches what a reviewer saw before submission:

   ```sh
   mkdir -p /tmp/eval
   vpython3 agents/shared/skills/gerrit-cli/scripts/gerrit_client_wrapper.py \
     patch --host https://chromium-review.googlesource.com \
     --change <CL> --revision <PS> > /tmp/eval/<CL>_ps<PS>.diff
   ```

2. **Isolate `gemini` from personal rules and skills:** Run from an empty
   working directory outside `src/` with clean temporary `HOME`,
   `XDG_CONFIG_HOME`, and `XDG_DATA_HOME` directories. Point `GEMINI_SYSTEM_MD`
   to a file path (for example, `$TMP_HOME/system.md`) holding a one-line
   minimal system prompt, and write `$TMP_HOME/.gemini/settings.json` to disable
   context files, hooks, skills, MCP servers, and built-in tools:

   ```json
   {
     "context": {
       "fileName": ["__NONEXISTENT_CONTEXT_FILE__"],
       "includeDirectoryTree": false
     },
     "general": {
       "enableAutoUpdate": false,
       "enableAutoUpdateNotification": false
     },
     "hooksConfig": { "enabled": false },
     "skills": { "enabled": false },
     "mcp": { "allowed": [] },
     "tools": { "core": [] }
   }
   ```

   Because tools are disabled, this check only covers diff-only findings and
   Step 4 output formatting. Changes to Steps 1 to 3 (codebase lookup, bug or
   thread fetching, or subagent delegation) still need promptfoo or a
   repo-backed run. Inline `SKILL.md`, `references/gerrit_review.md`, the
   [`technical-writing` skill](/agents/shared/skills/technical-writing/SKILL.md),
   the Gerrit CL metadata (`host`, `project`, `<CL>`, `<PS>`), and the patchset
   diff into a prompt file for each arm (`origin/main` vs. candidate). Export an
   auth variable (such as `GEMINI_API_KEY` or Vertex AI env vars) because a
   clean `HOME` hides cached OAuth credentials. Unset `GEMINI_CLI_HOME` because
   it takes precedence over `HOME`, then pipe the prompt into `gemini` with one
   pinned model:

   ```sh
   env -u GEMINI_CLI_HOME HOME="$TMP_HOME" \
     XDG_CONFIG_HOME="$TMP_HOME/.config" \
     XDG_DATA_HOME="$TMP_HOME/.local/share" \
     GEMINI_SYSTEM_MD="$TMP_HOME/system.md" \
     GEMINI_CLI_TRUST_WORKSPACE=true \
     gemini -m <model> -e none -p "" -o json < /tmp/eval/prompt.txt
   ```

3. **Check host `file://` rule overrides:** On 2 to 3 CLs, add a conflicting
   host rule (for example, requiring `file://` links for all file references) to
   the `GEMINI_SYSTEM_MD` file and verify that `gerrit_review.md` still produces
   Gerrit URLs for touched files and zero Gerrit or `file://` links inside draft
   comment bodies.

4. **Check deterministic metrics and skim diffs:** Track non-Mermaid word count,
   inline code spans per paragraph, duplicated findings across sections, Mermaid
   diagrams on trivial changes, praise-only inline comments, `#b<line>` anchors
   on deletions, short-filename vs. full-path link text, and valid patchset
   URLs. Skim 3 to 5 paired outputs by hand to check finding recall and tone.
