const $=id=>document.getElementById(id);
const message=value=>$("message").textContent=value;
let busy=false;

async function request(path,data){
  const options=data===undefined?{}:{
    method:"POST",
    headers:{"Content-Type":"application/json","X-Requested-With":"FaceAlert"},
    body:JSON.stringify(data),
  };
  const response=await fetch("/api/"+path,options);
  const result=await response.json();
  if(!response.ok){
    throw Error(result.error||"请求失败");
  }
  return result;
}
function cell(value){
  const td=document.createElement("td");
  td.textContent=value;
  return td;
}
function actionButton(label,handler){
  const b=document.createElement("button");
  b.textContent=label;
  b.className="secondary";
  b.onclick=handler;
  return b;
}
async function refresh(){
  const s=await request("state");
  $("status").textContent=s.running?"推理进程运行中":s.enabled?"等待启动 / 正在重连":"服务已停止";
  $("cameraStatus").textContent=s.rtsp_configured?"RTSP 已配置":"尚未配置 RTSP 地址";
  $("webhookHint").textContent=(s.webhook_configured?"飞书机器人已配置":"飞书机器人未配置（可先本地运行）")+(s.secret_configured?" · 已配置签名":"");
  if(!$("cameraForm").elements.name.value){
    $("cameraForm").elements.name.value=s.camera_name;
  }
  const rows=s.people.map(p=>{
    const tr=document.createElement("tr");
    tr.append(cell(p.id),cell(p.name),cell(p.photos));
    const td=document.createElement("td");
    td.append(actionButton("删除",()=>{
      if(confirm("删除 "+p.name+" 的全部特征模板？")){
        runAction(()=>request("remove",{id:p.id}));
      }
    }));
    tr.append(td);
    return tr;
  });
  $("people").replaceChildren(...rows);
}
async function runAction(fn){
  if(busy){
    return;
  }
  busy=true;
  document.querySelectorAll("button").forEach(b=>b.disabled=true);
  message("处理中…");
  try{
    await fn();
    await refresh();
    message("操作成功");
  }
  catch(e){
    message(e.message);
  }
  finally{
    busy=false;
    document.querySelectorAll("button").forEach(b=>b.disabled=false);
  }
}
$("enrollForm").onsubmit=e=>{
  e.preventDefault();
  const f=e.target;
  runAction(async()=>{
    const file=f.elements.photo.files[0];
    if(!file||file.size>8*1024*1024){
      throw Error("请选择不超过 8MB 的照片");
    }
    const photo=await new Promise((resolve,reject)=>{
      const r=new FileReader();
      r.onload=()=>resolve(r.result.split(",")[1]);
      r.onerror=reject;
      r.readAsDataURL(file);
    });
    await request("enroll",{
      id:f.elements.id.value.trim(),
      name:f.elements.name.value.trim(),
      photo,
      consent:f.elements.consent.checked,
    });
    f.reset();
  });
};
$("cameraForm").onsubmit=e=>{
  e.preventDefault();
  const f=e.target;
  runAction(async()=>{
    await request("camera",{
      name:f.elements.name.value.trim(),
      rtsp:f.elements.rtsp.value.trim(),
    });
    f.elements.rtsp.value="";
  });
};
$("feishuForm").onsubmit=e=>{
  e.preventDefault();
  const f=e.target;
  runAction(async()=>{
    await request("feishu",{
      webhook:f.elements.webhook.value.trim(),
      secret:f.elements.secret.value,
      clear_secret:f.elements.clear_secret.checked,
    });
    f.reset();
  });
};
$("start").onclick=()=>runAction(()=>request("start",{}));
$("stop").onclick=()=>runAction(()=>request("stop",{}));
$("testWebhook").onclick=()=>runAction(()=>request("test",{}));
refresh().catch(e=>message(e.message));
setInterval(()=>{
  if(!busy){
    refresh().catch(()=>{});
  }
},5000);
