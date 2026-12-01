// The fixture preserves source offsets just as the native JSON selector does.
export function selectJson(source, mode, key) {
    try {JSON.parse(source);} catch {return;}
    let pos=0;
    const tokens=/"(?:[^"\\]|\\.)*"|-?[0-9]+(?:\.[0-9]+)?(?:[eE][+-]?[0-9]+)?|true|false|null|[{}\[\],:]/gy;
    function token() {
        while (/\s/.test(source[pos]??'')) ++pos;
        tokens.lastIndex=pos;
        const match=tokens.exec(source);
        pos=tokens.lastIndex;
        return match[0];
    }
    function value() {
        const first=token(), start=pos-first.length, children=new Map;
        if(first==='{' || first==='[') {
            let i=0;
            while(true) {
                const before=pos, t=token();
                if(t==='}' || t===']')break;
                if(t===',')continue;
                let name=i++;
                if(first==='{'){name=JSON.parse(t);token();}else pos=before;
                children.set(name,value());
            }
        }
        return {start,end:pos,children};
    }
    const root=value();
    return mode ? root.children.get(key) : root;
}
