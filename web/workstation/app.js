'use strict';
const $=s=>document.querySelector(s);
const h=(tag,text)=>{const x=document.createElement(tag);if(text!==undefined)x.textContent=text;return x};
const S={cfg:null,live:{},draft:[],page:'monitor'};
const presence={unknown:'未知',occupied:'在岗',vacant:'空位',away:'离岗'};
const phone={detected:'检测到手机',near_person:'手机靠近人员',suspected_use:'疑似使用手机'};
const camera={waiting:'等待',offline:'离线 / 无有效帧',unconfigured:'未配置摄像头',connecting:'连接摄像头中',online:'在线'};
const time=ms=>ms?new Date(ms).toLocaleString('zh-CN',{hour12:false}):'';
const seconds=ms=>Math.round(ms/1000)+' 秒';
async function api(url,body){
 const opt=body===undefined?{}:{method:'PUT',headers:{'Content-Type':'application/json','X-Requested-With':'Workstation'},body:JSON.stringify(body)};
 const r=await fetch('/api/'+url,opt);
 const p=await r.json();
 if(!r.ok)throw Error(p.error||('HTTP '+r.status));return p;
}
function notice(text='',error=false){$('#notice').textContent=text;$('#notice').classList.toggle('error',error)}
function svg(type,attr,text){
 const e=document.createElementNS('http://www.w3.org/2000/svg',type);
 for(const [k,v] of Object.entries(attr))e.setAttribute(k,v);
 if(text!==undefined)e.textContent=text;return e;
}
const normalized=points=>points.map(p=>p.map(n=>n*1000).join(',')).join(' ');
function draw(){
 if(!S.cfg)return;
 const target=$('#overlay');target.replaceChildren();
 const states=new Map((S.live.seats||[]).map(s=>[s.id,s]));
 for(const seat of S.cfg.seats){
  const p=seat.polygon[0];
  const status=states.get(seat.id)?.presence||'unknown';
  target.append(svg('polygon',{points:normalized(seat.polygon),class:'zone '+(Object.hasOwn(presence,status)?status:'unknown')}));
  target.append(svg('text',{x:p[0]*1000+8,y:p[1]*1000+30,class:'seat-tag'},seat.id));
 }
 if(S.page==='monitor')for(const row of S.live.people||[]){
  const [x,y,w,hh]=row.box.map(n=>n*1000);
  target.append(svg('rect',{x,y,width:w,height:hh,class:'pose-box'}));
  target.append(svg('text',{x,y:y+24,class:'seat-tag'},'#'+row.track));
 }
 if(S.draft.length)target.append(svg('polyline',{points:normalized(S.draft),class:'draft'}));
 for(const [x,y] of S.draft)target.append(svg('circle',{cx:x*1000,cy:y*1000,r:5,fill:'#ffe789'}));
}
function renderSeats(redrawEditor=true){
 const edit=$('#seat-editor'),list=$('#seat-status');if(redrawEditor)edit.replaceChildren();list.replaceChildren();
 for(const seat of S.cfg.seats){
  const row=h('div'),remove=h('button','移除');remove.type='button';row.className='seat-editor-row';
  remove.addEventListener('click',()=>{S.cfg.seats=S.cfg.seats.filter(s=>s.id!==seat.id);renderSeats();draw()});
  if(redrawEditor){row.append(h('span',seat.id+' · '+seat.polygon.length+' 个顶点'),remove);edit.append(row)}
  const state=(S.live.seats||[]).find(s=>s.id===seat.id);
  const card=h('div');card.className='seat';card.append(h('strong',seat.id),h('p',presence[state?.presence]||'未知'));
  if(state?.away_ms)card.append(h('small','已离岗 '+seconds(state.away_ms)));
  if(phone[state?.phone])card.append(h('p',phone[state.phone]));
  list.append(card);
 }
 if(!S.cfg.seats.length)list.append(h('p','请先在工位设置中绘制区域。'));
}
const drawing=$('#picture');
const initialPicture=drawing.parentNode;
function page(name){
 S.page=name;notice();
 for(const b of document.querySelectorAll('[data-page]')){
  const on=b.dataset.page===name;
  b.setAttribute('aria-pressed',String(on));$('#'+b.dataset.page).hidden=!on;
 }
 if(name==='settings')$('#settings-picture').append(initialPicture);
 else if(initialPicture.parentNode!==$('#monitor'))$('#monitor').prepend(initialPicture);
 drawing.classList.toggle('drawing',name==='settings');$('#editor').hidden=name!=='settings';
 draw();if(name==='history')reloadEvents();
}
for(const b of document.querySelectorAll('[data-page]'))b.onclick=()=>page(b.dataset.page);
drawing.addEventListener('click',e=>{
 if(S.page!=='settings'||!S.cfg||S.draft.length>=24)return;
 const b=drawing.getBoundingClientRect();
 S.draft.push([(e.clientX-b.left)/b.width,(e.clientY-b.top)/b.height]);draw();
});
$('#undo').onclick=()=>{S.draft.pop();draw()};
$('#clear-draw').onclick=()=>{S.draft=[];draw()};
$('#add-seat').onclick=()=>{
 if(!S.cfg)return;
 const id=$('#seat-id').value.trim();
 if(!/^[\w-]{1,48}$/.test(id)||S.cfg.seats.some(s=>s.id===id))return notice('工位编号不合法或已存在。',true);
 if(S.draft.length<3)return notice('至少点击三个顶点。',true);
 S.cfg.seats.push({id,polygon:S.draft.map(p=>p.map(x=>Math.max(0,Math.min(1,x))))});
 S.draft=[];$('#seat-id').value='';renderSeats();draw();notice('工位已添加，点击「保存配置」生效。');
};
function showConfig(cfg){
 S.cfg=cfg;$('#leave').value=cfg.leave_ms/1000;$('#return').value=cfg.return_ms/1000;
 $('#phone').value=cfg.phone_ms/1000;$('#torso').checked=cfg.torso_anchor;
 $('#rtsp').value='';$('#disable-camera').checked=false;
 $('#rtsp').disabled=$('#disable-camera').disabled=cfg.demo;
 $('#camera-info').textContent=cfg.camera_id+' · '+(cfg.demo?'合成演示，不接入摄像头':cfg.configured?'已配置 RTSP':'尚未配置 RTSP');
 renderSeats();draw();
}
$('#save').onclick=async()=>{
 if(!S.cfg)return;
 const b=$('#save');b.disabled=true;
 try{
  if(S.draft.length)return notice('请先添加或清空正在绘制的工位。',true);
  const data={seats:S.cfg.seats,leave_ms:Math.round($('#leave').valueAsNumber*1000),return_ms:Math.round($('#return').valueAsNumber*1000),
    phone_ms:Math.round($('#phone').valueAsNumber*1000),torso_anchor:$('#torso').checked};
  if($('#disable-camera').checked)data.rtsp_url='';
  else if($('#rtsp').value.trim())data.rtsp_url=$('#rtsp').value.trim();
  showConfig(await api('config',data));notice('工位配置已保存。');
 }catch(e){notice(e.message,true)}finally{b.disabled=false}
};
$('#preview').addEventListener('load',()=>{
 const image=$('#preview');
 if(image.naturalWidth&&image.naturalHeight)drawing.style.aspectRatio=image.naturalWidth+' / '+image.naturalHeight;
});
async function reloadEvents(){
 try{
  const data=await api('events'),box=$('#events');box.replaceChildren();
  if(!data.length)box.append(h('p','暂无事件。'));
  for(const x of data){
   const row=h('div');row.className='event';
   row.append(h('strong',x.seat+' · '+(x.type==='away'?'离岗':'疑似使用手机')),h('span',time(x.start)+' → '+(time(x.end)||'进行中')),
     h('span',x.status==='interrupted'?'观测中断 · '+seconds(x.duration):x.status==='active'?'进行中':seconds(x.duration)));
   box.append(row);
  }
 }catch(e){notice(e.message,true)}
}
$('#refresh').onclick=reloadEvents;
async function refresh(){
 try{
  S.live=await api('state');
  $('#camera-state').textContent=camera[S.live.camera_state]||'未知';
  const img=$('#preview'),visible=S.live.preview&&S.live.camera_state==='online';
  img.hidden=!visible;$('#placeholder').hidden=visible;
  $('#placeholder').textContent=S.cfg?.demo?'合成演示：在岗 → 离岗 → 返回 → 断流':camera[S.live.camera_state]||'等待预览';
  if(visible&&S.page!=='history')img.src='/api/preview.jpg?t='+Date.now();
  if(S.cfg){renderSeats(false);draw()}
 }catch(e){$('#camera-state').textContent='服务不可达'}
 finally{setTimeout(refresh,1000)}
}
api('config').then(showConfig).catch(e=>notice(e.message,true));refresh();
