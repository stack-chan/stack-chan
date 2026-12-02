// Child process fixture: exercise the transport with an in-memory HTTP response.
import https from 'node:https';
import {EventEmitter} from 'node:events';
import {Readable} from 'node:stream';
import {gzipSync} from 'node:zlib';

https.request = (url, options) => {
    if (options.headers['accept-encoding'] !== 'identity') process.exit(2);
    const request = new EventEmitter();
    request.end = () => {
        const encoding = process.env.FIXTURE_ENCODING;
        const pcm = Buffer.from([0, 0]);
        const body = encoding === 'gzip' ? gzipSync(pcm) : pcm;
        if (body.length % 2 !== 0) process.exit(3);
        const response = Readable.from([body]);
        response.statusCode = 200;
        response.complete = true;
        response.headers = {'content-type': 'audio/pcm'};
        if (encoding !== undefined) response.headers['content-encoding'] = encoding;
        request.emit('response', response);
    };
    return request;
};
await import('./service-transport.mjs');
