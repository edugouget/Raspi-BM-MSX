// MSXPi - pagina web do gerenciador de arquivos (servida em "/")
static const char kWebPage[] = R"HTML(<!DOCTYPE html>
<html lang="pt-BR"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>MSXPi - arquivos</title>
<style>
:root{--bg:#101828;--pn:#1b2638;--ln:#2c3a52;--tx:#e6e9ef;--mu:#93a0b6;--ac:#ffd000;--ok:#6fdc8c;--er:#ff7070}
*{box-sizing:border-box}body{margin:0;background:var(--bg);color:var(--tx);font:15px system-ui,sans-serif}
header{display:flex;flex-wrap:wrap;gap:.5rem;align-items:center;padding:.6rem 1rem;background:var(--pn);border-bottom:1px solid var(--ln)}
h1{font-size:1.1rem;margin:0 1rem 0 0;color:var(--ac)}
#crumbs a{color:var(--tx);text-decoration:none;padding:0 .15rem}#crumbs a:hover{text-decoration:underline}
main{padding:.5rem 1rem 6rem}
table{width:100%;border-collapse:collapse}td,th{padding:.35rem .5rem;border-bottom:1px solid var(--ln);text-align:left}
th{color:var(--mu);font-weight:500;font-size:.85rem}td.n a{color:var(--tx);text-decoration:none}td.n a:hover{text-decoration:underline}
td.s,td.t{color:var(--mu);white-space:nowrap;font-variant-numeric:tabular-nums}td.s{text-align:right}
td.a{white-space:nowrap;text-align:right}
button,.btn{background:#2c3a52;color:var(--tx);border:1px solid #3d4f6e;border-radius:6px;padding:.3rem .65rem;font:inherit;cursor:pointer;text-decoration:none;display:inline-block}
button:hover,.btn:hover{background:#3d4f6e}button.pri{background:#5a4a00;border-color:#8a7400}button.dan:hover{background:#6e2a2a}
.dir a{color:#7fd3ff!important;font-weight:600}
#drop{border:2px dashed var(--ln);border-radius:10px;padding:1rem;text-align:center;color:var(--mu);margin:.8rem 0}
#drop.on{border-color:var(--ac);color:var(--ac)}
#bar{position:fixed;left:0;right:0;bottom:0;background:var(--pn);border-top:1px solid var(--ln);padding:.5rem 1rem;font-size:.9rem;color:var(--mu)}
progress{width:100%;height:10px}
#ed{position:fixed;inset:0;background:var(--bg);display:none;flex-direction:column}
#ed .top{display:flex;gap:.5rem;align-items:center;padding:.5rem 1rem;background:var(--pn)}
#ed .top span{flex:1;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
#ed textarea{flex:1;width:100%;background:#0b1220;color:var(--tx);border:0;padding:.7rem 1rem;font:14px/1.45 ui-monospace,monospace;resize:none;outline:none;tab-size:4}
.msg{color:var(--ok)}.err{color:var(--er)}
</style></head><body>
<header><h1>MSXPi</h1><div id="crumbs"></div><span style="flex:1"></span>
<button onclick="mkdir()">Nova pasta</button><button onclick="newFile()">Novo arquivo</button>
<label class="btn pri">Enviar arquivos<input type="file" multiple hidden onchange="upload(this.files);this.value=''"></label></header>
<main><div id="drop">Arraste arquivos para c&aacute; para enviar para esta pasta</div>
<table><thead><tr><th>Nome</th><th style="text-align:right">Tamanho</th><th>Data</th><th></th></tr></thead><tbody id="list"></tbody></table></main>
<div id="bar"><span id="status">pronto</span><progress id="prog" value="0" max="1" hidden></progress></div>
<div id="ed"><div class="top"><span id="edname"></span><span id="edmsg" class="msg"></span>
<button class="pri" onclick="save()">Salvar (Ctrl+S)</button><button onclick="closeEd()">Fechar</button></div>
<textarea id="text" spellcheck="false"></textarea></div>
<script>
const TXT=/\.(xml|ini|txt|md|tcl|cfg|conf|json|bat|log|csv|html?|css|js|sh)$/i;
let cur=localStorage.getItem('dir')||'/msxpi',edPath=null,dirty=false;
const $=id=>document.getElementById(id);
const enc=p=>p.split('/').map(encodeURIComponent).join('/');
const join=(d,n)=>(d=='/'?'':d)+'/'+n;
const esc=s=>s.replace(/[&<>"']/g,c=>'&#'+c.charCodeAt(0)+';');
function fmt(n){return n<1e4?n+' B':n<1e7?Math.round(n/1024)+' KB':(n/1048576).toFixed(n<1e9?1:0)+' MB'}
function st(t,e){$('status').innerHTML='<span class="'+(e?'err':'msg')+'">'+esc(t)+'</span>'+info}
let info='';
async function api(u,o){const r=await fetch(u,o);if(!r.ok){const t=await r.text();throw new Error(t||r.statusText)}return r}
async function ls(p){
 try{const j=await (await api('/api/ls?p='+encodeURIComponent(p))).json();cur=j.path;localStorage.setItem('dir',cur);render(j)}
 catch(e){if(p!='/')return ls('/');st(e.message,1)}}
function render(j){
 let c='<a href="#" data-p="/">cart&atilde;o</a>',acc='';
 for(const s of cur.split('/').filter(x=>x)){acc+='/'+s;c+=' / <a href="#" data-p="'+esc(acc)+'">'+esc(s)+'</a>'}
 $('crumbs').innerHTML=c;
 let h='';
 if(cur!='/')h+='<tr class="dir"><td class="n"><a href="#" data-p="'+esc(cur.replace(/\/[^/]*$/,'')||'/')+'">.. (voltar)</a></td><td></td><td></td><td></td></tr>';
 j.entries.sort((a,b)=>(b.d-a.d)||a.n.localeCompare(b.n,undefined,{sensitivity:'base'}));
 for(const e of j.entries){const p=join(cur,e.n),q=esc(p);
  if(e.d)h+='<tr class="dir"><td class="n"><a href="#" data-p="'+q+'">'+esc(e.n)+'/</a></td><td class="s"></td><td class="t">'+e.t+'</td><td class="a"><button onclick="ren(\''+q+'\')">Renomear</button> <button class="dan" onclick="del(\''+q+'\',1)">Apagar</button></td></tr>';
  else h+='<tr><td class="n"><a href="/fs'+esc(enc(p))+'?dl=1">'+esc(e.n)+'</a></td><td class="s">'+fmt(e.s)+'</td><td class="t">'+e.t+'</td><td class="a">'+(TXT.test(e.n)?'<button onclick="edit(\''+q+'\')">Editar</button> ':'')+'<button onclick="ren(\''+q+'\')">Renomear</button> <button class="dan" onclick="del(\''+q+'\')">Apagar</button></td></tr>'}
 $('list').innerHTML=h||'<tr><td colspan=4 style="color:var(--mu)">(pasta vazia)</td></tr>';
 document.querySelectorAll('[data-p]').forEach(a=>a.onclick=ev=>{ev.preventDefault();ls(a.dataset.p)});
 refreshInfo()}
async function refreshInfo(){try{const j=await (await api('/api/info')).json();info=' &nbsp;&middot;&nbsp; livre no cart&atilde;o: '+fmt(j.free)+' de '+fmt(j.total)+' &nbsp;&middot;&nbsp; '+esc(j.net);$('status').innerHTML='pronto'+info}catch(e){}}
function put(path,body,onp){return new Promise((ok,bad)=>{const x=new XMLHttpRequest();x.open('PUT','/fs'+enc(path));
 x.upload.onprogress=e=>onp&&onp(e.loaded,e.total);x.onload=()=>x.status<300?ok():bad(new Error(x.responseText||x.statusText));
 x.onerror=()=>bad(new Error('falha de rede'));x.send(body)})}
async function upload(files){
 const pr=$('prog');pr.hidden=false;let i=0;
 for(const f of files){i++;
  if(!confirmOverwrite(f.name))continue;
  const t0=Date.now();
  try{await put(join(cur,f.name),f,(l,t)=>{pr.value=l;pr.max=t||1;const s=(Date.now()-t0)/1000;
    $('status').textContent='enviando '+f.name+' ('+i+'/'+files.length+'): '+fmt(l)+' de '+fmt(t)+(s>1?' - '+fmt(Math.round(l/s))+'/s':'')});
   st('enviado: '+f.name)}catch(e){st(f.name+': '+e.message,1);break}}
 pr.hidden=true;ls(cur)}
function confirmOverwrite(n){return !document.querySelector('td.n a[href$="/'+CSS.escape(encodeURIComponent(n))+'?dl=1"]')||confirm(n+' ja existe. Substituir?')}
async function del(p,d){if(!confirm('Apagar '+p+(d?' (a pasta precisa estar vazia)':'')+'?'))return;
 try{await api('/fs'+enc(p),{method:'DELETE'});st('apagado: '+p)}catch(e){st(e.message,1)}ls(cur)}
async function ren(p){const n=prompt('Novo nome:',p.split('/').pop());if(!n||n.includes('/'))return;
 try{await api('/api/mv?from='+encodeURIComponent(p)+'&to='+encodeURIComponent(join(cur,n)),{method:'POST'});st('renomeado')}catch(e){st(e.message,1)}ls(cur)}
async function mkdir(){const n=prompt('Nome da nova pasta:');if(!n||n.includes('/'))return;
 try{await api('/api/mkdir?p='+encodeURIComponent(join(cur,n)),{method:'POST'})}catch(e){st(e.message,1)}ls(cur)}
function newFile(){const n=prompt('Nome do novo arquivo (ex.: notas.txt):');if(!n||n.includes('/'))return;openEd(join(cur,n),'')}
async function edit(p){try{const t=await (await api('/fs'+enc(p))).text();openEd(p,t)}catch(e){st(e.message,1)}}
function openEd(p,t){edPath=p;$('edname').textContent=p;$('text').value=t;$('edmsg').textContent='';dirty=false;$('ed').style.display='flex';$('text').focus()}
function closeEd(){if(dirty&&!confirm('Descartar alterações?'))return;$('ed').style.display='none';edPath=null;ls(cur)}
async function save(){try{await put(edPath,new Blob([$('text').value]));dirty=false;$('edmsg').className='msg';$('edmsg').textContent='salvo '+new Date().toLocaleTimeString()}
 catch(e){$('edmsg').className='err';$('edmsg').textContent=e.message}}
$('text').oninput=()=>{dirty=true;$('edmsg').textContent='modificado'};
$('text').onkeydown=e=>{if(e.key=='Tab'){e.preventDefault();document.execCommand('insertText',false,'\t')}};
document.onkeydown=e=>{if(edPath&&(e.ctrlKey||e.metaKey)&&e.key=='s'){e.preventDefault();save()}};
window.onbeforeunload=e=>{if(dirty){e.preventDefault();return ''}};
const dr=$('drop');
['dragenter','dragover'].forEach(t=>document.addEventListener(t,e=>{e.preventDefault();dr.classList.add('on')}));
['dragleave','drop'].forEach(t=>document.addEventListener(t,e=>{e.preventDefault();dr.classList.remove('on')}));
document.addEventListener('drop',e=>{if(e.dataTransfer.files.length)upload(e.dataTransfer.files)});
ls(cur);
</script></body></html>
)HTML";
