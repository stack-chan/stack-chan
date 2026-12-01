import {spawnSync} from 'node:child_process';
import {readFile} from 'node:fs/promises';
import {performance} from 'node:perf_hooks';
import {fileURLToPath} from 'node:url';
import {runSmoke} from './service-host.mjs';

const [mode, file, ...extra] = process.argv.slice(2);
const transport = fileURLToPath(new URL('./service-transport.mjs', import.meta.url));

async function main() {
    if (mode !== '--live-once' || !file || extra.length) {
        throw new Error('usage');
    }
    // Node can print spawn arguments and private pipe input in diagnostic mode.
    if (process.env.NODE_DEBUG || process.env.NODE_DEBUG_NATIVE || process.env.NODE_OPTIONS ||
        process.execArgv.length) throw new Error('diagnostics');
    const key = process.env.OPENAI_API_KEY;
    if (!key || !/^[!-~]{1,1024}$/.test(key)) throw new Error('credential');
    delete process.env.OPENAI_API_KEY;
    const wasm = await readFile(file);
    const deadline = performance.now() + 60000;
    let attempts = 0;
    const counts = await runSmoke(wasm, (url, body) => {
        const remaining = Math.floor(deadline - performance.now());
        if (remaining <= 0 || attempts >= 4) throw new Error('budget');
        attempts++;
        const child = spawnSync(process.execPath, [transport], {
            env: {},
            input: JSON.stringify({url, key, body}),
            stdio: ['pipe', 'pipe', 'ignore'],
            timeout: Math.min(remaining, 21000),
            killSignal: 'SIGKILL',
            maxBuffer: 512 * 1024,
        });
        if (child.error || child.status !== 0) throw new Error('transport');
        return child.stdout;
    });
    if (performance.now() > deadline || attempts !== 4) throw new Error('incomplete');
    console.log('PASS', counts);
}

main().catch(() => {
    console.error('Smoke failed. Requires --live-once <normal.scmod> and an injected OPENAI_API_KEY. No retry.');
    process.exitCode = 1;
});
