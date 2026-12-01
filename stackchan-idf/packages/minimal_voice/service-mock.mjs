import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {readFile} from 'node:fs/promises';
import {isDeepStrictEqual} from 'node:util';
import {runSmoke} from './service-host.mjs';

const packageBytes = await readFile(process.argv[2]);
const responses = 'https://api.openai.com/v1/responses';
const speech = 'https://api.openai.com/v1/audio/speech';
const sequence = [responses, speech, responses, speech];
const pcm = [4800, 6002].map((size, turn) => Buffer.from(
    Array.from({length: size}, (_, index) => (index * 3 + turn) % 256)));
const reasoning = {type: 'reasoning', id: 'rs-1', summary: []};
const replies = ['Hi there!', 'You said hello.'];

function message(turn) {
    return {id: 'msg-' + turn, type: 'message', role: 'assistant', phase: 'final_answer',
        content: [{type: 'output_text', text: replies[turn]}]};
}

function completed(turn) {
    const output = turn === 0 ? [reasoning, message(turn)] : [message(turn)];
    return {type: 'response.completed', response: {id: 'resp-' + turn, status: 'completed', output}};
}

function user(text) {
    return {type: 'message', role: 'user', content: [{type: 'input_text', text}]};
}

// Verify call counts outside the provider so that an unexpected request cannot
// masquerade as the provider failure expected by a negative test.
async function scenario(fault) {
    const calls = [];
    function post(url, body) {
        const index = calls.length;
        calls.push({url, body});
        if (index === fault?.index) return fault.respond();
        return url === responses ? Buffer.from(JSON.stringify(completed(index / 2))) : pcm[(index - 1) / 2];
    }
    if (fault) await assert.rejects(() => runSmoke(packageBytes, post));
    else {
        const result = await runSmoke(packageBytes, post);
        assert.deepEqual(result, {responses: 2, speech: 2, drains: 2, samples: pcm.map(audio => audio.length / 2)});
    }

    const limit = fault ? fault.index + 1 : sequence.length;
    assert.deepEqual(calls.map(call => call.url), sequence.slice(0, limit));
    for (let index = 0; index < calls.length; index++) {
        const {body} = calls[index];
        if (index % 2 === 1) {
            assert.ok(isDeepStrictEqual(body, {model: 'tts-1', voice: 'alloy', response_format: 'pcm',
                input: replies[(index - 1) / 2]}), 'Speech must use the current model answer');
        } else {
            const expected = [user('Hello.')];
            if (index === 2) expected.push(reasoning, message(0), user('What did I just say?'));
            assert.ok(isDeepStrictEqual(body.input, expected), 'Unexpected conversation history');
            assert.equal(body.model, 'gpt-4o-mini');
            assert.equal(body.store, false);
            assert.equal(body.stream, true);
            assert.ok(Number.isInteger(body.max_output_tokens) && body.max_output_tokens > 0 &&
                body.max_output_tokens <= 64, 'Missing output-token bound');
        }
    }
}

await scenario();
for (let index = 0; index < sequence.length; index++) {
    await scenario({index, respond() { throw new Error('simulated transport failure'); }});
}
for (const invalid of [
    'invalid JSON',
    JSON.stringify({...completed(0), type: 'response.failed'}),
    JSON.stringify({type: 'response.completed', response: {...completed(0).response, status: 'incomplete'}}),
    JSON.stringify({type: 'response.completed', response: {...completed(0).response, output: []}}),
]) {
    await scenario({index: 0, respond: () => Buffer.from(invalid)});
}
for (const invalid of [Buffer.alloc(0), Buffer.alloc(3)]) {
    await scenario({index: 1, respond: () => invalid});
}
await scenario({index: 2, respond() {
    const event = completed(1);
    event.response.output[0].content[0].text = 'You asked about the weather.';
    return Buffer.from(JSON.stringify(event));
}});
const fixture = fileURLToPath(new URL('./service-encoding-fixture.mjs', import.meta.url));
function transport(encoding) {
    return spawnSync(process.execPath, [fixture], {
        env: encoding === undefined ? {} : {FIXTURE_ENCODING: encoding},
        input: JSON.stringify({url: speech, key: 'fixture', body: {
            model: 'tts-1', voice: 'alloy', response_format: 'pcm', input: replies[0],
        }}),
    });
}
for (const encoding of [undefined, 'IdEnTiTy']) {
    const result = transport(encoding);
    assert.equal(result.status, 0);
    assert.deepEqual(result.stdout, Buffer.from([0, 0]));
}
for (const encoding of ['gzip', '', 'identity, identity', 'identity, gzip']) {
    let result;
    await scenario({index: 1, respond() {
        result = transport(encoding);
        if (result.status !== 0) throw new Error('transport rejected');
        return result.stdout;
    }});
    assert.equal(result.status, 1);
    assert.equal(result.stdout.length, 0);
    assert.equal(result.stderr.length, 0);
}
console.log('PASS offline minimal_voice service smoke');
