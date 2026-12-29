# OverlayUI: instructions for agents

OverlayUI is a generic declarative UI library for Dear ImGui (views in JSON, ViewModels, style sheets, runtime reload, MCP tools). It must stay
independent of any host application: no host-specific names, models or paths in the library, its tests or its examples.

Skills (`.claude/skills/<name>/SKILL.md`, Agent Skills format: an agent that does not load skills reads the `SKILL.md`, then the
`references/` files it points to):

- `overlayui-dev`: building, testing and changing the library (layout, commands, rules of the code, how to add a control, a tool or a test).
- `overlayui-design`: designing and theming the views of a running host through the `ui_*` MCP tools (every tool is described in its
  `references/tools.md`).

The `overlay_*` / `imgui_*` tools served next to them come from InGameOverlay: its skill `ingameoverlay-mcp` describes them.

The reference documentation is `README.md` (formats, classes, tools) and `tests/README.md` (what each suite covers). Keep both up to date with
the code, and the skills too when a tool or a workflow changes.
