import https from 'node:https';

const responses = 'https://api.openai.com/v1/responses';
const speech = 'https://api.openai.com/v1/audio/speech';

function requireTrue(condition) {
    if (!condition) throw new Error('Invalid service exchange');
}

async function readBounded(stream, limit) {
    const chunks = [];
    let size = 0;
    for await (const chunk of stream) {
        size += chunk.length;
        requireTrue(size <= limit);
        chunks.push(chunk);
    }
    return Buffer.concat(chunks, size);
}

function completedEvent(raw) {
    let completed;
    for (const block of raw.toString('utf8').split(/\r?\n\r?\n/)) {
        const data = block.split(/\r?\n/).filter(line => line.startsWith('data:'))
            .map(line => line.slice(5).replace(/^ /, '')).join('\n');
        if (!data || data === '[DONE]') continue;
        requireTrue(!completed);
        const event = JSON.parse(data);
        requireTrue(!['error', 'response.failed', 'response.incomplete'].includes(event.type));
        if (event.type === 'response.completed') {
            requireTrue(event.response?.status === 'completed');
            completed = event;
        }
    }
    requireTrue(completed);
    return Buffer.from(JSON.stringify(completed));
}

async function main() {
    // The caller supplies an empty environment and uses private pipes for both directions.
    const {url, key, body} = JSON.parse(await readBounded(process.stdin, 64 * 1024));
    const model = url === responses;
    requireTrue(model || url === speech);
    requireTrue(typeof key === 'string' && /^[!-~]{1,1024}$/.test(key));
    if (model) {
        requireTrue(body.model === 'gpt-4o-mini' && body.stream === true && body.store === false);
        body.max_output_tokens = 64;
    } else {
        requireTrue(body.model === 'tts-1' && body.response_format === 'pcm' && body.voice === 'alloy');
        requireTrue(typeof body.input === 'string' && body.input.trim() && Buffer.byteLength(body.input) <= 512);
    }
    const limit = model ? 256 * 1024 : 512 * 1024;
    const payload = Buffer.from(JSON.stringify(body));
    const request = https.request(url, {
        method: 'POST',
        agent: false,
        minVersion: 'TLSv1.2',
        rejectUnauthorized: true,
        signal: AbortSignal.timeout(20000),
        headers: {
            'accept-encoding': 'identity',
            authorization: 'Bearer ' + key,
            'content-type': 'application/json',
            'content-length': payload.length,
        },
    });
    const response = await new Promise((resolve, reject) => {
        request.once('error', reject);
        request.once('response', resolve);
        request.end(payload);
    });
    try {
        requireTrue(response.statusCode === 200);
        const encoding = response.headers['content-encoding'];
        requireTrue(encoding === undefined || encoding.trim().toLowerCase() === 'identity');
        const mime = response.headers['content-type']?.split(';')[0].trim().toLowerCase();
        requireTrue(model ? mime === 'text/event-stream' :
            ['application/octet-stream', 'audio/pcm', 'audio/raw'].includes(mime));
        const bytes = await readBounded(response, limit);
        requireTrue(response.complete);
        if (!model) requireTrue(bytes.length > 0 && bytes.length % 2 === 0);
        process.stdout.write(model ? completedEvent(bytes) : bytes);
    } finally {
        response.destroy();
    }
}

main().catch(() => { process.exitCode = 1; });
