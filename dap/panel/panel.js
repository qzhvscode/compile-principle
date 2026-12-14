'use strict';
const $ = id => document.getElementById(id);
let data, index = 0, timer = null, selected = null;
let sourceRows=[], codeRows=[], quadRows=[];
function item(parent, tag, text, cls) {
  const e = document.createElement(tag);
  if (cls) e.className = cls;
  e.textContent = text;
  parent.append(e);
  return e;
}
function row(id, number, text, choose) {
  const li = item($(id),'li','');
  li.tabIndex = 0;
  item(li,'span',number,'n');
  li.append(document.createTextNode(text));
  li.onclick = choose;
  li.onkeydown = e => { if (e.key === 'Enter') choose(); };
  return li;
}
function select(value) { selected=value; highlight(); }
function load(d) {
  if (d.schema!==1 || !d.states?.length || !Array.isArray(d.code) || typeof d.source!=='string')
    throw Error('请选择由 export-trace.js 生成的 JSON。');
  stop();
  data=d; index=0; selected=null; sourceRows=[]; quadRows=[]; codeRows=[];
  $('message').textContent='';
  for (const id of ['source','quad','code']) $(id).replaceChildren();
  d.source.trimEnd().split(/\r?\n/).forEach((s,i) => {
    sourceRows[i+1]=row('source',i+1,s,() => select({line:i+1}));
  });
  for (const raw of d.quadText.split(/\r?\n/)) {
    const match=/^\s*(\d+)\s+(\d+)\s+(\S+\s+.*)$/.exec(raw);
    if (!match) continue;
    const id=+match[1], line=+match[2];
    quadRows.push({id,line,li:row('quad',id,match[3],() => select({quad:id,line}))});
  }
  if (!quadRows.length) item($('quad'),'li','未附四元式');
  d.code.forEach((v,pc) => {
    codeRows[pc]=row('code',pc,v.op+' '+v.l+','+v.a,() => select({pc,line:v.line,quad:v.quad}));
  });
  $('compare').hidden = !d.comparison;
  const rows=$('compare').querySelector('tbody'); rows.replaceChildren();
  if (d.comparison) for (const [level,m] of [['-O0',d.comparison.base],['-O2',d.comparison.optimized]]) {
    const r=item(rows,'tr','');
    for (const v of [level,m.instructions,m.steps,m.peak,m.error || (m.output.join(' ') || '—')]) item(r,'td',v);
  }
  $('step').max=d.states.length-1;
  $('filename').textContent=d.name;
  draw();
}
function mark(li,active) {
  if (!li) return;
  if (active && !li.classList.contains('active')) {
    const parent=li.parentElement;
    const offset=li.offsetTop - parent.offsetTop;
    if (offset<parent.scrollTop || offset+li.clientHeight>parent.scrollTop+parent.clientHeight)
      parent.scrollTop=Math.max(0,offset-parent.clientHeight/2);
  }
  li.classList.toggle('active',active);
}
function highlight() {
  const pc=data.states[index].pc;
  const sel=selected || {pc,...data.code[pc]};
  sourceRows.forEach((li,line)=>mark(li,line===sel.line));
  quadRows.forEach(q=>mark(q.li,q.line===sel.line && (sel.quad==null || sel.quad===q.id)));
  codeRows.forEach((li,n)=>{
    const i=data.code[n];
    mark(li,sel.pc!=null ? n===sel.pc : i.line===sel.line && (sel.quad==null || i.quad===sel.quad));
  });
}
function drawFrames(s) {
  const host=$('frames'); host.replaceChildren();
  if (!s.frames.length) return void item(host,'p','程序已返回。');
  const svg=document.createElementNS('http://www.w3.org/2000/svg','svg');
  const pitch=40;
  svg.setAttribute('viewBox','0 0 440 '+(s.frames.length*pitch));
  svg.setAttribute('role','img');svg.setAttribute('aria-label','实线连接静态外层，虚线连接调用者');
  function shape(tag,attrs,text) {
    const e=document.createElementNS(svg.namespaceURI,tag);
    for (const [k,v] of Object.entries(attrs)) e.setAttribute(k,v);
    if (text!=null) e.textContent=text;
    svg.append(e);
  }
  s.frames.forEach((f,k)=>{
    const y=k*pitch+16;
    for (const [type,x,c] of [['sl',26,'#21775d'],['dl',80,'#946823']]) {
      const j=s.frames.findIndex(frame=>frame.base===f[type]);
      if (j<0 || f.level===0) continue;
      const to=j*pitch+16, bend=x-10-Math.min(15,j-k)*2;
      shape('path',{d:'M '+x+' '+y+' Q '+bend+' '+y+' '+bend+' '+(y+5)+' L '+bend+' '+(to-5)+' Q '+bend+' '+to+' '+x+' '+to,fill:'none',stroke:c,'stroke-width':1.7,'stroke-dasharray':type==='dl'?'4 2':'none'});
      shape('path',{d:'M '+(x-4)+' '+(to-3)+' l 4 3 -4 3',fill:'none',stroke:c});
    }
    shape('text',{x:95,y:y+4,fill:'#244c3d','font-size':13},f.name+'   B='+f.base+'   SL='+f.sl+'   DL='+f.dl+'   RA='+f.ra);
    shape('text',{x:95,y:y+20,fill:'#4b6056','font-size':11},f.vars.map(v=>v.name+'['+v.address+']='+v.value).join('   '));
  });
  host.append(svg);
}
function profile() {
  const heat=new Map(), tree={count:0,children:new Map()};
  let peak=0;
  for (let i=0;i<=index;i++) {
    const s=data.states[i];peak=Math.max(peak,s.t+1);
    if (i===index || data.states[i+1].step===s.step) continue;
    const ln=data.code[s.pc]?.line;
    if (ln>0) heat.set(ln,(heat.get(ln)||0)+1);
    let node=tree;node.count++;
    for (let k=s.frames.length-1;k>=0;k--) {
      const name=s.frames[k].name;
      if (!node.children.has(name)) node.children.set(name,{name,count:0,children:new Map()});
      node=node.children.get(name); node.count++;
    }
  }
  const max=Math.max(1,...heat.values());
  sourceRows.forEach((li,ln)=>{
    const n=heat.get(ln)||0;
    li.title='第 '+ln+' 行 · '+n+' 条指令';
    li.querySelector('.n').style.background=n?'rgba(63,156,116,'+(.1+.55*n/max)+')':'';
  });
  const flame=$('flame');flame.replaceChildren();
  let level=[...tree.children.values()].map(n=>({n,start:0}));
  while (level.length) {
    const band=item(flame,'div','','band');const next=[];
    for (const {n,start} of level) {
      const cell=item(band,'span',n.name+' '+n.count);
      cell.title=n.name+' · '+n.count+' 条';
      cell.style.left=(100*start/tree.count)+'%';
      cell.style.width=(100*n.count/tree.count)+'%';
      let x=start;
      for (const child of n.children.values()) { next.push({n:child,start:x}); x+=child.count; }
    }
    level=next;
  }
  const cv=$('chart'),ctx=cv.getContext('2d');
  ctx.clearRect(0,0,cv.width,cv.height);
  ctx.strokeStyle='#216a53';ctx.lineWidth=2;ctx.beginPath();
  for(let i=0;i<=index;i++) {
    const x=1+i/Math.max(1,index)*(cv.width-2),y=cv.height-3-(data.states[i].t+1)/Math.max(1,peak)*(cv.height-7);
    if(i===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);
  }
  ctx.stroke();
  $('stats').textContent='栈峰值 '+peak+' 个单元 · 已执行 '+data.states[index].step+' 条指令';
}
function draw() {
  const s=data.states[index];
  $('step').value=index;$('counter').textContent=index+' / '+(data.states.length-1);
  $('registers').textContent='P='+s.pc+'　B='+s.b+'　T='+s.t;
  $('back').disabled=index===0;$('next').disabled=index===data.states.length-1;
  $('output').textContent='输出　'+(s.output.length?s.output.join('　'):'—');
  $('message').textContent=s.error || (index===data.states.length-1 && !s.halted ? '本次记录到此为止，程序尚未停机。':'');
  highlight();drawFrames(s);profile();
}
function stop(){clearInterval(timer);timer=null;$('play').textContent='播放';}
function go(n){if(!data)return; index=Math.max(0,Math.min(n,data.states.length-1));selected=null;draw();}
$('step').oninput=e=>{stop();go(+e.target.value);};
$('back').onclick=()=>{stop();go(index-1);};
$('next').onclick=()=>{stop();go(index+1);};
$('play').onclick=()=>{
  if(timer)return stop();
  if(!data)return;
  if(index===data.states.length-1)go(0);
  $('play').textContent='暂停';
  timer=setInterval(()=>{go(index+1);if(index===data.states.length-1)stop();},240);
};
$('file').onchange=async e=>{
  const f=e.target.files[0];if(!f)return;
  try{load(JSON.parse(await f.text()));}catch(err){$('message').textContent=err.message;}
};
if(window.PL0_TRACE)load(window.PL0_TRACE);
