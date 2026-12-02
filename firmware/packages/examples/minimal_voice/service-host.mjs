import {isDeepStrictEqual} from 'node:util';
import {decodeModel, encodeModel} from '../../../ports/esp_idf/tests/ai_stackchan/model_fixture.mjs';

const responses = 'https://api.openai.com/v1/responses';
const speech = 'https://api.openai.com/v1/audio/speech';
const questions = ['Hello.', 'What did I just say?'];
const token = 'service-smoke-placeholder';
const user = text => ({type: 'message', role: 'user', content: [{type: 'input_text', text}]});

function check(ok) {
    if (!ok) throw new Error('MOD service contract failed');
}

function readAnswer(bytes) {
    const event = JSON.parse(bytes.toString('utf8'));
    const response = event.response;
    check(event.type === 'response.completed' && response?.status === 'completed' &&
        typeof response.id === 'string' && response.id && Array.isArray(response.output));
    const history = [];
    let answer;
    for (const item of response.output) {
        if (item.type === 'reasoning' && !answer) {
            history.push(item);
            continue;
        }
        check(!answer && item.type === 'message' && item.role === 'assistant' &&
            typeof item.id === 'string' && item.id && (!item.phase || item.phase === 'final_answer') &&
            item.content?.length === 1 && item.content[0].type === 'output_text');
        answer = item.content[0].text;
        check(typeof answer === 'string' && answer.trim() && Buffer.byteLength(answer) <= 512);
        const message = {type: 'message', role: 'assistant', id: item.id,
            content: [{type: 'output_text', text: answer}]};
        if (item.phase) message.phase = item.phase;
        history.push(message);
    }
    check(answer);
    return {answer, history};
}

export async function runSmoke(packageBytes, post) {
    const pkg = Buffer.from(packageBytes);
    check(pkg.toString('ascii', 0, 4) === 'SCM1' && pkg.length <= 524288 &&
        pkg.readUInt32LE(4) === pkg.length - 20);
    const wasm = await WebAssembly.compile(pkg.subarray(20));
    let guest, leased = false, muted = false, scheduled = false, active;
    let exchanges = 0, drains = 0, closes = 0;
    let answer, history, pcm, supplied = 0, played = 0, received = false;
    const samples = [];
    function host(op, p, n) {
        const bytes = Buffer.from(guest.exports.memory.buffer, p, n);
        const word = offset => bytes.readUInt32LE(offset);
        const set = (offset, value) => bytes.writeUInt32LE(value, offset);
        switch (op) {
        case 474: return encodeModel(bytes);
        case 475: return decodeModel(bytes);
        case 90: { // Preference.get
            const field = i => bytes.toString('utf8', i, i + 16).split('\0')[0];
            check(field(0) === 'ai');
            if (field(16) === 'model') return -3;
            check(field(16) === 'token');
            set(32, 3); set(36, token.length); bytes.write(token, 44);
            break;
        }
        case 25: set(0, 1); break; // Network.wait
        case 32: check(word(0) > 0 && !scheduled); scheduled = true; break;
        case 11: check(!leased && closes === 0); leased = true; break;
        case 12: check(leased && word(0) === 0); muted = true; break;
        case 21: { // Http.open
            check(leased && muted && !active && exchanges < 4 && drains === Math.floor(exchanges / 2));
            const model = exchanges % 2 === 0;
            let offset = 24;
            const fields = [];
            for (let i = 1; i <= 4; ++i) {
                const end = offset + word(i * 4);
                check(end <= bytes.length);
                fields.push(bytes.toString('utf8', offset, end));
                offset = end;
            }
            const [url, mime, auth, json] = fields;
            check(offset === bytes.length && word(0) === 1 && url === (model ? responses : speech) &&
                mime === 'application/json' && auth === 'Bearer ' + token);
            const body = JSON.parse(json);
            if (model) {
                const input = [user(questions[0])];
                if (drains) input.push(...history, user(questions[1]));
                check(Number.isSafeInteger(body.max_output_tokens) && body.max_output_tokens > 0);
                check(isDeepStrictEqual(body, {model: 'gpt-4o-mini', stream: true, store: false,
                    instructions: 'Reply in one short sentence.', input, max_output_tokens: body.max_output_tokens}));
                body.max_output_tokens = Math.min(64, body.max_output_tokens);
            } else {
                check(isDeepStrictEqual(body, {model: 'tts-1', voice: 'alloy', response_format: 'pcm', input: answer}));
            }
            ++exchanges;
            const result = post(url, body);
            check(Buffer.isBuffer(result));
            if (model) {
                check(result.length <= 32768);
                ({answer, history} = readAnswer(result));
                if (drains === 1) check(/\bhello\b/i.test(answer));
                active = {model, result};
            } else {
                check(result.length && result.length % 2 === 0 && result.length <= 512 * 1024);
                pcm = result; supplied = played = 0;
                active = {model};
            }
            received = false;
            set(20, 200);
            break;
        }
        case 461: // Text.receive
            check(active?.model && !received && active.result.length <= n);
            received = true;
            active.result.copy(bytes);
            return active.result.length;
        case 22: { // Http.read
            check(active && !active.model && !received && n > 4);
            const count = pcm.copy(bytes, 4, supplied, supplied + Math.min(n - 4, pcm.length - supplied));
            set(0, count); supplied += count;
            if (!count) received = true;
            break;
        }
        case 23: check(active && received); active = undefined; break;
        case 15: { // Audio.write
            const audio = bytes.subarray(4);
            check(leased && pcm && word(0) === 24000 && audio.length && audio.length % 2 === 0 &&
                played + audio.length <= supplied && audio.equals(pcm.subarray(played, played + audio.length)));
            played += audio.length;
            break;
        }
        case 79: // Audio.drain
            check(!active && pcm && played === pcm.length && exchanges === (drains + 1) * 2);
            samples.push(played / 2); pcm = undefined; ++drains;
            break;
        case 16: check(leased && !active && drains === 2); leased = false; ++closes; break;
        default: throw new Error('Unexpected MOD host operation ' + op);
        }
        return 0;
    }
    guest = await WebAssembly.instantiate(wasm, {stackchan: {call: host}});
    check(guest.exports.stackchan_abi_version() === 1 && guest.exports.stackchan_event(3) === 0);
    for (let tick = 0; scheduled && tick < 2048; ++tick) {
        scheduled = false;
        check(guest.exports.stackchan_event(4) === 0);
    }
    check(!scheduled && !leased && !active && exchanges === 4 && drains === 2 && closes === 1);
    return {responses: 2, speech: 2, drains, samples};
}
