import assert from 'node:assert/strict';
import {guest} from '../../../ports/esp_idf/tests/miniapp_guest.mjs';
const app=await guest(process.argv[2]);
app.open('sample.stackchan-catch');
assert.ok(app.words().includes('TAPCENTER') && app.sprites.size===9);
app.begin(0,50);assert.equal(app.timer,0);
app.begin(160,50);assert.equal(app.timer,600);
app.end(160,50);app.begin(35,110);
function player(){return app.draws.find(c=>c.kind===1 && c.w===48).slot;}
assert.equal(player(),0);
for(let i=0;i<9;i++) app.tick();
assert.ok(app.words().includes('SCORE001'));
app.begin(270,100);app.begin(270,100);assert.equal(player(),2);
for(let i=0;i<150 && app.timer;i++) app.tick();
assert.ok(app.words().includes('GAMEOVER') && app.timer===0);
app.begin(160,40);assert.ok(app.words().includes('SCORE000') && app.timer===600);
app.leave();let frames=app.frameCount;app.tick();assert.equal(frames,app.frameCount);
console.log('PASS CATCH title, lane movement, catch, misses, restart and disposal');
