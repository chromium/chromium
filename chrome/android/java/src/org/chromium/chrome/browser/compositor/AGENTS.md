# Compositor (`chrome/android/java/.../browser/compositor`)

This file is the entry point for `AGENTS.md` guidance across the entire
`compositor/` directory. Before editing a class or subsystem listed below, you
MUST read its linked guide.

## Guides

- **`CompositorViewHolder` and its package-private collaborators:** Read
  [compositor_view_holder.md](compositor_view_holder.md).

## Extending this file

Keep this file as a short index so unrelated edits under `compositor/` do not
load unnecessary context.

- You MUST NOT add class-specific or subsystem-specific rules directly to this
  file.
- To document another class or subsystem in `compositor/`, add a dedicated
  `snake_case.md` file in this directory (for example, `compositor_view.md`)
  and add a bullet under **Guides** describing the class or subsystem it
  covers.
- Put rules scoped strictly to a subdirectory (such as `layouts/`, `overlays/`,
  or `scene_layer/`) in that subdirectory's own `AGENTS.md`.
