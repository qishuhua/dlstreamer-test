const $=id=>document.getElementById(id);
const message=s=>$("message").textContent=s;
let busy=false;
async function request(path,data){
 const options=data===undefined?{}:{method:"POST",headers:{"Content-Type":"application/json","X-Requested-With":"FaceAlert"},body:JSON.stringify(data)};
 const r=await fetch("/api/"+path,options);const j=await r.json();
 if(!r.ok)throw Error(j.error||"操作失败");return j;
}
async function refresh(){
 const s=await request("state");
 $("status").textContent=s.running?"识别进程运行中":s.enabled?"等待启动或重连":"已停止";
 $("cameraHint").textContent=s.rtsp_configured?"已配置 RTSP，留空保持原值":"尚未配置 RTSP";
 $("feishuHint").textContent=(s.webhook_configured?"Webhook 已配置":"Webhook 未配置")+"；"+(s.secret_configured?"已配置签名":"无签名");
 if(!document.forms.camera.name.value)document.forms.camera.name.value=s.camera_name;
 const rows=s.people.map(p=>{
  const tr=document.createElement("tr");
  for(const v of [p.id,p.name,p.photos]){const td=document.createElement("td");td.textContent=v;tr.append(td);}
  const td=document.createElement("td"),b=document.createElement("button");b.textContent="删除";b.onclick=()=>{if(confirm("删除该人员及所有特征？")) action(()=>request("remove",{id:p.id}));};td.append(b);tr.append(td);return tr;
 });
 $("people").replaceChildren(...rows);
}
async function action(fn){
 if(busy)return;busy=true;document.querySelectorAll("button").forEach(b=>b.disabled=true);message("处理中…");
 try{await fn();await refresh();message("操作成功");}catch(e){message(e.message);}finally{busy=false;document.querySelectorAll("button").forEach(b=>b.disabled=false);}
}
$("enroll").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{
 const file=f.elements.photo.files[0];if(!file||file.size>8*1024*1024)throw Error("请选择不超过 8MB 的照片");
 const photo=await new Promise((resolve,reject)=>{const reader=new FileReader();reader.onload=()=>resolve(reader.result.split(",")[1]);reader.onerror=reject;reader.readAsDataURL(file);});
 await request("enroll",{id:f.elements.id.value,name:f.elements.name.value,photo,consent:f.elements.consent.checked});f.reset();
 });};
$("camera").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{await request("camera",{name:f.elements.name.value,rtsp:f.elements.rtsp.value});f.elements.rtsp.value="";});};
$("feishu").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{await request("feishu",{webhook:f.elements.webhook.value,secret:f.elements.secret.value,clear_secret:f.elements.clear_secret.checked});f.reset();});};
for(const id of ["start","stop","test"])$(id).onclick=()=>action(()=>request(id,{}));
refresh().catch(e=>message(e.message));setInterval(()=>{if(!busy)refresh().catch(()=>{});},5000);
