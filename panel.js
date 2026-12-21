'use strict';
const $=id=>document.getElementById(id);
const show=(id,on)=>{$(id).hidden=!on;};
const put=(id,t)=>{
  const node=$(id);
  if(node.textContent!==String(t)) node.textContent=t;
};
const fmt=n=>n.toLocaleString();
const clock=t=>[Math.floor(t/60),t%60].map(n=>String(n).padStart(2,'0')).join(':');
let key=location.hash.slice(1);
if (key) history.replaceState(null,'','/');
try {
  if (key) sessionStorage.setItem('buttonSession',key);
  else key=sessionStorage.getItem('buttonSession');
} catch (_) {}
let state=null,mode='room',busy=false,inflight=false,closed=false,reviewing=false;
let dirty=false,card=null,onlyNew=true,notice,serial=0;
function toast(text){
  put('toast',text);
  show('toast',true);
  clearTimeout(notice);
  notice=setTimeout(()=>show('toast',false),5000);
}
function end(title,description){
  closed=true;
  $('dialog').close();
  try {sessionStorage.removeItem('buttonSession');} catch (_) {}
  key='';
  show('workspace',false);
  show('tabs',false);
  show('welcome',true);
  show('share',false);
  show('quit',false);
  put('welcomeTitle',title);
  put('welcomeText',description);
  put('host','Local calibration');
}
async function request(op,extra={}){
  const controller=new AbortController();
  const timer=setTimeout(()=>controller.abort(),op==='state'?4200:33000);
  try{
    const r=await fetch('/api',{method:'POST',headers:{'Content-Type':'application/json','Authorization':'Bearer '+key},
      body:JSON.stringify({op,revision:state?.revision,...extra}),cache:'no-store',signal:controller.signal});
    if (r.status===403) {
      end('Use a fresh link','Open the link from the device or scan the QR code again. Each session has a new key.');
      throw new Error('Session expired.');
    }
    if (!r.ok) throw new Error('Cannot reach the device. Check the Wi-Fi and reconnect.');
    const info=await r.json();
    if(info.error) throw new Error(info.error);
    return info;
  }finally{clearTimeout(timer);}
}
function plot(el,points,clip=false){
  if(el.hidden || !el.clientWidth) return;
  const w=el.clientWidth,h=el.clientHeight;
  const scale=Math.min(devicePixelRatio||1,3);
  const width=Math.round(w*scale),height=Math.round(h*scale);
  if(el.width!==width||el.height!==height){el.width=width;el.height=height;}
  const c=el.getContext('2d');
  c.setTransform(scale,0,0,scale,0,0);
  c.clearRect(0,0,w,h);
  const valid=points.filter(Number.isFinite);
  const lo=valid.length?Math.min(...valid):-60,hi=valid.length?Math.max(...valid):-40;
  const half=Math.max(clip?3:6,Math.ceil((hi-lo)/2)+1);
  let center=Math.round((lo+hi)/2);
  // Avoid shifting the axis for every one-decibel change in the live trace.
  if(!clip && valid.length){
    if(plot.range && plot.range.half===half &&
        lo>plot.range.center-half && hi<plot.range.center+half) center=plot.range.center;
    plot.range={center,half};
  }
  const min=center-half,max=center+half;
  const px=i=>32+(w-42)*i/Math.max(1,points.length-1);
  const py=v=>10+(h-20)*(max-v)/(max-min);
  c.font='500 11px "IBM Plex Mono", monospace';c.fillStyle='#625f59';
  c.textBaseline='middle';
  c.lineWidth=1;
  for(let i=0;i<=(clip?4:8);i++){
    const x=32+(w-42)*i/(clip?4:8);
    c.strokeStyle=clip&&i===2?'#19191590':'#19191513';
    c.setLineDash(clip&&i===2?[3,4]:[]);
    c.beginPath();c.moveTo(x,10);c.lineTo(x,h-10);c.stroke();
  }
  c.setLineDash([]);
  for(let i=0;i<=4;i++){
    const y=10+(h-20)*i/4;
    c.strokeStyle='#1919151c';
    c.beginPath();c.moveTo(32,y);c.lineTo(w-10,y);c.stroke();
    if(i%2===0 && valid.length) c.fillText(max-i*half/2,1,y);
  }
  const shade=c.createLinearGradient(0,0,0,h);
  shade.addColorStop(0,'#e4174948');shade.addColorStop(1,'#e4174900');
  c.lineWidth=2.3;c.lineJoin='round';c.lineCap='round';
  let i=0;
  while(i<points.length){
    if (!Number.isFinite(points[i])){i++;continue;}
    const start=i;
    c.beginPath();c.moveTo(px(i),py(points[i]));
    while(++i<points.length && Number.isFinite(points[i])) {
      c.lineTo(px(i),py(points[i]));
    }
    c.strokeStyle='#e41749';c.stroke();
    c.lineTo(px(i-1),h-10);c.lineTo(px(start),h-10);c.closePath();
    c.fillStyle=shade;c.fill();
  }
  if(valid.length && Number.isFinite(points.at(-1))){
    const x=px(points.length-1),y=py(points.at(-1));
    for(const radius of [8,4]){
      c.fillStyle=radius===4?'#e41749':'#e4174930';
      c.beginPath();c.arc(x,y,radius,0,Math.PI*2);c.fill();
    }
  }
}
function slider(){
  const v=Number($('gain').value);
  dirty=state.gain!==v;
  const count=state.room.dips;
  const required=v<=1?2:v<=1.5?4:8;
  const ok=!state.ai||count>=required;
  put('gainValue',v.toFixed(1));
  put('hint',!ok?'Record more room movement. This setting needs '+required+' useful dips.':
    dirty?'Currently '+state.gain+'×. '+(state.ai?'Needs '+required+' room dips. ':'')+'Allow 11 seconds to recalibrate.':
    state.ai?'Trained on '+fmt(count)+' room dips. Higher settings notice smaller changes.':
             'Classic uses strong dips. Record '+required+' useful room dips to unlock AI at this setting.');
  put('saveGain',dirty?'Apply sensitivity':'Current setting');
  $('gain').disabled=!!state.rec;
  $('saveGain').disabled=!dirty||!ok||!!state.rec||!state.live||![1,2].includes(state.phase);
}
function choose(next){
  mode=next;
  for(const id of ['room','practice']) $(id).setAttribute('aria-pressed',String(mode===id));
  if(!state.rec){
    put('recordButton',mode==='room'&&state.draft?'Continue recording':'Start recording');
    put('detail',state.standalone?'Calibration is silent. Only Wi-Fi strength is measured.':
      mode==='practice'?'Station changes are on. Wait for “Station changes paused” before covering.':
      'Music keeps playing. Station changes pause while recording.');
  }
}
function render(s){
  const previous=state;
  state=s;
  show('welcome',false);
  show('workspace',true);
  show('tabs',true);
  show('share',true);
  show('quit',true);
  put('host',s.device+'.local');
  document.title=s.device+' · Wi-Fi Button';
  const ready=s.live && [1,2].includes(s.phase);
  $('status').classList.toggle('wait',!ready || s.phase===2 || !!s.rec);
  const phase=['Learning…','Ready','Checking dip','Release / cooldown'][s.phase];
  put('statusText',!s.live?'Signal unavailable':s.rec?'Recording':phase);
  put('db',s.live?String(s.graph.at(-1)).replace('-','−'):'—');
  put('spread',s.spread??'—');
  $('graph').setAttribute('aria-label',s.live?'Wi-Fi strength over the last 20 seconds, now '+s.graph.at(-1)+' dBm':'Wi-Fi signal unavailable');
  plot($('graph'),s.graph);
  put('model',s.ai?(s.review?'AI + labels':'Local AI'):'Classic');
  put('clients',s.peers+' connected '+(s.peers===1?'device':'devices'));
  put('localInfo',s.device+'.local  ·  '+fmt(s.room.samples)+' samples  ·  Wi-Fi strength only  ·  No microphone');
  show('restore',s.canUndo&&!s.rec);
  $('restore').disabled=!ready;
  if(!previous||s.message!==previous.message){
    show('message',!!s.message);
    put('message',s.message);
    clearTimeout(render.dismiss);
    if(s.message)render.dismiss=setTimeout(()=>show('message',false),11000);
  }
  if(!dirty || !previous || previous.gain!==s.gain) $('gain').value=s.gain;
  slider();
  $('practice').disabled=!s.ai;
  if(!s.ai) mode='room';
  show('durationRow',!s.rec);
  show('choices',!s.rec);
  show('recording',!!s.rec);
  $('record').disabled=!s.rec&&!ready;
  $('record').classList.toggle('stop',!!s.rec);
  if(s.rec){
    const r=s.rec;
    put('recordTitle',r.mode==='room'?'Recording room noise':'Practicing covers');
    put('timer',clock(r.sec)+(r.limit?' / '+clock(r.limit):''));
    put('samples',fmt(r.samples));
    put('hits',r.events);
    put('gaps',r.gaps);
    const prompt=!s.live?'Waiting for Wi-Fi readings.':r.mode==='room'?
      'Move around as usual and leave the button uncovered.':
      ['Leave the button clear while it learns.','Ready. Cover for two seconds, then lift.',
       'Checking the dip. Lift after two seconds.','Lift your hand and wait for Ready.'][s.phase];
    put('recordTip',(s.standalone?'':'Station changes paused. ')+prompt);
    put('detail','Keep this page open. Recording stops after 30 seconds without a connection.');
    put('recordButton','Stop recording');
  }else{
    put('recordTitle','Record a session');
    choose(mode);
  }
  show('draft',!!s.draft&&!s.rec);
  if(s.draft){
    const n=s.draft.dips-s.room.dips;
    const need=s.gain<=1?2:s.gain<=1.5?4:8;
    const enough=n>0&&s.draft.dips>=need;
    put('result',fmt(Math.max(0,s.draft.samples-s.room.samples))+' new readings · '+Math.max(0,n)+' new room dips. '+
        (enough?'Apply to use all '+s.draft.dips+' dips. Your current model stays active until then.':
        (s.room.dips>=need?'No new usable dips yet. Keep recording during normal movement.':
        'Keep recording during normal movement. You need '+need+' total dips at '+s.gain+'×.')));
    $('useRoom').disabled=!enough||!ready;
  }
  show('todo',s.todo>0);
  show('showAll',s.total>0);
  put('todo',s.todo);
  put('trainCount',s.training);
  put('checkCount',s.checks);
  put('unknown',s.todo);
  put('personal',s.review?'On':'Off');
  $('fit').disabled=!s.ai||!!s.rec||s.training<4;
  show('unlabel',s.review);
  show('undoLabel',s.undoLabels);
  $('reviewTab').disabled=!!s.rec;
  if(s.rec && reviewing) changeTab(false);
  if(reviewing && previous && s.revision!==previous.revision && !busy) run(()=>loadCard(0,card?.key));
}
function modal(title,text,action,accept){
  put('modalHeading',title);
  put('explain',text);
  show('pairing',false);
  show('comparison',false);
  show('decide',!!action);
  if(action){
    put('confirm',action);
    $('confirm').onclick=()=>{$('dialog').close();accept();};
  }
  $('dialog').showModal();
}
async function run(fn){
  if(busy||closed)return;
  busy=true;
  $('workspace').setAttribute('aria-busy','true');
  serial++;
  try{await fn();}catch(e){if(!closed)toast(e.message);}
  finally{busy=false;$('workspace').removeAttribute('aria-busy');}
}
async function poll(){
  if(inflight||busy||closed||!key)return;
  inflight=true;
  const generation=serial;
  try{
    const response=await request('state');
    if(generation===serial&&!closed)render(response);
  }catch(e){
    if(!closed&&generation===serial){
      put('welcomeTitle','Connection lost');
      put('welcomeText','Keep the device and this screen on the same Wi-Fi. Reconnecting…');
      put('statusText','Reconnecting…');
      $('status').classList.add('wait');
      show('workspace',false);show('tabs',false);show('share',false);show('quit',false);
      show('welcome',true);$('dialog').close();
    }
  }finally{inflight=false;}
}
function act(op,extra={}){
  return run(async()=>{render(await request(op,extra));});
}
async function loadCard(index,anchor){
  const item=await request('card',{onlyNew,index,anchor});
  if(!reviewing) return;
  card=item;
  show('one',!!card.count);
  show('noRows',!card.count);
  put('showAll',onlyNew?'All today':'New only');
  if(!card.count)return;
  const r=card.card;
  put('position',(card.index+1)+' / '+card.count+'  ·  '+r.name);
  $('back').disabled=card.index===0;
  $('next').disabled=card.index>=card.count-1;
  show('noChart',!r.chart);show('clip',!!r.chart);show('clipAxis',!!r.chart);
  if(r.chart)plot($('clip'),r.chart,true);
  put('action',(r.drop!=null?r.drop+' dB drop · ':'')+(r.action||'Earlier example')+
      '. '+(state.review?'Personal filter would '+(card.accepts?'allow':'block')+' this.':''));
  for(const btn of document.querySelectorAll('[data-answer]')){
    btn.setAttribute('aria-pressed',String(JSON.parse(btn.dataset.answer)===r.label && (r.label!==null || r.seen===true)));
  }
  $('reserve').checked=r.reserve;
}
function changeTab(value){
  reviewing=value;
  $('liveTab').setAttribute('aria-pressed',String(!value));
  $('reviewTab').setAttribute('aria-pressed',String(value));
  show('live',!value);show('reviews',value);
  show('liveHeading',!value);show('reviewHeading',value);
  if(value){
    onlyNew=state.todo>0;
    run(()=>loadCard(0));
  }else plot($('graph'),state.graph);
}
$('liveTab').onclick=$('try').onclick=()=>changeTab(false);
$('spreadHelp').onclick=()=>modal('Signal stability',
  'A smaller spread means steadier Wi-Fi. This is the difference between the 10th and 90th percentiles of the last 20 seconds of readings. It ignores gaps and appears after 40 valid readings. It does not change sensitivity.');
