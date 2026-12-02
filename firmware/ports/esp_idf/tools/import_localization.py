"""Convert ja/en/zh-CN JSON catalogs to a host or guest C++ table."""
import argparse
import json
from pathlib import Path

def convert(directory,host):
    locales=("ja","en","zh-CN")
    messages=[json.loads((directory/(lang+".json")).read_text(encoding="utf-8")) for lang in locales]
    if host:
        for table,title,empty in zip(messages,("ミニアプリ","Mini Apps","应用"),
                                     ("ミニアプリがありません","No mini apps","无应用")):
            table.update({"miniApps.title":title,"miniApps.empty":empty})
    quote=lambda s:json.dumps(s,ensure_ascii=False)
    lines=[]
    for key in sorted(set.union(*(set(t) for t in messages))):
        texts=[quote(t[key]) if key in t else quote(key) if host else "nullptr" for t in messages]
        lines.append("{"+quote(key)+",{"+",".join(texts)+"}},")
    return "\n".join(lines)+"\n"

if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--host",action="store_true")
    args=parser.parse_args()
    args.output.write_text(convert(args.directory,args.host),encoding="utf-8")
