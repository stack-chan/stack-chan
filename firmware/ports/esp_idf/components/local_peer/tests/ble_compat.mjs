import {execFileSync} from "node:child_process";
import {webcrypto} from "node:crypto";
import assert from "node:assert/strict";
import {mkdtemp,rm} from "node:fs/promises";
import {tmpdir} from "node:os";
import {join,dirname,resolve} from "node:path";
import {fileURLToPath,pathToFileURL} from "node:url";
const base=resolve(dirname(fileURLToPath(import.meta.url)),"..");
const work=await mkdtemp(join(tmpdir(),"stackchan-nus-"));
try {
    const {encodeBLELocalPeerRecord, BLELocalPeerRecordDecoder}=await import(pathToFileURL(resolve(base,"../../../../../web/local-peer/ble-local-peer.mjs")));
    const sourceId="0123456789AB",peer="112233445566",all="FFFFFFFFFFFF";
    const payload=Uint8Array.from({length:234},(_,i)=>i);
    const key=new Uint8Array(await webcrypto.subtle.digest("SHA-256",new TextEncoder().encode("stackchan-local-peer-auth-v1:example-key-with-16")));
    const records=[];
    for (const [kind,destinationId,data,auth] of [[1,all,new Uint8Array(),undefined],[2,all,payload,undefined],[2,peer,payload,key]]) {
        records.push(Buffer.from(await encodeBLELocalPeerRecord({kind,sourceId,destinationId,payload:data},auth,webcrypto)));
    }
    execFileSync("g++",["-std=c++20","-O2","-I",resolve(base,"../../../../../firmware/runtime"),"-I",resolve(base,"../../../../../firmware/abi/include"),resolve(base,"../../../../../firmware/runtime/local_peer/ble_record.cpp"),join(base,"tests/ble_record.cpp"),"-o",join(work,"codec")]);
    const output=execFileSync(join(work,"codec"),[],{input:Buffer.concat([Buffer.from("noise"),...records])});
    assert.deepEqual(output,Buffer.concat(records));
    const decoder=new BLELocalPeerRecordDecoder();
    let decoded=[];
    for(let i=0;i<output.length;i+=20) decoded.push(...decoder.push(output.subarray(i,i+20)));
    assert.equal(decoded.length,3);
    assert.equal(decoded[2].payload.length,234);
    console.log("Original Web Bluetooth client and native SLB1 decoder round-tripped three records at 20-byte boundaries.");
} finally {await rm(work,{recursive:true,force:true});}
