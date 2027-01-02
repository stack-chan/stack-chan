"""Pack the PC fixture's unmodified RGB565 surfaces into an offline viewer."""
import base64
import json
from pathlib import Path
import sys
import zlib

folder = Path(sys.argv[1])
samples = [list(map(int, line.split(","))) for line in (folder / "faces.csv").read_text().splitlines()]
frames = []
size = 320 * 240 * 2
with (folder / "faces.rgb565").open("rb") as source:
    for *_, diff in samples:
        a, b = source.read(size), source.read(size)
        assert len(a) == len(b) == size
        if diff:
            assert sum(x != y for x, y in zip(memoryview(a).cast("H"), memoryview(b).cast("H"))) == diff
        else:
            assert a == b
        frames.append(base64.b64encode(zlib.compress(a+b)).decode())
    assert not source.read(1)

page = """<!doctype html><html lang=ja><meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>3DFace 画素比較</title>
<style>
body{margin:5vw auto;padding:0 4vw;max-width:1100px;font:16px/1.6 system-ui;background:#10171c;color:#eef6f7}
h1{font-size:26px;margin:0}p,output{color:#b9cbd3}section{display:grid;grid-template-columns:repeat(auto-fit,minmax(265px,1fr));gap:16px}
canvas{display:block;width:100%;image-rendering:pixelated;margin-top:8px}button,select{font:inherit;color:inherit;background:#233744;border:1px solid #597382;border-radius:6px;padding:6px 12px;margin:4px 0}
input{width:100%;accent-color:#67dcb5}b{color:#67dcb5}figure{margin:16px 0}
</style>
<h1>標準 3DFace の画素比較</h1>
<p id=summary></p>
<button id=prev>前へ</button> <select id=pick aria-label="比較する画面"></select> <button id=next>次へ</button>
<button id=mismatch>次の差分へ</button>
<input type=range min=0 id=slider aria-label="サンプル番号">
<output id=info></output>
<section><figure>旧 native<canvas width=320 height=240></canvas></figure>
<figure>通常 Wasm MOD<canvas width=320 height=240></canvas></figure>
<figure>異なる画素（赤）<canvas width=320 height=240></canvas></figure></section>
<p>PC 上の RGB565 出力。画面ごとに同じ入力と時刻を使用。時刻はテスト内の経過時間です。実機の録画ではありません。</p>
<script>
const rows=ROWS, frames=FRAMES, n=rows.length;
const labels='拍手 考える じゃんけん 自由操作 顔 デモ 眉 怒り 汗 涙 ハート 睡眠 マイク 本 ギター マグカップ ボンゴ DJ 鍵盤 レバー ハンドル カメラ 泡立て器 絵筆 水やり 虫眼鏡 自動演技'.split(' ');
const el=id=>document.getElementById(id),pick=el('pick'),slider=el('slider');
let index=0;
slider.max=n-1;
el('summary').textContent=n+' 組のうち '+rows.filter(r=>!r[4]).length+' 組で完全一致。最大差は '+Math.max(...rows.map(r=>r[4]))+' / 76,800 画素。';
rows.forEach(([t,g,r,e,d],i)=>pick.add(new Option((i+1)+'　'+labels[r<0?g:r]+(e<0?'':' ＋ '+labels[e])+(d?'　差 '+d:''),i)));
async function show(i){
  index=(i+n)%n;
  const k=index;
  pick.value=slider.value=k;
  const raw=Uint8Array.from(atob(frames[k]),c=>c.charCodeAt(0));
  const stream=new Blob([raw]).stream().pipeThrough(new DecompressionStream('deflate'));
  const pixels=new Uint16Array(await new Response(stream).arrayBuffer());
  if(index!==k)return;
  el('info').textContent=rows[k][0]+' ms　｜　差 '+rows[k][4]+' 画素';
  document.querySelectorAll('canvas').forEach((canvas,j)=>{
    const ctx=canvas.getContext('2d'),img=ctx.createImageData(320,240);
    for(let p=0;p<76800;p++){
      const c=j===2?(pixels[p]===pixels[p+76800]?0:0xf800):pixels[p+j*76800];
      img.data[4*p]=(c>>11)*255/31;
      img.data[4*p+1]=((c>>5)&63)*255/63;
      img.data[4*p+2]=(c&31)*255/31;
      img.data[4*p+3]=255;
    }
    ctx.putImageData(img,0,0);
  });
}
el('prev').onclick=()=>show(index-1);
el('next').onclick=()=>show(index+1);
el('mismatch').onclick=()=>{for(let i=1;i<=n;i++)if(rows[(index+i)%n][4])return show(index+i)};
pick.onchange=()=>show(+pick.value);
slider.oninput=()=>show(+slider.value);
show(rows.findIndex(r=>r[1]===13)+1);
</script></html>"""
(folder / "comparison.html").write_text(page.replace("ROWS", json.dumps(samples)).replace("FRAMES", json.dumps(frames)), encoding="utf8")