$('reviewTab').onclick=()=>changeTab(true);
$('showAll').onclick=()=>run(async()=>{onlyNew=!onlyNew;await loadCard(0);});
$('back').onclick=()=>run(()=>loadCard(-1,card.key));
$('next').onclick=()=>run(()=>loadCard(1,card.key));
for(const btn of document.querySelectorAll('[data-answer]')){
  btn.onclick=()=>run(async()=>{
    const index=card.index;
    const updated=await request('label',{key:card.key,revision:card.revision,label:JSON.parse(btn.dataset.answer),reserve:$('reserve').checked});
    render(updated);
    if(onlyNew) await loadCard(index);
    else await loadCard(1,card.key);
    toast('Saved on '+state.device+'.');
  });
}
$('fit').onclick=()=>run(async()=>{
  const p=await request('fit');
  const msg=p.conflict?'The new filter missed a checking example. Keep the current filter and review the labels.':
      p.same?'These labels produce the filter already in use.':
      'Only the personal filter changes. These counts describe the saved cards. A small sample may miss light covers.';
  modal('Compare filters',msg,!p.conflict&&!p.same?'Apply filter':'',()=>act('apply-labels',{revision:p.revision}));
  $('comparison').replaceChildren();
  p.results.forEach((v,i)=>{
    const h=document.createElement('strong'),a=document.createElement('p');
    h.textContent=i?'Checking examples · excluded from training':'Training examples';
    a.textContent=(i?state.checks:state.training)?'Now · '+v[0]+'\nNew · '+v[1]:'No examples set aside yet.';
    $('comparison').append(h,a);
  });
  show('comparison',true);
});
function confirmAction(id,title,info,verb,op){
  $(id).onclick=()=>{
    const revision=state.revision;
    modal(title,info,verb,()=>act(op,{revision}));
  };
}
confirmAction('unlabel','Use only room AI?','The device will keep your answers and stop using the extra label check.','Use room AI','original');
confirmAction('undoLabel','Restore the previous filter?','The stored answers will stay available.','Restore','undo-labels');
confirmAction('restore','Undo the last calibration?','Restore the previous room profile and sensitivity. Allow 11 seconds to recalibrate.','Restore','restore');
confirmAction('useRoom','Use this room model?','Apply only if this recording contained no deliberate covers. The old settings are saved for undo.','Apply model','apply-room');
confirmAction('discard','Discard this draft?','The new recording statistics will be deleted from the device. Your active profile and labels stay in place.','Discard','discard');
$('room').onclick=()=>choose('room');
$('practice').onclick=()=>choose('practice');
$('record').onclick=()=>state.rec?act('stop'):run(async()=>{
  $('record').disabled=true;
  put('recordButton','Starting…');
  put('detail','Keep the button clear until recording starts.');
  try{
    render(await request('start',{mode,duration:Number($('duration').value)}));
  }finally{
    if(!closed&&!state.rec) render(state);
  }
});
$('gain').oninput=slider;
$('saveGain').onclick=()=>act('gain',{gain:Number($('gain').value)});
$('dismiss').onclick=$('cancel').onclick=()=>$('dialog').close();
$('quit').onclick=()=>modal('End this session?','This closes the local server for everyone. Any active recording will stop and the button returns to normal.','End session',
  ()=>run(async()=>{await request('close');end('Session closed','The button is back to normal. Open a new calibration session to make more changes.');}));
