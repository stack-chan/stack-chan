# MCP server package

`mod/` is the browser-visible copy of `firmware/ports/moddable/mods/examples/mcp/`.
The MOD Gallery test requires the executable source files to stay byte-for-byte identical.

The Gallery deployment builds the CoreS3 archive for the current Host API.

The MOD imports `ecma-wifi`, `mcp-server`, and `face-state` from the installed host.
Its archive contains only the MOD code; the host connectivity manifest exports `ecma-wifi`.
Do not include the host connectivity manifest in the MOD, which would bundle a second copy of host modules.
