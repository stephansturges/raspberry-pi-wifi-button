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
let smooth=true;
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
// A centred triangular average for the live canvas only. Stop at each gap
// and keep the endpoints anchored to the actual readings.
function soften(points,line,start,end){
  for(let i=start;i<end;i++){
    const r=Math.min(4,i-start,end-1-i);
    let sum=0;
    for(let d=-r;d<=r;d++) sum+=points[i+d]*(r+1-Math.abs(d));
    line[i]=sum/((r+1)*(r+1));
  }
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
  const softenLine=!clip && smooth;
  const line=softenLine?[]:points;
  let i=0;
  while(i<points.length){
    if (!Number.isFinite(points[i])){i++;continue;}
    const start=i;
    while(i<points.length && Number.isFinite(points[i])) i++;
    if(softenLine)soften(points,line,start,i);
    c.beginPath();c.moveTo(px(start),py(line[start]));
    for(let j=start+1;j<i;j++){
      if(softenLine && j+1<i)
        c.quadraticCurveTo(px(j),py(line[j]),px(j+.5),py((line[j]+line[j+1])/2));
      else c.lineTo(px(j),py(line[j]));
    }
    c.strokeStyle='#e41749';c.stroke();
    c.lineTo(px(i-1),h-10);c.lineTo(px(start),h-10);c.closePath();
    c.fillStyle=shade;c.fill();
  }
  if(!clip) for(const index of state.presses){
    if(!Number.isFinite(line[index]))continue;
    const x=px(index),y=py(line[index]);
    const left=Math.max(32,Math.min(w-58,x-24));
    c.strokeStyle='#191915';c.lineWidth=1.5;c.setLineDash([3,4]);
    c.beginPath();c.moveTo(x,18);c.lineTo(x,h-10);c.stroke();
    c.setLineDash([]);
    c.fillStyle='#191915';c.beginPath();c.roundRect(left,0,48,20,10);c.fill();
    c.fillStyle='#fff';c.fillText('Press',left+7,10);
    c.lineWidth=2;c.beginPath();c.arc(x,y,5,0,Math.PI*2);c.fill();c.stroke();
  }
  if(valid.length && Number.isFinite(points.at(-1))){
    const x=px(points.length-1),y=py(points.at(-1));
    for(const radius of [8,4]){
      c.fillStyle=radius===4?'#e41749':'#e4174930';
      c.beginPath();c.arc(x,y,radius,0,Math.PI*2);c.fill();
    }
  }
}
function chart(){
  const s=state;
  const desc=(smooth?'Smoothed':'Raw')+' Wi-Fi strength over the last 20 seconds, now '+
    s.graph.at(-1)+' dBm. Presses detected on this chart: '+s.presses.length+'.';
  $('graph').setAttribute('aria-label',s.live?desc:'Wi-Fi signal unavailable');
  plot($('graph'),s.graph);
}
for(const id of ['smooth','raw']) $(id).onclick=()=>{
  smooth=id==='smooth';
  $('smooth').setAttribute('aria-pressed',String(smooth));
  $('raw').setAttribute('aria-pressed',String(!smooth));
  chart();
};
function requiredDips(gain){
  return gain<=1?2:4*Math.ceil(2*(gain-1));
}
function slider(){
  const v=Number($('gain').value);
  dirty=state.gain!==v;
  const count=state.room.dips;
  const required=requiredDips(v);
  const ok=!state.ai||count>=required;
  put('gainValue',v.toFixed(1));
  $('gain').setAttribute('aria-valuetext',v+' times');
  $('hint').classList.toggle('caution',v>2);
  const hint=!ok?'Needs '+required+' room dips. Record '+(required-count)+' more and use the recording.':
    dirty?'Currently '+state.gain+'×. Allow 11 seconds to recalibrate.':
    state.ai?'Trained on '+fmt(count)+' room dips. Higher settings notice smaller changes.':
             'Classic uses strong dips. Record '+required+' useful room dips to unlock AI at this setting.';
  put('hint',(v>2?'Experimental. Ordinary movement may trigger presses. ':'')+hint);
  put('saveGain',dirty?'Apply sensitivity':'Current setting');
  $('gain').disabled=!!state.rec;
  $('saveGain').disabled=!dirty||!ok||!!state.rec||!state.live||![1,2].includes(state.phase);
}
function choose(next){
  mode=next;
  for(const id of ['room','practice']) $(id).setAttribute('aria-pressed',String(mode===id));
  if(!state.rec){
    put('recordButton',mode==='room'&&(state.draft||state.room.samples)?'Continue recording':'Start recording');
    put('detail',mode==='room'&&state.draft?'Continue to add more examples, or use the draft below.':
      state.standalone?'Button presses appear here without triggering actions.':
      mode==='practice'?'Button actions are active. Wait for “Button actions paused” before covering.':
      'Recording pauses button actions. You can still see presses on the chart.');
  }
}
function background(){
  const {room,draft,rec,standalone}=state;
  const available=!rec && (room.samples>0 || !!draft);
  show('background',available);
  if(!available)return;
  const added=draft?Math.max(0,draft.samples-room.samples):0;
  put('backgroundCount',fmt(room.samples)+' readings saved'+(draft?' · '+fmt(added)+' in draft':''));
  const timer=$('duration');
  const span=timer.value==='0'?'until you stop':'for '+timer.selectedOptions[0].textContent;
  put('backgroundTip','Leave the button uncovered. '+
    (standalone?'Record silently ':'Button actions pause ')+span+'.');
  $('resume').disabled=$('record').disabled;
  put('resumeLabel','Continue recording background');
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
  put('statusText',!s.live?'Signal unavailable':s.rec?'Recording':s.decision==='press'?'Press detected':phase);
  const [kind,label]=!s.live?['wait','No signal']:
    s.decision==='press'?['press','Press detected']:
    s.phase===2?['check','Checking dip…']:
    s.decision==='filtered'?['filtered','Filtered out']:
    s.phase===1?['ready','Button ready']:['wait',s.phase===3?'Rearming…':'Learning…'];
  $('feedback').dataset.state=kind;
  put('decision',label);
  put('db',s.live?String(s.graph.at(-1)).replace('-','−'):'—');
  put('spread',s.spread??'—');
  chart();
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
  background();
  $('record').classList.toggle('stop',!!s.rec);
  if(s.rec){
    const r=s.rec;
    put('recordTitle',r.mode==='room'?'Recording room noise':'Practicing covers');
    put('timer',clock(r.sec)+(r.limit?' / '+clock(r.limit):''));
    put('samples',fmt(r.samples));
    put('hits',r.presses);
    put('gaps',r.gaps);
    const prompt=!s.live?'Waiting for Wi-Fi readings.':r.mode==='room'?
      'Move around as usual and leave the button uncovered.':
      ['Leave the button clear while it learns.','Ready. Cover for two seconds, then lift.',
       'Checking the dip. Lift after two seconds.','Lift your hand and wait for Ready.'][s.phase];
    put('recordTip',(s.standalone?'':'Button actions paused. ')+prompt);
    put('detail','Keep this page open. Recording stops after 30 seconds without a connection.');
    put('recordButton','Stop recording');
  }else{
    put('recordTitle','Record a session');
    choose(mode);
  }
  show('draft',!!s.draft&&!s.rec);
  if(s.draft){
    const n=s.draft.dips-s.room.dips;
    const need=requiredDips(s.gain);
    const enough=n>0&&s.draft.dips>=need;
    put('result',fmt(Math.max(0,s.draft.samples-s.room.samples))+' new readings · '+Math.max(0,n)+
        (n===1?' new dip. ':' new dips. ')+(enough?
          'Use all '+fmt(s.draft.dips)+' dips at your saved '+s.gain+'× sensitivity. You can undo this change.':
          'Keep recording normal movement. You need '+Math.max(1,need-s.draft.dips)+' more '+(need-s.draft.dips>1?'dips':'dip')+' at '+s.gain+'×.'));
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
  }else chart();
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
  const msg=p.reason?p.reason+' Your current settings are unchanged.':
      p.conflict?'The new filter missed a checking example. Keep the current filter and review the labels.':
      p.same?'These labels produce the filter already in use.':
      'Only the personal filter changes. These counts describe the saved cards. A small sample may miss light covers.';
  modal('Compare filters',msg,!p.reason&&!p.conflict&&!p.same?'Apply filter':'',()=>act('apply-labels',{revision:p.revision}));
  $('comparison').replaceChildren();
  p.results.forEach((v,i)=>{
    const h=document.createElement('strong'),a=document.createElement('p');
    h.textContent=i?'Checking examples · excluded from training':'Training examples';
    a.textContent=(i?state.checks:state.training)?'Now · '+v[0]+(p.reason?'':'\nNew · '+v[1]):'No examples set aside yet.';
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
$('useRoom').onclick=()=>{
  const {revision,ai,gain,draft,room}=state;
  const verb=ai?'Update room AI':'Enable room AI';
  modal(verb+'?',(ai?'Add '+fmt(draft.dips-room.dips)+' new '+(draft.dips-room.dips===1?'dip':'dips')+
    ' to the '+fmt(room.dips)+' already learned. ':
    'Switch from Classic to local AI. ')+
    'The button will use '+fmt(draft.dips)+' dips to recognize everyday movement. Your saved '+gain+
    '× sensitivity and labels stay the same. Leave the button clear for about 11 seconds. '+
    'Use “Undo last calibration” to go back.',verb,()=>act('apply-room',{revision}));
};
confirmAction('discard','Discard this draft?','The new recording statistics will be deleted from the device. Your active profile and labels stay in place.','Discard','discard');
$('room').onclick=()=>choose('room');
$('practice').onclick=()=>choose('practice');
$('duration').onchange=background;
function startRecording(kind){
  return run(async()=>{
    $('record').disabled=$('resume').disabled=true;
    put('recordButton','Starting…');
    put('resumeLabel','Starting…');
    put('detail','Keep the button clear until recording starts.');
    try{
      const next=await request('start',{mode:kind,duration:Number($('duration').value)});
      mode=kind;
      render(next);
      $('record').focus({preventScroll:true});
      $('recordTitle').closest('article').scrollIntoView({block:'nearest'});
    }finally{
      if(!closed&&!state.rec)render(state);
    }
  });
}
$('resume').onclick=()=>startRecording('room');
$('record').onclick=()=>state.rec?run(async()=>{
  const room=state.rec.mode==='room';
  render(await request('stop'));
  if(room && state.draft)$('draft').scrollIntoView({block:'nearest'});
}):startRecording(mode);
$('gain').oninput=slider;
$('saveGain').onclick=()=>act('gain',{gain:Number($('gain').value)});
$('dismiss').onclick=$('cancel').onclick=()=>$('dialog').close();
$('quit').onclick=()=>modal('End this session?','This closes the local server for everyone and stops any active recording.','End session',
  ()=>run(async()=>{await request('close');end('Session closed',state.standalone?
    'Run python3 -IBS calibrate.py --listen with your saved settings to output button presses.':
    'Button actions are active again. Open a new calibration session to make more changes.');}));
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
  else chart();
});
if(!key)end('This button is reachable','Open the full temporary link from the device, or scan the QR code on the connected screen.');
else{
  // During a possible cover, show the decision promptly without polling
  // faster throughout an unattended recording.
  (async function refresh(){
    await poll();
    if(!closed)setTimeout(refresh,state?.live && state.phase===2 && !document.hidden?250:750);
  })();
}