async function copy(btn,host){
  const link='http://'+host+'/#'+key;
  try{
    if(navigator.clipboard && window.isSecureContext) await navigator.clipboard.writeText(link);
    else{
      const input=document.createElement('textarea');
      input.value=link;$('pairing').append(input);input.select();
      const ok=document.execCommand('copy');input.remove();
      if(!ok) throw new Error();
    }
    btn.textContent='Copied';
    setTimeout(()=>{btn.textContent='Copy link';},1500);
  }catch(_){window.prompt('Copy this temporary link',link);}
}
$('share').onclick=()=>run(async()=>{
  const pair=await request('invite');
  modal('Connect another screen',pair.code?'Scan this code with a phone on the same Wi-Fi. A second connection confirms the device is reachable.':'Open a temporary control link on the same Wi-Fi.');
  show('pairing',true);show('qr',!!pair.code);
  if(pair.code)$('qr').src='data:image/png;base64,'+pair.code;
  put('friendly',pair.name);put('numeric',pair.ip);
  $('copyIp').onclick=()=>copy($('copyIp'),pair.ip);
  $('copyName').onclick=()=>copy($('copyName'),pair.name);
});
window.addEventListener('resize',()=>{
  if(!state||closed)return;
  if(reviewing && card?.card?.chart)plot($('clip'),card.card.chart,true);
  else plot($('graph'),state.graph);
});
if(!key)end('This button is reachable','Open the full temporary link from the device, or scan the QR code on the connected screen.');
else{poll();setInterval(poll,750);}
