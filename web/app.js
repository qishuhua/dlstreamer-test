const $=id=>document.getElementById(id);
const message=value=>$("message").textContent=value;
let busy=false;
async function request(path,data){
 const options=data===undefined?{}:{method:"POST",headers:{"Content-Type":"application/json","X-Requested-With":"FaceAlert"},body:JSON.stringify(data)};
 const response=await fetch("/api/"+path,options),result=await response.json();
 if(!response.ok)throw Error(result.error||"请求失败");return result;
}
function cell(value){const td=document.createElement("td");td.textContent=value;return td;}
function button(label,handler){const b=document.createElement("button");b.textContent=label;b.className="secondary";b.onclick=handler;return b;}
async function refresh(){
 const s=await request("state");
 $("status").textContent=s.enabled?"服务已启用 · "+s.running_count+"/"+s.camera_limit+" 路运行中":"服务已停止";
 $("cameraCount").textContent=s.cameras.length+"/"+s.camera_limit+" 路已配置";
 $("webhookHint").textContent=(s.webhook_configured?"飞书机器人已配置":"尚未配置飞书机器人")+(s.secret_configured?" · 已启用签名":"");
 const cameraRows=s.cameras.map(c=>{
  const tr=document.createElement("tr");tr.append(cell(c.id),cell(c.name),cell(c.running?"运行中":c.enabled?"已启用/待启动":"已停用"));
  const td=document.createElement("td");
  td.append(button(c.enabled?"停用":"启用",()=>action(()=>request("camera/toggle",{id:c.id,enabled:!c.enabled}))));
  td.append(button("删除",()=>{if(confirm("删除摄像机 "+c.name+"？"))action(()=>request("camera/delete",{id:c.id}));}));
  tr.append(td);return tr;
 });
 $("cameras").replaceChildren(...cameraRows);
 const peopleRows=s.people.map(p=>{
  const tr=document.createElement("tr");tr.append(cell(p.id),cell(p.name),cell(p.photos));
  const td=document.createElement("td");td.append(button("删除",()=>{if(confirm("删除 "+p.name+" 的全部特征？"))action(()=>request("remove",{id:p.id}));}));
  tr.append(td);return tr;
 });
 $("people").replaceChildren(...peopleRows);
 $("cameraForm").elements.id.disabled=s.cameras.length>=s.camera_limit;
}
async function action(fn){
 if(busy)return;busy=true;document.querySelectorAll("button").forEach(b=>b.disabled=true);message("处理中…");
 try{await fn();await refresh();message("操作成功");}
 catch(e){message(e.message);}
 finally{busy=false;document.querySelectorAll("button").forEach(b=>b.disabled=false);}
}
$("enrollForm").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{
 const file=f.elements.photo.files[0];if(!file||file.size>8*1024*1024)throw Error("请选择不超过 8MB 的照片");
 const photo=await new Promise((resolve,reject)=>{const r=new FileReader();r.onload=()=>resolve(r.result.split(",")[1]);r.onerror=reject;r.readAsDataURL(file);});
 await request("enroll",{id:f.elements.id.value.trim(),name:f.elements.name.value.trim(),photo,consent:f.elements.consent.checked});f.reset();
});};
$("cameraForm").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{
 await request("camera",{id:f.elements.id.value.trim(),name:f.elements.name.value.trim(),rtsp:f.elements.rtsp.value.trim()});f.reset();
});};
$("feishuForm").onsubmit=e=>{e.preventDefault();const f=e.target;action(async()=>{
 await request("feishu",{webhook:f.elements.webhook.value.trim(),secret:f.elements.secret.value,clear_secret:f.elements.clear_secret.checked});f.reset();
});};
$("start").onclick=()=>action(()=>request("start",{}));
$("stop").onclick=()=>action(()=>request("stop",{}));
$("testWebhook").onclick=()=>action(()=>request("test",{}));
refresh().catch(e=>message(e.message));setInterval(()=>{if(!busy)refresh().catch(()=>{});},5000);
