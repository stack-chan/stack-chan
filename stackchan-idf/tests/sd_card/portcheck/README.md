# One-file CoreS3 SD install trial

The seed and cleanup firmware accept USB console commands for one file, `/mods/PortCheck20261201.scmod`. Each image embeds the generation-zero package built from the ordinary `hello_balloon` MOD. Booting or querying either image leaves the card untouched. The production build does not include this fixture.

## Build

Run the following with ESP-IDF 5.5.2 and a wasm32 C++ toolchain on PATH. Set `CHECKOUT` to a disposable copy of the full repository, `FIXTURE` to this directory, and `OUT` to an existing output directory outside the build. Prepare the dependencies as for a regular CoreS3 build. Use an sdkconfig with the USB touch console, FAT long filenames and the servo driver set to `none`. Both images and the ordinary host must use the same partition table.

```sh
cd "$CHECKOUT/stackchan-idf"
python3 tools/mod.py build packages/hello_balloon/mod.cpp -o "$OUT/PortCheck20261201.scmod"
python3 "$FIXTURE/contract.py" "$OUT/PortCheck20261201.scmod"
for mode in seed cleanup; do
  python3 "$FIXTURE/install.py" "$CHECKOUT" "$OUT/PortCheck20261201.scmod" "$mode"
  idf.py -B "$OUT/build" build
  cp "$OUT/build/stack-chan-host.bin" "$OUT/$mode.bin"
done
sha256sum "$OUT/PortCheck20261201.scmod" "$OUT/seed.bin" "$OUT/cleanup.bin"
```

## Run

1. Save and verify the six regions used by the CoreS3 HIL runner. Keep the ordinary startup MOD installed. With the seed host running, wait for `mod-boot: ready` and send the line `sdtrial status`. Expect `sd-trial: mode=seed status=ready`.
2. Send `sdtrial seed PortCheck20261201.scmod`. The worker mounts the existing card and opens the fixed path with `O_CREAT | O_EXCL | O_WRONLY`. In the pinned ESP-IDF FAT VFS this maps to `FA_CREATE_NEW`, and an existing FAT entry returns `EEXIST`. The worker synchronizes and closes the new file, then compares its complete contents and checks for EOF. The `created` status means all checks passed. Send `sdtrial status` again if the first response was missed. Before resetting, record the positive `created` result, device, filename and archive hash in the trial journal. A collision, including an identical pre-existing file, does not establish ownership.
3. From the ordinary Japanese splash, open MODs and select the file. With this one entry, native RGB565 frame CRCs are `dd4149e8` for the list and `b07d26cf` for confirmation. Cancel, select again and confirm installation. Check the active generation after reboot and the visible greeting and touch transitions in `tests/balloon_cores3.py`.
4. Only after checking the seed journal for this board and card, use the matching cleanup host. Send `sdtrial status`, then `sdtrial cleanup PortCheck20261201.scmod`. The worker compares every byte, checks EOF, unlinks that exact path and verifies that opening its directory entry with `stat` now returns `ENOENT`. Require `sd-trial: mode=cleanup status=removed`. The fixture creates no directory and stores no marker in NVS. An incomplete creation, an unconfirmed seed or a mismatch requires investigation before any cleanup.
5. Restore and verify the original six flash regions and the previous ready generation. The data on the removable card is separate from this flash backup.

The Windows runner performs these steps with the ordinary host between the seed and cleanup hosts. Supply a previous verified backup from the same board and the parser directory from ESP-IDF 5.5.2.

```powershell
python tests/sd_card/install_cores3.py --port COM12 --previous $backup --standard $standard --fixture "$out/PortCheck20261201.scmod" --seed "$out/seed.bin" --ordinary $hostImage --cleanup "$out/cleanup.bin" --table $partitionTable --splash-crc 156b2a39 --list-crc dd4149e8 --confirm-crc b07d26cf --nvs-parser-dir "$env:IDF_PATH/components/nvs_flash/nvs_partition_tool"
```
