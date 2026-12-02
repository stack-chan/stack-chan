const utf8=new TextDecoder(), encode=new TextEncoder();
export function encodeModel(bytes) {
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const end=4+view.getUint32(0,true);
    let json='';
    for(let at=4;at<end;) {
        const kind=view.getUint32(at,true), n=view.getUint32(at+4,true);
        at+=8;
        const source=bytes.subarray(at,at+n);at+=n;
        if(kind===8) {
            if(n!==8) return -4;
            json+=new DataView(source.buffer,source.byteOffset,n).getBigUint64(0,true).toString();
        } else if(kind===7) {
            const s=utf8.decode(source);JSON.parse("["+s+"]");json+=s;
        } else if(kind>=4) {
            const d=new DataView(source.buffer,source.byteOffset,source.byteLength), fields=[];
            for(let p=0;p<source.length;){const len=d.getUint32(p,true);p+=4;fields.push(utf8.decode(source.subarray(p,p+len)));p+=len;}
            if(kind===9)json+=JSON.stringify({type:'message',role:'user',content:[{type:'input_text',text:fields[0]}]});
            else if(kind===10)json+=JSON.stringify({type:'message',role:'assistant',id:fields[0]||undefined,phase:fields[1]||undefined,content:[{type:'output_text',text:fields[2]}]});
            else if(kind===4)json+=JSON.stringify({type:'function_call',id:fields[0],call_id:fields[1],name:fields[2],arguments:fields[3]});
            else if(kind===5)json+=JSON.stringify({type:'function_call_output',call_id:fields[0],output:fields[1]});
            else json+=JSON.stringify({type:'function',name:fields[0],description:fields[1],parameters:JSON.parse(fields[2]),strict:fields[3]?JSON.parse(fields[3]):undefined});
        } else if(kind===3) json+=Buffer.from(source).toString('base64');
        else {
            const text=utf8.decode(source);
            if(kind===2) JSON.parse(text);
            json+=kind===1?JSON.stringify(text):text;
        }
    }
    JSON.parse(json);
    const result=encode.encode(json);
    bytes.set(result,4);
    return result.length;
}
export function decodeModel(bytes) {
    const view=new DataView(bytes.buffer,bytes.byteOffset,bytes.byteLength);
    const r=JSON.parse(utf8.decode(bytes.subarray(4,4+view.getUint32(0,true)))).response;
    if(!r) return -4;
    let at=4;
    const word=n=>{view.setUint32(at,n,true);at+=4;};
    const text=s=>{const b=encode.encode(s);word(b.length);bytes.set(b,at);at+=b.length;};
    word(Number(r.status==='completed'));word(Number(Boolean(r.usage)));word(r.usage?.input_tokens??0);word(r.usage?.output_tokens??0);
    text(r.id);word(r.output.length);
    for(const i of r.output) {
        if(i.type==='message') {
            word(0);text(i.id);word(i.phase==='final_answer'?2:i.phase==='commentary'?1:0);word(i.content.length);
            for(const part of i.content){word(Number(part.type==='refusal'));text(part.text??part.refusal);}
        }else if(i.type==='function_call'){
            word(1);text(i.id);text(i.call_id);text(i.name);text(i.arguments);
        }else{word(2);text(i.id);text(JSON.stringify(i));}
    }
    return at-4;
}
