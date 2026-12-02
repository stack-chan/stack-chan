import assert from 'node:assert/strict';
import {readFile} from 'node:fs/promises';

export async function guest(file) {
    const state={apps:new Map(),draws:[],sprites:new Map(),timer:0,frameCount:0,closed:false};
    const source=await readFile(file);
    const {instance}=await WebAssembly.instantiate(source.subarray(20),{stackchan:{call(op,p,size){
        const v=new DataView(instance.exports.memory.buffer,p,size);
        const u16=i=>v.getUint16(i,true);
        const text=(i,n)=>new TextDecoder().decode(new Uint8Array(v.buffer,p+i,n)).split('\0')[0];
        switch(op) {
        case 36: state.apps.set(text(4,65),v.getUint32(0,true));break;
        case 40:state.closed=true;break;
        case 41: state.sprites.set(v.getUint8(2),[u16(4),u16(6)]);break;
        case 42: {
            const count=u16(2);
            assert.ok(count<=128 && size===8+count*12);
            state.draws=Array.from({length:count},(_,i)=>{
                const off=8+i*12;
                return {kind:v.getUint8(off),slot:v.getUint8(off+1),x:v.getInt16(off+2,true),y:v.getInt16(off+4,true),
                    w:u16(off+6),h:u16(off+8),color:u16(off+10)};
            });
            state.frameCount++;break;
        }
        case 43: state.timer=v.getUint32(4,true);break;
        default: throw Error('Unexpected MiniApp ABI op '+op);
        }
        return 0;
    }}});
    const event=n=>assert.equal(instance.exports.stackchan_event(n),0);
    event(3);
    return Object.assign(state,{
        open(name){state.handle=state.apps.get(name);assert.ok(state.handle);state.timer=0;state.closed=false;
            state.sprites.clear();event(0x20000+state.handle);},
        leave(){event(0x30000+state.handle);},
        begin(x,y){event(0x70000+(x<<8)+y);},end(x,y){event(0x40000+(x<<8)+y);},
        tick(){state.timer=0;event(0x60000+state.handle);},
        words(){return state.draws.filter(c=>c.kind===2).map(c=>String.fromCharCode(c.slot)).join('');}
    });
}
