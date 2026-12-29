# Watched folder of the runtime_reload example

The example watches this folder while it runs (`DiskViewSource_t`):

- `<Id>.json` replaces the view `<Id>` (the Disk layer, above the view embedded in the binary). Copy `../views/Demo.json` here as `Demo.json`, edit it
  and save: the window follows. A broken file is refused and the last good version stays on screen.
- `Styles.json` is the global style sheet (copy a file of `../themes/`).
- Deleting a file brings back the layer under it.

The `.json` files written here (also by "Save to disk" in the view editor) are ignored by Git.
