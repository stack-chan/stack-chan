# Building a MOD outside this repository

Use a checkout of Stack-chan matching the host generation you intend to target,
and the corresponding Moddable SDK. In your own MOD directory use a manifest
like this (replace the absolute example path):

```json
{
  "include": ["/path/to/stack-chan/firmware/typings/mod/manifest.json"],
  "modules": { "mod": "./mod" }
}
```

Copy [example.ts](./example.ts) to `mod.ts`. The include provides the standard
MOD settings, the public TypeScript declarations (including voice and Scene), and the
host generation marker. It does not bundle host implementations. Use the
[normal firmware commands](../../docs/flashing-firmware.md) with your
manifest's absolute path, for example
`npm run mod:build -- /path/to/my-mod/manifest.json` in the firmware directory.
This command builds an XSA without flashing the device. An ESP-IDF host uses a different MOD format and cannot load this archive.

For a no-hardware smoke test, run `bash scripts/smoke-external-mod-lin.sh` in
the firmware directory with Moddable and Xvfb configured. The test creates a
project outside the checkout, builds a genuine XSA and runs its Scene operations on the real
simulator host. It then builds the same source without the generation marker
and checks that the host does not invoke it.
