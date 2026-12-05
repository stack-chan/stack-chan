# Building a MOD outside this repository

Start with [the Japanese guide](../../tools/mod-cli/GUIDE.ja.md) and [hello](../../tools/mod-cli/examples/00-hello).
Build from your own npm project with `stackchan-mod build`. The compiler accepts
TypeScript, includes the public declarations and stamps the host generation.
It never builds or installs the host.

For maintainers, generate the Linux x64 compiler package in `firmware`:

```sh
npm run mod:pack-tools -- ./packages --bundle-linux-x64
```

Omit `--bundle-linux-x64` to pack the CLI and declarations without the
compiler tools. That variant needs the matching Moddable tools on the PATH.

Use `context.connectivity.listenHttp()` and `context.conversation.start()`:
the CLI rejects direct runtime imports of the host HTTP and voice modules.
Plain HTTP listeners are visible on the device's network. Do not expose
private data or device controls with this sample.

These MODs require host API 6. The firmware is a separate artifact.
ESP-IDF uses a different MOD format and does not load XSA.
