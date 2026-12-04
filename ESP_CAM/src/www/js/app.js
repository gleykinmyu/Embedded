const $=id=>document.getElementById(id);
/* ---------- REST-клиент (контракт: api/openapi.yaml) ----------
 * Все запросы UI идут через api()/apiStream(): пути — литералы-шаблоны
 * ('/api/presets/{preset}/recall'), параметры отдельно (opt.path / opt.query),
 * чтобы tools/check_ui_api.py сверял каждую пару method+path с openapi.yaml. */
const ERR_HINT={
  ota_busy:'идёт обновление прошивки',
  camera_unavailable:'камера недоступна (CamTX выкл?)'
};
function errEnv(code,message){ return {ok:false,error:{code:code,message:message}}; }
function errText(env){
  const e=env&&env.error;
  if(!e) return 'нет ответа';
  let t=e.message||e.code||'ошибка';
  if(e.code&&t.indexOf(e.code)<0) t+=' ['+e.code+']';
  if(ERR_HINT[e.code]) t=ERR_HINT[e.code]+' · '+t;
  return t;
}
function noteShow(msg,kind){
  if(window.IptvNote) IptvNote.show(msg,kind);
  else{
    const note=$('note');
    if(note){
      const te=note.querySelector('.note-text')||note;
      te.textContent=msg;
      note.className='note note-bar '+kind;
      note.classList.remove('hidden');
    }
  }
}
function dataText(d){
  if(d===undefined||d===null) return 'ok';
  if(typeof d!=='object') return String(d);
  let s;
  try{ s=JSON.stringify(d); }catch(e){ s='ok'; }
  return s.length>140?s.slice(0,137)+'…':s;
}
/** Строка состояния внизу: label + результат конверта. */
function report(label,env){
  if(!env||env._stale) return;
  if(env.ok) noteShow((label?label+' · ':'')+dataText(env.data),'ok');
  else if(env._http===401) return;
  else noteShow((label?label+' · ':'')+errText(env),'err');
}
function paramFail(label,msg){
  const env=errEnv('invalid_parameter',msg);
  report(label,env);
  return env;
}
function buildUrl(path,opt){
  let u=path;
  if(opt.path) u=u.replace(/\{(\w+)\}/g,(m,k)=>encodeURIComponent(String(opt.path[k])));
  if(opt.query){
    const q=new URLSearchParams();
    Object.keys(opt.query).forEach(k=>{
      const v=opt.query[k];
      if(v===undefined||v===null) return;
      (Array.isArray(v)?v:[v]).forEach(x=>q.append(k,String(x)));
    });
    const s=q.toString();
    if(s) u+='?'+s;
  }
  return u;
}
function fetchInit(method,body,opt){
  /* X-Esp-Client: ui — на всех запросах; без него cookie-сессия не принимается. */
  const headers=Object.assign({'X-Esp-Client':'ui'},opt.headers||{});
  const init={method:method,cache:'no-store',credentials:'same-origin',headers:headers};
  if(body!==undefined&&body!==null){
    headers['Content-Type']='application/json';
    init.body=JSON.stringify(body);
  }
  if(opt.signal) init.signal=opt.signal;
  return init;
}
async function readEnv(r){
  let env=null;
  try{ env=await r.json(); }catch(e){}
  if(!env||typeof env!=='object') env=errEnv('bad_response','HTTP '+r.status);
  if(env.ok!==true&&!env.error) env=errEnv('bad_response','HTTP '+r.status);
  env._http=r.status;
  return env;
}
let _probe401=null;
/** Единая обработка 401: один раз сверить сессию (гонка cookie), иначе — на экран входа. */
async function handle401(mark){
  if(window.AUTH&&AUTH.stale(mark)) return;
  if(_probe401) return _probe401;
  _probe401=(async()=>{
    try{
      const me=await api('GET','/api/auth/session',null,{quiet:true,noGate:true});
      if(window.AUTH&&AUTH.stale(mark)) return;
      if(me&&me.ok&&me.data&&me.data.authenticated){ if(window.AUTH) AUTH.noteSession(me.data); return; }
      authGateOrDefer('Сессия истекла');
    }finally{ _probe401=null; }
  })();
  return _probe401;
}
/** api(method, path, body?, opt?) -> конверт {ok,data} | {ok:false,error}.
 *  opt: path{}, query{}, headers{}, label, quiet (без строки состояния), quietOk, noGate, timeoutMs. */
async function api(method,path,body,opt){
  opt=opt||{};
  const label=opt.label||'';
  const mark=window.AUTH?AUTH.mark():0;
  let env;
  let timer=null;
  if(opt.timeoutMs&&!opt.signal){
    const ac=new AbortController();
    opt=Object.assign({},opt,{signal:ac.signal});
    timer=setTimeout(()=>ac.abort(),opt.timeoutMs);
  }
  try{
    const r=await fetch(buildUrl(path,opt),fetchInit(method,body,opt));
    env=await readEnv(r);
  }catch(e){
    env=(e&&e.name==='AbortError')?errEnv('timeout','нет ответа'):errEnv('network','нет связи');
  }finally{
    if(timer!==null) clearTimeout(timer);
  }
  if(window.AUTH&&AUTH.stale(mark)) return {ok:false,_stale:true,error:{code:'stale',message:'сессия сменилась'}};
  if(env._http===401&&!opt.noGate) await handle401(mark);
  if(!opt.quiet&&!(opt.quietOk&&env.ok)) report(label,env);
  return env;
}
/** Потоковый GET (NDJSON). Возвращает {r} при 2xx или {env} при ошибке, {aborted:true} при abort. */
async function apiStream(method,path,opt){
  opt=opt||{};
  const mark=window.AUTH?AUTH.mark():0;
  let r;
  try{
    r=await fetch(buildUrl(path,opt),fetchInit(method,undefined,opt));
  }catch(e){
    if(e&&e.name==='AbortError') return {aborted:true};
    return {env:errEnv('network','нет связи')};
  }
  if(!r.ok){
    const env=await readEnv(r);
    if(r.status===401&&!opt.noGate) await handle401(mark);
    return {env:env};
  }
  return {r:r};
}
function val(id,def=''){ const el=$(id); return el?el.value:def; }
function bool01(v){ return String(v)==='1'; }
function hex2(n){ return Math.max(0,Math.min(255,n|0)).toString(16).toUpperCase().padStart(2,'0'); }
function hex16(s){
  const t=String(s||'').trim().replace(/^0x/i,'');
  if(!/^[0-9a-f]{1,4}$/i.test(t)) return null;
  return parseInt(t,16);
}
function hex4(n){ return '0x'+Number(n).toString(16).toUpperCase().padStart(4,'0'); }
function intOf(v,def){ const n=parseInt(v,10); return isNaN(n)?def:n; }
/** Painting UI −150…+150 шаг 5 ↔ offset −30…+30 (контракт paint/*). */
function paintOffset(n){
  const v=Math.round(intOf(n,0)/5);
  return Math.max(-30,Math.min(30,v));
}
function paintToUi(offset){ return Math.max(-150,Math.min(150,offset*5)); }

function authGateOrDefer(why){
  if(window.AUTH && typeof AUTH.inGateGrace==='function' && AUTH.inGateGrace()) return;
  if(window._ptHold>0){
    window._authDeferredGate=true;
    return;
  }
  if(window.AUTH) AUTH.showGate(true, why||'Сессия истекла');
}

/* ---------- Движение: контроллер удержания (js/hold.js) ---------- */
/** hold-кнопка → ось и знак (pan + вправо, tilt + вверх, zoom + tele, focus + far). Инверсию делает мост. */
const HOLD_AXIS={
  pan_left:['pan',-1], pan_right:['pan',1],
  tilt_up:['tilt',1], tilt_down:['tilt',-1],
  zoom_tele:['zoom',1], zoom_wide:['zoom',-1],
  focus_far:['focus',1], focus_near:['focus',-1]
};
const holdCtl=HoldController.createHoldController({
  request:(m,p,b)=>api(m,p,b,{label:p==='/api/motion'?'move':'stop',quietOk:p==='/api/motion',timeoutMs:3000}),
  getRate:()=>intOf(val('rate','60'),60),
  onError:()=>{ document.querySelectorAll('[data-hold]').forEach(b=>{ b._down=false; }); },
  onIdle:()=>endPtHold()
});
function beginPtHold(){
  window._ptHold=(window._ptHold||0)+1;
  if(window.AUTH&&typeof AUTH.markActive==='function') AUTH.markActive();
}
function endPtHold(){
  window._ptHold=0;
  if(window._authDeferredGate){
    window._authDeferredGate=false;
    if(document.body.classList.contains('login')) return;
    if(window.AUTH) AUTH.showGate(true,'Сессия истекла');
  }
}
function releaseAllHolds(force){
  document.querySelectorAll('[data-hold]').forEach(b=>{ b._down=false; });
  holdCtl.releaseAll(!!force);
}
window.addEventListener('blur',()=>releaseAllHolds(false));
document.addEventListener('visibilitychange',()=>{ if(document.hidden) releaseAllHolds(false); });

/** motion.axes (idle|moving|stop_pending) → подсветка кнопок; stop_failed → предупреждение со STOP. */
function applyMotionState(mo){
  if(!mo) return;
  document.querySelectorAll('[data-hold]').forEach(b=>{
    const ax=HOLD_AXIS[b.dataset.hold];
    const st=ax&&mo.axes?mo.axes[ax[0]]:'idle';
    b.classList.toggle('ax-moving',st==='moving');
    b.classList.toggle('ax-pend',st==='stop_pending');
  });
  const w=$('stop_warn');
  if(w) w.hidden=!mo.stop_failed;
}

/* ---------- Лимиты ---------- */
const LIMIT_AXES=['tilt_up','tilt_down','pan_left','pan_right'];
const HOLD_LIMIT_AXIS={tilt_up:'tilt_up',tilt_down:'tilt_down',pan_left:'pan_left',pan_right:'pan_right'};
function setLimitArm(on){
  window._limitArm=!!on;
  const b=$('limit_arm');
  if(b){ b.classList.toggle('armed', !!on); b.setAttribute('aria-pressed', on?'true':'false'); }
}
const LIMIT_TITLE={unknown:'лимит неизвестен',clear:'лимита нет',set:'лимит стоит'};
window._limits={tilt_up:'unknown',tilt_down:'unknown',pan_left:'unknown',pan_right:'unknown'};
function applyLimits(lim){
  if(!lim) return;
  LIMIT_AXES.forEach(ax=>{
    const s=(lim[ax]==='clear'||lim[ax]==='set')?lim[ax]:'unknown';
    window._limits[ax]=s;
    const b=document.querySelector('[data-hold="'+ax+'"]');
    if(!b) return;
    b.classList.toggle('lim-set', s==='set');
    b.classList.toggle('lim-unk', s==='unknown');
    b.title=LIMIT_TITLE[s];
  });
}
async function fireLimitAxis(axis){
  setLimitArm(false);
  const caps=window._caps||{};
  let d;
  if(caps.limit_set){
    /* стоит → снять, иначе поставить */
    d=await api('PUT','/api/limits/{axis}',{state:window._limits[axis]==='set'?'clear':'set'},
      {path:{axis:axis},label:'limit '+axis});
  }else{
    d=await api('POST','/api/limits/{axis}/toggle',null,{path:{axis:axis},label:'limit '+axis});
  }
  if(d&&d.ok&&d.data&&(d.data.state==='set'||d.data.state==='clear')){
    const next=Object.assign({},window._limits);
    next[d.data.axis||axis]=d.data.state;
    applyLimits(next);
  }
  return d;
}
const limArmBtn=$('limit_arm');
if(limArmBtn){
  limArmBtn.addEventListener('click',()=>{
    setLimitArm(!window._limitArm);
  });
}
/* сброс Limit: клик в пустое (не Limit и не ось PT) */
document.addEventListener('pointerdown',e=>{
  if(!window._limitArm) return;
  const t=e.target;
  if(!t||!t.closest) return;
  if(t.closest('#limit_arm')) return;
  const hold=t.closest('[data-hold]');
  if(hold && HOLD_LIMIT_AXIS[hold.dataset.hold]) return;
  setLimitArm(false);
}, true);
function bindHold(el){
  const cmd=el.dataset.hold;
  const ax=HOLD_AXIS[cmd];
  el._down=false;
  const go=ev=>{
    if(ev.pointerType==='mouse' && ev.button!==0) return;
    ev.preventDefault();
    const limAx=HOLD_LIMIT_AXIS[cmd];
    if(window._limitArm && limAx){
      try{ el.setPointerCapture(ev.pointerId); }catch(err){}
      fireLimitAxis(limAx);
      return;
    }
    try{ el.setPointerCapture(ev.pointerId); }catch(err){}
    if(el._down||!ax) return;
    el._down=true;
    beginPtHold();
    if(window.PresetUI&&PresetUI.onHoldMove) PresetUI.onHoldMove(cmd);
    holdCtl.press(ax[0],ax[1]);
  };
  const halt=ev=>{
    if(!el._down) return;
    el._down=false;
    if(ev&&ev.cancelable) ev.preventDefault();
    holdCtl.release(ax[0]);
  };
  el.addEventListener('pointerdown',go);
  el.addEventListener('pointerup',halt);
  el.addEventListener('pointercancel',halt);
  el.addEventListener('lostpointercapture',halt);
  window.addEventListener('pointerup',halt);
}
document.querySelectorAll('[data-hold]').forEach(bindHold);

/* ---------- Головка (PT) ---------- */
const PATH_NAMES=['normal','diagonal'];
const SPEED_NAMES=['slow','mid','fast'];
const SPAN_NAMES=['narrow','wide'];
const FAN_MODES=['auto','high','mid','low'];
const WIPER_MODES=['off','fast','slow'];
function onOff(el){ return bool01(el.value); }
function showPos(p){
  if($('pos')) $('pos').textContent='pan '+hex4(p.pan)+' tilt '+hex4(p.tilt);
}
function showOptics(o){
  if(o.zoom!==undefined&&$('zoom')) $('zoom').value=hex4(o.zoom);
  if(o.focus!==undefined&&$('focus')) $('focus').value=hex4(o.focus);
  if(o.iris!==undefined&&$('iris')) $('iris').value=hex4(o.iris);
}
async function readOptics(label){
  const d=await api('GET','/api/optics',null,{label:label});
  if(d.ok) showOptics(d.data);
  return d;
}
async function readAim(view,label){
  const d=await api('GET','/api/aim',null,{query:{view:view},label:label});
  if(d.ok) showPos(d.data);
  return d;
}
async function setOptics(keys,label){
  const body={};
  for(const k of keys){
    const n=hex16(val(k==='zoom'?'zoom':(k==='focus'?'focus':'iris')));
    if(n===null) return paramFail(label,k+': ожидается 0000..FFFF');
    body[k]=n;
  }
  return api('PATCH','/api/optics',body,{label:label});
}
async function sendRaw(kind,await_reply){
  const head=kind==='head';
  const command=(head?val('rawcmd'):val('camrawcmd','')).trim();
  const payload=(head?val('rawpay'):val('camrawpay','')).trim();
  const label=(head?'raw PT ':'raw Cam ')+(command||'—');
  if(!command) return paramFail(label,'пустая команда');
  const body={command:head?command:command.toUpperCase(),await_reply:await_reply};
  if(payload) body.payload=payload;
  if(head) return api('POST','/api/diagnostics/protocol/head',body,{label:label});
  return api('POST','/api/diagnostics/protocol/camera',body,{label:label});
}
const PT_CMD={
  stop:async()=>{ releaseAllHolds(true); },
  home:()=>api('POST','/api/motion/home',null,{label:'home'}),
  power_on:()=>api('POST','/api/power',{state:'on'},{label:'power'}),
  power_off:()=>api('POST','/api/power',{state:'off'},{label:'power'}),
  power_on_cam:()=>api('POST','/api/power',{state:'on',camera_link:'enable'},{label:'power'}),
  power_on_nocam:()=>api('POST','/api/power',{state:'on',camera_link:'disable'},{label:'power'}),
  preset_latest:()=>PresetUI.refreshLatest(true),
  preset_map:async()=>{
    const d=await api('GET','/api/presets',null,{label:'presets'});
    if(d.ok&&window.PresetUI) PresetUI.applyMap(d.data.occupied);
    return d;
  },
  set_pt:()=>{
    const pan=hex16(val('apan','0x8000')), tilt=hex16(val('atilt','0x8000'));
    if(pan===null||tilt===null) return paramFail('aim','pan/tilt: ожидается 0000..FFFF');
    return api('PUT','/api/aim',{pan:pan,tilt:tilt},{label:'aim'});
  },
  set_lens:()=>setOptics(['zoom','focus','iris'],'optics'),
  set_zoom:()=>setOptics(['zoom'],'optics zoom'),
  set_focus:()=>setOptics(['focus'],'optics focus'),
  set_iris:()=>setOptics(['iris'],'optics iris'),
  pos:()=>readAim('control','aim'),
  pos_disp:()=>readAim('displayed','aim displayed'),
  get_zoom:()=>readOptics('optics'),
  get_focus:()=>readOptics('optics'),
  get_iris:()=>readOptics('optics'),
  req_lens:()=>readOptics('optics'),
  req_exposure:()=>api('GET','/api/diagnostics/exposure',null,{label:'exposure'}),
  req_error:()=>api('GET','/api/diagnostics/fault',null,{label:'fault'}),
  req_landing:()=>api('GET','/api/diagnostics/landing',null,{label:'landing'}),
  req_ver:()=>api('GET','/api/diagnostics/head/version',null,{label:'head version'}),
  req_heater:()=>api('GET','/api/diagnostics/heater',null,{label:'heater'}),
  req_defrost:()=>api('GET','/api/diagnostics/defroster',null,{label:'defroster'}),
  fan2:()=>api('PUT','/api/fans/{fan}',{mode:FAN_MODES[intOf(val('fan','0'),0)]||'auto'},
    {path:{fan:'secondary'},label:'fan 2'}),
  set_models:async()=>{
    const d=await api('PUT','/api/bridge/models',{head:val('ptmodel'),camera:val('cammodel')},{label:'models'});
    if(d.ok) tick();
    return d;
  },
  raw:()=>sendRaw('head',true),
  raw_send:()=>sendRaw('head',false)
};
const PT_SET={
  preset_mode:el=>api('PUT','/api/presets/travel/path',{path:PATH_NAMES[intOf(el.value,0)]||'normal'},{label:'preset path'}),
  preset_speed:el=>api('PUT','/api/presets/travel/speed',{speed:SPEED_NAMES[intOf(el.value,0)]||'slow'},{label:'preset speed'}),
  preset_speed_unit:el=>{
    const n=parseInt(String(el.value).trim(),16);
    if(!(n>=0&&n<=4095)) return paramFail('preset speed table','ожидается 000..FFF');
    return api('PUT','/api/presets/travel/table',{value:n},{label:'preset speed table'});
  },
  lens_ctrl:el=>api('PUT','/api/optics/position-control',{enabled:onOff(el)},{label:'lens position control'}),
  tilt_range:el=>api('PUT','/api/installation/tilt-span',{span:SPAN_NAMES[intOf(el.value,0)]||'narrow'},{label:'tilt span'}),
  tally:el=>api('PUT','/api/tally',{enabled:onOff(el)},{label:'tally'}),
  wireless:el=>api('PUT','/api/wireless-control',{enabled:onOff(el)},{label:'wireless'}),
  washer:el=>api('PUT','/api/washer',{enabled:onOff(el)},{label:'washer'}),
  option:el=>api('PUT','/api/option-output',{enabled:onOff(el)},{label:'option'}),
  fan:el=>api('PUT','/api/fans/{fan}',{mode:FAN_MODES[intOf(el.value,0)]||'auto'},{path:{fan:'primary'},label:'fan'}),
  wiper:el=>api('PUT','/api/wiper',{mode:WIPER_MODES[intOf(el.value,0)]||'off'},{label:'wiper'})
};

/* ---------- Камера ---------- */
const SCAN_MODES=['field','frame','frame_2'];
function irisPosition(){
  const pct=Math.max(0,Math.min(100,intOf(val('cmiris','50'),50)));
  return Math.round(pct*65535/100);
}
function gainStep(){ return intOf(val('cgain','0'),0); }
function setIrisMode(){
  if(val('ciris','0')==='1') return api('PUT','/api/camera/iris',{mode:'auto'},{label:'iris'});
  return api('PUT','/api/camera/iris',{mode:'manual',position:irisPosition()},{label:'iris'});
}
function setGain(){
  if(val('cgain_mode','manual')==='agc') return api('PUT','/api/camera/gain',{mode:'agc'},{label:'gain'});
  return api('PUT','/api/camera/gain',{mode:'manual',step:gainStep()},{label:'gain'});
}
function osdHex(el){
  const key=el.dataset.key||'';
  let v=el.value;
  if(el.type==='range'){
    let hi=100;
    if(key==='wclip') hi=15;
    else if(key.indexOf('mx_')===0) hi=62;
    v=hex2(Math.max(0,Math.min(hi,intOf(v,0))));
  }
  return v;
}
function setOsdFromEl(el){
  const name=el.dataset.key||'';
  if(!name) return paramFail('osd','нет имени параметра');
  return api('PUT','/api/camera/osd/{name}',{value:osdHex(el)},{path:{name:name},label:'osd '+name});
}
const CAM_CMD={
  menu_on:async()=>{
    const d=await api('PUT','/api/camera/menu',{open:true},{label:'menu'});
    if(d.ok) setOsdUi(true);
    return d;
  },
  menu_off:async()=>{
    const d=await api('PUT','/api/camera/menu',{open:false},{label:'menu'});
    if(d.ok) setOsdUi(false);
    return d;
  },
  item_sw:()=>api('POST','/api/camera/menu/keys',{key:'item'},{label:'menu key'}),
  yes_sw:()=>api('POST','/api/camera/menu/keys',{key:'yes'},{label:'menu key'}),
  no_sw:()=>api('POST','/api/camera/menu/keys',{key:'no'},{label:'menu key'}),
  left_sw:()=>api('POST','/api/camera/menu/keys',{key:'left'},{label:'menu key'}),
  right_sw:()=>api('POST','/api/camera/menu/keys',{key:'right'},{label:'menu key'}),
  awc_start:()=>api('POST','/api/camera/white-balance/sample',null,{label:'white balance'}),
  abc_start:()=>api('POST','/api/camera/black-balance/sample',null,{label:'black balance'}),
  monitor:()=>api('PUT','/api/camera/monitor',{page:val('cdxx','00').trim(),value:val('cmon','0').trim()},{label:'monitor'}),
  model:async()=>{
    const d=await api('GET','/api/camera/identity/model',null,{label:'cam model'});
    if(d.ok&&$('camparams')) $('camparams').textContent='model='+d.data.name;
    return d;
  },
  version:async()=>{
    const d=await api('GET','/api/camera/identity/version',null,{label:'cam version'});
    if(d.ok&&$('camparams')) $('camparams').textContent='version='+d.data.version;
    return d;
  },
  raw:()=>sendRaw('camera',true),
  raw_send:()=>sendRaw('camera',false)
};
const CAM_SET={
  iris_am:el=>setIrisMode(),
  man_iris:el=>{ if(val('ciris','0')==='1') return null; return setIrisMode(); },
  light_area:el=>api('PUT','/api/camera/metering/area',{index:intOf(el.value,0)},{label:'metering area'}),
  light_peak:el=>api('PUT','/api/camera/metering/peak',{balance:Math.max(0,Math.min(100,intOf(el.value,50)))},{label:'metering peak'}),
  shutter_mode:el=>api('PUT','/api/camera/shutter',{choice:el.value},{label:'shutter'}),
  synchro:el=>{
    const lo=intOf(el.min,1), hi=intOf(el.max,0x137);
    const n=Math.max(lo,Math.min(hi,intOf(el.value,lo)));
    return api('PUT','/api/camera/synchro-scan',{value:n},{label:'synchro scan'});
  },
  gain_mode:el=>setGain(),
  gain:el=>setGain(),
  dig_gain:el=>api('PUT','/api/camera/digital-gain',{level:intOf(el.value,0)},{label:'digital gain'}),
  agc_max:el=>api('PUT','/api/camera/agc-ceiling',{choice:el.value},{label:'agc ceiling'}),
  scene:el=>api('PUT','/api/camera/scene',{file:intOf(el.value,0)},{label:'scene'}),
  scene_data:el=>api('PUT','/api/camera/scene/memory',{token:String(el.value).trim()},{label:'scene memory'}),
  awc_mode:el=>api('PUT','/api/camera/white-balance',{choice:el.value},{label:'white balance'}),
  chroma:el=>api('PUT','/api/camera/chroma',{level:Math.max(-3,Math.min(3,intOf(el.value,0)))},{label:'chroma'}),
  negpos:el=>api('PUT','/api/camera/polarity',{negative:onOff(el)},{label:'polarity'}),
  r_gain:el=>api('PUT','/api/camera/paint/gain',{channel:'red',offset:paintOffset(el.value)},{label:'red gain'}),
  b_gain:el=>api('PUT','/api/camera/paint/gain',{channel:'blue',offset:paintOffset(el.value)},{label:'blue gain'}),
  r_ped:el=>api('PUT','/api/camera/paint/pedestal',{channel:'red',offset:paintOffset(el.value)},{label:'red pedestal'}),
  b_ped:el=>api('PUT','/api/camera/paint/pedestal',{channel:'blue',offset:paintOffset(el.value)},{label:'blue pedestal'}),
  t_ped:el=>api('PUT','/api/camera/paint/pedestal',{channel:'master',offset:paintOffset(el.value)},{label:'master pedestal'}),
  detail:el=>api('PUT','/api/camera/detail',{level:intOf(el.value,0)},{label:'detail'}),
  hd_detail:el=>api('PUT','/api/camera/detail/hd',{level:intOf(el.value,0)},{label:'hd detail'}),
  total_dtl:el=>api('PUT','/api/camera/detail/master',{choice:el.value},{label:'master detail'}),
  gamma:el=>api('PUT','/api/camera/gamma',{choice:el.value},{label:'gamma'}),
  dnr3d:el=>api('PUT','/api/camera/noise-reduction',{level:intOf(el.value,0)},{label:'3D-DNR'}),
  black_shade:el=>api('PUT','/api/camera/shading',{enabled:onOff(el)},{label:'shading'}),
  colorbar:el=>api('PUT','/api/camera/bars',{mode:el.value==='bars'?'bars':'picture'},{label:'bars'}),
  filter:el=>api('PUT','/api/camera/nd-filter',{step:intOf(el.value,0)},{label:'ND filter'}),
  af:el=>api('PUT','/api/camera/focus',{automatic:onOff(el)},{label:'focus'}),
  fieldframe:el=>api('PUT','/api/camera/scan',{mode:SCAN_MODES.indexOf(el.value)>=0?el.value:'field'},{label:'scan'}),
  genlock:el=>api('PUT','/api/camera/genlock',{choice:el.value},{label:'genlock'}),
  lens_h:el=>api('PUT','/api/camera/lens-interface',{code:String(el.value).trim()},{label:'lens interface'}),
  osd_set:el=>setOsdFromEl(el)
};
/** Переключатели, после которых зависимые поля меняют видимость и перечитываются. */
const CAM_DEP_TRIGGER={iris_am:1,shutter_mode:1,gain_mode:1,gain:1,awc_mode:1};
async function camSet(key,el){
  const fn=CAM_SET[key];
  if(!fn) return null;
  const d=await fn(el);
  if(CAM_DEP_TRIGGER[key]){
    if(key==='gain_mode'||key==='gain') window._gainAgc=($('cgain_mode')&&$('cgain_mode').value==='agc');
    updateCamDeps({fetchNew:!!(d&&d.ok)});
  }
  return d;
}
/** Зависимости из GET /api/camera/catalog (dependencies[{name,gate}]). */
function menuDeps(){ return window._menuDeps||[]; }
function namesForGates(gates){
  const g=new Set(gates||[]);
  const names=[];
  menuDeps().forEach(e=>{
    if(e&&e.gate&&g.has(e.gate)&&e.name&&names.indexOf(e.name)<0) names.push(e.name);
  });
  return names;
}
function evalMenuGate(gate, st){
  if(!gate) return true;
  if(gate==='iris:manual') return st.irisAm==='0';
  if(gate==='iris:auto') return st.irisAm==='1';
  if(gate==='gain:manual') return !st.agc;
  if(gate==='gain:agc') return !!st.agc;
  if(gate==='shut:synchro') return st.shutSyn;
  if(gate==='awc:atw') return st.awcAtw;
  if(gate==='awc:mem') return st.awcMem;
  if(gate==='awc:nopreset') return st.awcNopreset;
  return false;
}
function camMenuPrimaryState(){
  const irisAm=$('ciris')?$('ciris').value:'0';
  const shut=$('shut')?$('shut').value:'';
  const agc=($('cgain_mode')&&$('cgain_mode').value==='agc')||!!window._gainAgc;
  window._gainAgc=!!agc;
  const awc=$('awc')?String($('awc').value):'';
  const camId=(window._rangesCamId||($('cammodel')&&$('cammodel').value)||'').toLowerCase();
  const synV=window._shutSynchroV;
  const shutSyn=synV!=null && synV!=='' && shut===String(synV);
  const awcHe=/^(he|ue)/.test(camId);
  const awcAtw=(awc==='0');
  const awcMem=awcHe?(awc==='1'||awc==='2'):(awc==='2'||awc==='3');
  const awcPreset=awcHe?(awc==='3'||awc==='4'):(awc==='4'||awc==='5');
  return {irisAm,shut,agc,awc,camId,shutSyn,awcAtw,awcMem,awcNopreset:!awcPreset};
}
function abortCamParams(){
  if(window._camParamsAbort){
    try{ window._camParamsAbort.abort(); }catch(e){}
    window._camParamsAbort=null;
  }
}
/** Значение потока camera/values → элементы UI (имена — контрактные, см. CameraSampleName). */
function setSel(id,v){
  const el=$(id);
  if(!el||v===undefined||v===null) return;
  const s=String(v).toLowerCase();
  const o=[...el.options].find(x=>String(x.value).toLowerCase()===s);
  if(o) el.value=o.value;
}
function setSlide(id,n){
  const el=$(id);
  if(!el||typeof n!=='number'||isNaN(n)) return;
  el.value=String(n);
  updateSlideLabel(el);
}
function applyOsdSample(name,token){
  document.querySelectorAll('[data-send="osd_set"][data-key="'+name+'"]').forEach(el=>{
    if(el.tagName==='SELECT') setSel(el.id,token);
    else{
      const n=parseInt(String(token),16);
      if(!isNaN(n)){ el.value=String(n); updateSlideLabel(el); }
    }
  });
}
const SAMPLE_SEL={
  shutter:'shut', white_balance:'awc', scene:'scene', master_detail:'cdtl', gamma:'cgam',
  agc_ceiling:'cagc', genlock:'cgen', nd:'cfilt', detail:'cdet', hd_detail:'chdet',
  noise_reduction:'c3dnr', digital_gain:'cdig', metering_area:'carea',
  bars:'cbar', scan:'cff'
};
const SAMPLE_SLIDE={
  synchro:'sync', gain_step:'cgain', metering_peak:'cpeak', chroma:'cchr'
};
const SAMPLE_PAINT={
  red_gain:'crg', blue_gain:'cbg', red_pedestal:'crp', blue_pedestal:'cbp', master_pedestal:'ctped'
};
function applyCamValue(name,v){
  if(typeof name!=='string') return;
  if(name.indexOf('osd.')===0){ applyOsdSample(name.slice(4),v); return; }
  if(name==='gain_mode'){
    window._gainAgc=(v==='agc');
    setSel('cgain_mode',v);
  }else if(SAMPLE_SEL[name]){
    setSel(SAMPLE_SEL[name],v);
  }else if(SAMPLE_SLIDE[name]){
    setSlide(SAMPLE_SLIDE[name],Number(v));
  }else if(SAMPLE_PAINT[name]){
    setSlide(SAMPLE_PAINT[name],paintToUi(Number(v)));
  }else if(name==='iris_mode'){
    setSel('ciris',v==='auto'?'1':'0');
  }else if(name==='iris'){
    setSlide('cmiris',Math.max(0,Math.min(100,Math.round(Number(v)*100/65535))));
  }else if(name==='polarity'){
    setSel('cneg',v?'1':'0');
  }else if(name==='focus'){
    setSel('caf',v?'1':'0');
  }else if(name==='menu'){
    setOsdUi(v===true);
  }
}
function flashGotAll(where){
  noteShow((where?where+' · ':'')+'все значения получены','ok');
}
/** GET /api/camera/values: NDJSON, читаем построчно; строки sample применяем сразу. */
async function streamCameraValues(query,opt){
  opt=opt||{};
  abortCamParams();
  const ac=new AbortController();
  window._camParamsAbort=ac;
  const lines=[];
  const out={complete:false,ok:false,sampleErrors:0};
  const label=opt.label||'cam/values';
  let reader;
  let started=false;
  function invalidStream(){
    out.complete=false;
    out.reason='invalid_stream';
    noteShow(label+' · повреждённый поток NDJSON','err');
    return out;
  }
  try{
    const res=await apiStream('GET','/api/camera/values',{query:query,signal:ac.signal});
    if(res.aborted||ac.signal.aborted){ out.aborted=true; return out; }
    if(!res.r){ report(label,res.env); return out; }
    if(!res.r.body) return invalidStream();
    reader=res.r.body.getReader();
    const dec=new TextDecoder();
    let buf='';
    const onLine=line=>{
      let o;
      try{ o=JSON.parse(line); }catch(e){ return false; }
      if(!o||typeof o!=='object'||out.ended) return false;
      if(o.event==='start'){
        if(started||!['full','dependencies'].includes(o.scope)||typeof o.camera!=='string') return false;
        started=true;
        return true;
      }
      if(!started) return false;
      if(o.event==='phase') return ['primary','dependent','remaining'].includes(o.phase);
      if(o.event==='sample'){
        if(typeof o.name!=='string'||!o.name) return false;
        if(typeof o.error==='string'&&o.error&&o.value===undefined){
          out.sampleErrors++;
          lines.push(o.name+' = !'+o.error);
        }else if(o.error===undefined&&['string','number','boolean'].includes(typeof o.value)){
          lines.push(o.name+' = '+o.value);
          applyCamValue(o.name,o.value);
        }else return false;
        const el=$('camparams'); if(el&&opt.show) el.textContent=lines.join('\n');
        return true;
      }
      if(o.event!=='end'||typeof o.complete!=='boolean') return false;
      if(o.complete?o.reason!==undefined:typeof o.reason!=='string'||!o.reason) return false;
      out.ended=true;
      out.complete=o.complete;
      out.reason=o.reason;
      return true;
    };
    for(;;){
      const {done,value}=await reader.read();
      if(ac.signal.aborted){ out.aborted=true; out.complete=false; return out; }
      if(done) break;
      buf+=dec.decode(value,{stream:true});
      for(;;){
        const i=buf.indexOf('\n');
        if(i<0) break;
        const line=buf.slice(0,i).trim();
        buf=buf.slice(i+1);
        if(line&&!onLine(line)) return invalidStream();
      }
    }
    buf+=dec.decode();
    if(buf.trim()&&!onLine(buf.trim())) return invalidStream();
    out.ok=out.complete&&out.sampleErrors===0;
    updateCamDeps();
    if(!out.ended){
      out.reason='truncated_stream';
      noteShow(label+' · поток завершился без строки end','err');
    }else if(!out.complete) noteShow(label+' · чтение прервано: '+out.reason,'err');
    else if(out.sampleErrors) noteShow(label+' · ошибок чтения параметров: '+out.sampleErrors,'err');
    else if(opt.flash) flashGotAll('Camera');
  }catch(e){
    out.complete=false;
    out.ok=false;
    if(ac.signal.aborted||(e&&e.name==='AbortError')) out.aborted=true;
    else{
      out.reason=reader?'truncated_stream':'network';
      noteShow(label+' · '+(reader?'поток прерван':'нет связи'),'err');
    }
  }finally{
    if(reader) void reader.cancel().catch(()=>{});
    if(window._camParamsAbort===ac) window._camParamsAbort=null;
  }
  return out;
}
async function loadCamParamsScope(scope, gates, names){
  if(window._camDepsBusy) return;
  window._camDepsBusy=true;
  try{
    await streamCameraValues({scope:scope,name:names&&names.length?names:undefined},{label:'cam/values deps'});
  }finally{ window._camDepsBusy=false; }
}
async function loadCamParams(quiet){
  if(window._camParamsBusy) return;
  window._camParamsBusy=true;
  try{
    await streamCameraValues({scope:'full'},{label:'cam/values',show:true,flash:true});
  }finally{ window._camParamsBusy=false; }
}
/** Условная видимость + частичное чтение по таблице dependencies. */
function updateCamDeps(opts){
  opts=opts||{};
  const st=camMenuPrimaryState();
  const prevGates=window._depGates||{};
  const curGates={};
  menuDeps().forEach(e=>{
    if(e&&e.gate) curGates[e.gate]=evalMenuGate(e.gate, st);
  });
  /* gates без строк в таблице (iris:auto и т.п.) — только UI */
  curGates['iris:auto']=evalMenuGate('iris:auto', st);

  const camOk=(el)=>{
    const raw=el.getAttribute('data-cam');
    if(!raw) return true;
    const list=raw.toLowerCase().split(/\s+/);
    return list.includes(st.camId)||list.some(x=>st.camId.indexOf(x)===0);
  };
  document.querySelectorAll('[data-dep],[data-cam]').forEach(el=>{
    const dep=el.getAttribute('data-dep');
    const show=camOk(el)&&(dep?evalMenuGate(dep, st):true);
    el.hidden=!show;
  });
  window._depGates=curGates;
  if($('cmiris')) $('cmiris').disabled=(st.irisAm==='1');
  if($('cgain')) $('cgain').disabled=st.agc;
  const awcExec=$('awc_exec');
  if(awcExec) awcExec.hidden=!st.awcMem;
  if(opts.fetchNew){
    const newly=[];
    Object.keys(curGates).forEach(g=>{
      if(curGates[g] && !prevGates[g]) newly.push(g);
    });
    const names=namesForGates(newly);
    if(names.length) loadCamParamsScope('dependencies', newly, names);
  }
}
function updateExposureUi(){ updateCamDeps(); }
document.querySelectorAll('.tabs .tab').forEach(b=>{
  b.onclick=()=>{
    document.querySelectorAll('.tabs .tab').forEach(x=>x.classList.remove('active'));
    document.querySelectorAll('.tab-panel').forEach(x=>{ x.hidden=true; });
    b.classList.add('active');
    const pan=$(b.dataset.tab);
    if(pan) pan.hidden=false;
    if(b.dataset.tab==='ptz' && window.PresetUI){
      if(PresetUI.refreshOccupied) PresetUI.refreshOccupied(true);
      if(PresetUI.refreshLatest) PresetUI.refreshLatest();
    }
    if(b.dataset.tab==='cam') loadCamParams(true);
    if(b.dataset.tab==='osd') applyOsdLabels();
  };
});
document.body.addEventListener('click',e=>{
  const b=e.target.closest('[data-cmd]');
  if(!b||b.hasAttribute('data-hold')) return;
  const apiName=b.dataset.api||'ptz';
  const cmd=b.dataset.cmd;
  if(apiName==='ptz' && /^power_/.test(cmd||'')) abortCamParams();
  const fn=(apiName==='cam'?CAM_CMD:PT_CMD)[cmd];
  if(fn) fn(b);
});
function sendFromEl(el){
  const cmd=el.dataset.send; if(!cmd) return;
  if((el.dataset.api||'ptz')==='cam') camSet(cmd, el);
  else if(PT_SET[cmd]) PT_SET[cmd](el);
}
const _slideDebounce=new WeakMap();
function updateSlideLabel(el){
  const id=el.id, v=el.value;
  if(id==='rate'){ $('spd').textContent=v; return; }
  if(id==='cgain'&&$('cgain_v')) $('cgain_v').textContent=v;
  if(id==='cmiris'&&$('cmiris_v')) $('cmiris_v').textContent=v;
  if(id==='cpeak'&&$('cpeak_v')) $('cpeak_v').textContent=String(parseInt(v,10)-50);
  if(id==='airis'&&$('airis_v')) $('airis_v').textContent=String(parseInt(v,10)-50);
  if(id==='cwclip'&&$('cwclip_v')) $('cwclip_v').textContent=String(95+parseInt(v,10));
  if(id==='cchr'&&$('cchr_v')){
    const s=Math.max(-3,Math.min(3,parseInt(v,10)||0));
    $('cchr_v').textContent=(s>0?'+':'')+s;
  }
  if(id==='sync'&&$('sync_v')){
    const lo=parseInt(el.min,10)||1;
    const hi=parseInt(el.max,10)||0x137;
    const n=Math.max(lo,Math.min(hi,parseInt(v,10)||lo));
    const hex=n.toString(16).toUpperCase().padStart(3,'0');
    const fLo=parseFloat(el.dataset.flo)||0;
    const fHi=parseFloat(el.dataset.fhi)||0;
    const u=$('sync_u');
    if(fLo>0&&fHi>fLo&&hi>lo){
      const hz=fLo*Math.pow(fHi/fLo,(n-lo)/(hi-lo));
      if(hz>=1000){
        $('sync_v').textContent=(hz/1000).toFixed(2);
        if(u) u.textContent='kHz';
      }else{
        $('sync_v').textContent=hz.toFixed(hz>=100?1:2);
        if(u) u.textContent='Hz';
      }
      el.title='OMS '+hex+' · '+fLo+'Hz…'+(fHi>=1000?(fHi/1000)+'kHz':fHi+'Hz');
    }else{
      $('sync_v').textContent=hex;
      if(u) u.textContent='';
    }
  }
  if((id==='crg'||id==='cbg'||id==='crp'||id==='cbp'||id==='ctped')&&$(id+'_v')) $(id+'_v').textContent=v;
  if(id.indexOf('cmx_')===0&&$(id+'_v')) $(id+'_v').textContent=String(parseInt(v,10)-31);
}
function onSlideInput(el){
  updateSlideLabel(el);
  if(el.id==='rate') return; /* persist on change */
  if(!el.dataset.send) return;
  clearTimeout(_slideDebounce.get(el));
  _slideDebounce.set(el,setTimeout(()=>sendFromEl(el),120));
}
async function saveRate(el){
  window._rateLocal=true;
  const d=await api('PUT','/api/motion/rate',{rate:Math.max(1,Math.min(100,intOf(el.value,60)))},{label:'rate'});
  if(!d.ok) window._rateLocal=false;
}
document.body.addEventListener('change',e=>{
  const el=e.target.closest('[data-send]');
  if(!el) return;
  if(el.matches('input[type=number]')) return;
  if(el.matches('input[type=range]')){
    if(el.id==='rate'){ saveRate(el); return; }
    /* range уже ушёл с debounce на input; на change — догон без дубля если тот же */
    clearTimeout(_slideDebounce.get(el));
    sendFromEl(el);
    return;
  }
  sendFromEl(el);
  /* ciris/shut/awc/cgain_mode: updateCamDeps({fetchNew}) после успешной записи — в camSet() */
});
document.body.addEventListener('input',e=>{
  const el=e.target;
  if(el.matches('input[type=range]')){
    if(el.id==='rate') window._rateLocal=true;
    onSlideInput(el);
    return;
  }
  if(el.matches('input[type=number][data-send]')) sendFromEl(el);
});
['cgain','cmiris','cpeak','airis','cwclip','crg','cbg','crp','cbp','ctped','cchr','rate','sync',
 'cmx_rg','cmx_rb','cmx_gr','cmx_gb','cmx_br','cmx_bg'].forEach(id=>{
  const el=$(id); if(el) updateSlideLabel(el);
});
/** Маленький сброс ползунков Camera → HTML default / data-def. */
function camSlideDefault(el){
  if(!el) return;
  if(el.dataset.def!=null && el.dataset.def!=='') return el.dataset.def;
  return el.defaultValue;
}
function resetCamSlide(el){
  if(!el||el.disabled) return;
  const def=camSlideDefault(el);
  if(def==null||def==='') return;
  el.value=String(def);
  updateSlideLabel(el);
  if(el.dataset.send) sendFromEl(el);
}
function initCamSlideResets(){
  const root=$('cam'); if(!root) return;
  root.querySelectorAll('input[type="range"]').forEach(el=>{
    if(el.closest('.slide-rst')||el.dataset.noReset!=null) return;
    const host=el.closest('.slide')||el.closest('.field-ctrl')||el.parentElement;
    if(!host||host.querySelector(':scope > .slide-rst[data-for="'+el.id+'"]')) return;
    if(!el.parentElement?.classList.contains('slide-val') && !host.querySelector(':scope > .slide-val')){
      /* legacy: b[.unit] без обёртки — собрать в .slide-val для ровной сетки */
      const b=host.querySelector(':scope > b');
      if(b){
        const wrap=document.createElement('span');
        wrap.className='slide-val';
        const unit=b.nextElementSibling;
        host.insertBefore(wrap,b);
        wrap.appendChild(b);
        if(unit&&unit.classList&&unit.classList.contains('unit')) wrap.appendChild(unit);
      }
    }
    const btn=document.createElement('button');
    btn.type='button';
    btn.className='slide-rst';
    btn.dataset.for=el.id||'';
    btn.title='Сброс';
    btn.setAttribute('aria-label','Сброс');
    btn.textContent='\u21BA'; /* ↺ */
    btn.addEventListener('click',e=>{
      e.preventDefault();
      e.stopPropagation();
      resetCamSlide(el);
    });
    host.appendChild(btn);
  });
}
initCamSlideResets();
updateExposureUi();
setOsdUi(false);

const PresetUI=(()=>{
  const BANKS=10, SLOTS=10, MAX_PRESET=99;
  const OCC_KEY='esp_cam_preset_occ';
  /** Pan/Tilt/Zoom: UI сразу; состояние подтверждается снимком ESP. Focus — нет. */
  const CLEAR_LATEST_HOLD={
    pan_left:1, pan_right:1, tilt_up:1, tilt_down:1, zoom_tele:1, zoom_wide:1
  };
  let bank=0, mode='recall', selected=1;
  /** Подсветка последней команды по presets.active с контроллера. */
  let latest=0;
  /** Номер последнего Latest (помнит ESP), даже после сброса active. */
  let remembered=0;
  /** Пока выполняется Recall, tick не меняет индикатор выбранного пресета. */
  let recallPending=0;
  const occ=new Array(100).fill(false);
  const banksEl=$('prbanks'), padEl=$('prquick'), info=$('prinfo');
  function absNum(slot){ return bank*SLOTS + slot + 1; }
  function armed(){ return mode==='save'||mode==='delete'; }
  function saveOcc(){
    try{
      const bits=[];
      for(let i=0;i<MAX_PRESET;i++) if(occ[i]) bits.push(i+1);
      localStorage.setItem(OCC_KEY, JSON.stringify(bits));
    }catch(e){}
  }
  function loadOcc(){
    try{
      const raw=localStorage.getItem(OCC_KEY);
      if(!raw) return;
      const list=JSON.parse(raw);
      if(!Array.isArray(list)) return;
      occ.fill(false);
      list.forEach(n=>{ n=Number(n); if(n>=1&&n<=MAX_PRESET) occ[n-1]=true; });
    }catch(e){}
  }
  function syncInfo(){
    if(recallPending>=1){
      $('pr').value=String(recallPending);
      info.textContent='P'+String(recallPending).padStart(2,'0')+' · Recall… · bank '+(bank+1);
      return;
    }
    $('pr').value=String(selected);
    const m=mode==='recall'?'Recall':(mode==='save'?'Store…':'Delete…');
    let lat='';
    if(latest>=1) lat=' · Latest P'+String(latest).padStart(2,'0');
    else if(remembered>=1) lat=' · was P'+String(remembered).padStart(2,'0');
    info.textContent='P'+String(selected).padStart(2,'0')+' · '+m+' · bank '+(bank+1)+lat;
  }
  function paintPad(){
    padEl.querySelectorAll('button').forEach((b,i)=>{
      const n=absNum(i);
      b.hidden=n>MAX_PRESET;
      b.dataset.n=String(n);
      b.textContent=String(n).padStart(2,'0');
      const pending=recallPending>0&&n===recallPending;
      b.classList.toggle('sel', n===selected&&!pending);
      b.classList.toggle('occ', n<=MAX_PRESET && !!occ[n-1] && n!==latest && !pending);
      const litLatest=recallPending?0:latest;
      b.classList.toggle('latest', n===litLatest);
      b.classList.toggle('recall-pending', pending);
    });
    padEl.classList.toggle('await-slot', armed());
    banksEl.querySelectorAll('button').forEach((b,i)=>b.classList.toggle('active', i===bank));
    document.querySelectorAll('#prmodes [data-pr-mode]').forEach(b=>{
      const m=b.dataset.prMode;
      b.classList.toggle('armed', mode===m);
      b.classList.toggle('idle', mode!==m);
    });
    syncInfo();
  }
  function setBank(b){ bank=Math.max(0,Math.min(BANKS-1,b)); paintPad(); }
  function setMode(m){
    if(m!=='save'&&m!=='delete'){ mode='recall'; paintPad(); return; }
    mode=(mode===m)?'recall':m; /* повтор = сброс в Recall */
    paintPad();
  }
  function clearArm(){ if(armed()){ mode='recall'; paintPad(); } }
  function clearLatest(){
    if(!latest) return;
    latest=0;
    paintPad();
  }
  function onHoldMove(cmd){
    if(CLEAR_LATEST_HOLD[cmd]) clearLatest();
  }
  /** Зеркало RAM контроллера: presets.latest (число|null) + presets.active. */
  function syncFromCtrl(number,active){
    if(recallPending) return;
    let n=Number(number);
    if(number!==null&&number!==undefined&&n>=1&&n<=MAX_PRESET) remembered=n;
    else if(number===null) remembered=0;
    if(active===true && remembered>=1){
      markLatest(remembered, false);
    }else if(!recallPending){
      clearLatest();
    }
  }
  async function askDelete(msg){
    if(window.IptvConfirm && typeof IptvConfirm.ask==='function')
      return IptvConfirm.ask(msg, 'Удалить');
    return window.confirm(msg);
  }
  /** GET /api/presets/latest (#S) → latest/active; occ не трогаем. */
  async function refreshLatest(loud){
    const d=await api('GET','/api/presets/latest',null,{label:'latest',quiet:!loud});
    if(d&&d.ok) syncFromCtrl(d.data.number,d.data.active);
    return d;
  }
  /** GET /api/presets → occ map; quiet по умолчанию (arg true). */
  async function refreshOccupied(quiet){
    const d=await api('GET','/api/presets',null,{label:'presets',quiet:quiet!==false});
    if(d&&d.ok) applyMap(d.data.occupied);
    return d;
  }
  async function runSlot(n){
    if(n<1||n>MAX_PRESET) return;
    if(mode==='recall'){
      recallPending=n;
      clearLatest();
      paintPad();
      try{
        const d=await api('POST','/api/presets/{preset}/recall',null,{path:{preset:n},label:'preset recall',quiet:true});
        if(d&&d.ok){
          selected=n;
          noteShow('preset recall sent · P'+String(n).padStart(2,'0'),'ok');
        }else if(d&&!d.ok){
          report('preset recall',d);
        }
        return d;
      }finally{
        recallPending=0;
        paintPad();
      }
    }
    selected=n; $('pr').value=String(n);
    paintPad();
    if(mode==='save'){
      const d=await api('PUT','/api/presets/{preset}',null,{path:{preset:n},label:'preset store'});
      if(d&&d.ok){ occ[n-1]=true; markLatest(n); saveOcc(); }
      mode='recall';
      paintPad();
      return d;
    }
    if(mode==='delete'){
      if(!(await askDelete('Удалить пресет P'+String(n).padStart(2,'0')+'?'))){
        mode='recall'; paintPad(); return;
      }
      const d=await api('DELETE','/api/presets/{preset}',null,{path:{preset:n},label:'preset delete'});
      if(d&&d.ok){
        occ[n-1]=false;
        if(latest===n) latest=0;
        if(remembered===n) remembered=0;
        saveOcc();
      }
      mode='recall';
      paintPad();
      return d;
    }
  }
  function applyMap(list){
    occ.fill(false);
    (list||[]).forEach(n=>{ if(n>=1&&n<=MAX_PRESET) occ[n-1]=true; });
    saveOcc();
    paintPad();
  }
  for(let i=0;i<BANKS;i++){
    const b=document.createElement('button');
    b.type='button';
    b.textContent=String(i+1);
    const lo=i*SLOTS+1, hi=Math.min(lo+SLOTS-1, MAX_PRESET);
    b.title='Presets '+lo+'–'+hi;
    b.onclick=()=>setBank(i);
    banksEl.appendChild(b);
  }
  for(let i=0;i<SLOTS;i++){
    const b=document.createElement('button');
    b.type='button';
    b.onclick=()=>runSlot(absNum(i));
    padEl.appendChild(b);
  }
  document.querySelectorAll('#prmodes [data-pr-mode]').forEach(b=>{
    b.onclick=()=>setMode(b.dataset.prMode);
  });
  /* сброс залипания: пустое место (не Store/Delete и не номер пресета) */
  document.addEventListener('pointerdown',e=>{
    if(!armed()) return;
    const t=e.target;
    if(!t||!t.closest) return;
    if(t.closest('#prquick')) return;
    if(t.closest('#prmodes [data-pr-mode]')) return;
    clearArm();
  }, true);
  function markLatest(n, switchBank){
    n=Number(n);
    if(!(n>=1&&n<=MAX_PRESET)){ latest=0; paintPad(); return; }
    latest=n;
    remembered=n;
    selected=n;
    if(switchBank!==false){
      const b=Math.floor((n-1)/SLOTS);
      if(b!==bank) bank=Math.max(0,Math.min(BANKS-1,b));
    }
    paintPad();
  }
  /* occ — только Map #PE, store/delete; не грузим localStorage. */
  paintPad();
  const pui={applyMap, paintPad, clearArm, markLatest, clearLatest, onHoldMove, refreshLatest, refreshOccupied, syncFromCtrl, rev:'20251203-post409'};
  window.PresetUI=pui;
  return pui;
})();
function applyInvertUi(o){
  if(!o) return;
  if(typeof o.pan==='boolean') $('inv_pan').checked=o.pan;
  if(typeof o.tilt==='boolean') $('inv_tilt').checked=o.tilt;
  if(typeof o.zoom==='boolean') $('inv_zoom').checked=o.zoom;
  if(typeof o.focus==='boolean') $('inv_focus').checked=o.focus;
}
/** data-cap — контрактные имена из status.head.capabilities / status.camera.capabilities. */
function applyCaps(headCaps,camCaps){
  const caps=Object.assign({}, headCaps, camCaps);
  window._caps=caps;
  document.querySelectorAll('[data-cap]').forEach(el=>{
    const key=el.getAttribute('data-cap');
    if(caps[key]===undefined){ el.classList.remove('cap-off'); return; }
    el.classList.toggle('cap-off', !caps[key]);
  });
  /* Limit arm: toggle или явная установка (limit_set) */
  const lim=$('limit_arm');
  if(lim && caps.limit_toggle===false && caps.limit_set){
    lim.classList.remove('cap-off');
  }
  updateCamDeps();
}
function applyModels(head,cam){
  if(head.model && $('ptmodel')) $('ptmodel').value=head.model;
  if(cam.model && $('cammodel')) $('cammodel').value=cam.model;
  if(head.name||cam.name){
    const t=(head.name||'')+(cam.name?(' · '+cam.name):'');
    if(t){ $('title').textContent=t; document.title=t; }
  }
  updatePairHint();
  applyOsdLabels();
  if(cam.model && cam.model!==window._rangesCamId) loadCamCatalog();
}
/** Заполнить select/range из GET /api/camera/catalog (parameters{name:{kind,...}}). */
function fillCamRanges(params){
  if(!params) return;
  Object.keys(params).forEach(key=>{
    const spec=params[key];
    const el=document.querySelector('[data-range="'+key+'"]');
    if(!el||!spec) return;
    if(spec.kind==='choices' && el.tagName==='SELECT'){
      const cur=el.value;
      el.innerHTML='';
      (spec.choices||[]).forEach(it=>{
        const o=document.createElement('option');
        o.value=it.value; o.textContent=it.label!==undefined?it.label:it.value;
        el.appendChild(o);
      });
      if(key==='shutter'){
        const syn=(spec.choices||[]).find(it=>String(it.label||'').toLowerCase()==='synchro');
        window._shutSynchroV=syn?String(syn.value):'';
      }
      if(cur!==''&&cur!=null&&[...el.options].some(o=>o.value===cur)) el.value=cur;
    }else if(spec.kind==='hex_range' && el.type==='range'){
      el.min=String(spec.minimum); el.max=String(spec.maximum);
      const v=parseInt(el.value,10);
      if(isNaN(v)||v<spec.minimum||v>spec.maximum) el.value=String(spec.minimum);
      if(key==='synchro'){
        /* ConvertibleProtocol OMS endpoints (E/50Hz preferred for *E models). */
        const cam=(window._rangesCamId||'').toLowerCase();
        const hz={
          e650:[50.24,15630], e600:[50.24,15630],
          he870:[50.99,1478],
          he130:[50.15,535.71], he120:[50.19,537.13],
          he60:[50.16,542.42], he50:[50.16,542.42],
          ue150:[50.00,570.12]
        }[cam]||[50.24,15630];
        el.dataset.flo=String(hz[0]); el.dataset.fhi=String(hz[1]);
      }
      el.title='OMS '+Number(spec.minimum).toString(16).toUpperCase().padStart(spec.digits||3,'0')
        +'…'+Number(spec.maximum).toString(16).toUpperCase().padStart(spec.digits||3,'0');
      updateSlideLabel(el);
    }
  });
}
async function loadCamCatalog(){
  if(window._catalogBusy) return;
  window._catalogBusy=true;
  try{
    const d=await api('GET','/api/camera/catalog',null,{label:'camera catalog',quietOk:true});
    if(!d.ok||!d.data) return;
    window._rangesCamId=d.data.camera||'';
    window._menuDeps=Array.isArray(d.data.dependencies)?d.data.dependencies:[];
    fillCamRanges(d.data.parameters);
    updateCamDeps(); /* seed _depGates по таблице */
    loadOsdCatalog();
  }finally{ window._catalogBusy=false; }
}
const PAIR={ph350:'e650',ph360:'e650',ph650:'e650',ph405:'e650',he130:'he130',he870:'he870',ue150:'ue150'};
function updatePairHint(){
  const h=$('pairhint'); if(!h) return;
  const pt=$('ptmodel')&&$('ptmodel').value, cam=$('cammodel')&&$('cammodel').value;
  if(!pt||!cam){ h.textContent=''; return; }
  const sug=PAIR[pt];
  if(sug && sug!==cam) h.textContent='⚠ Обычно с '+pt+' ставят cam='+sug;
  else if((pt==='he130'||pt==='he870'||pt==='ue150') && cam===pt) h.textContent='✓ Пара PTZ + camera совпадает';
  else if(pt.indexOf('ph')===0 && (cam==='e650'||cam==='e600')) h.textContent='✓ Головка PH + студийная камера';
  else h.textContent='';
}
['ptmodel','cammodel'].forEach(id=>{
  const el=$(id); if(!el) return;
  el.addEventListener('change',()=>{
    if(id==='ptmodel' && PAIR[el.value]) $('cammodel').value=PAIR[el.value];
    updatePairHint();
  });
});
async function saveInvert(){
  window._invLocal=true;
  const d=await api('PATCH','/api/installation/axes',{
    pan:$('inv_pan').checked,
    tilt:$('inv_tilt').checked,
    zoom:$('inv_zoom').checked,
    focus:$('inv_focus').checked
  },{label:'axis invert'});
  if(d&&d.ok) applyInvertUi(d.data);
  else window._invLocal=false;
}
['inv_pan','inv_tilt','inv_zoom','inv_focus'].forEach(id=>{
  $(id).addEventListener('change',()=>saveInvert());
});
let _tickBusy=false;
/** Отрисовка GET /api/status (контрактные поля, без промежуточного маппинга). */
function renderStatus(s){
  const net=s.network, head=s.head, cam=s.camera, mo=s.motion;
  const power=head.power||{};
  const pcode=power.code==null?'—':power.code;
  const pwr=power.label||power.state||'?';
  const link=!!net.link;
  const ptOk=!!head.alive;
  const camOk=!!cam.alive;
  const camTx=!!cam.transmitter;
  if(window.AUTH) AUTH.noteSession(s.session);
  if($('link')) $('link').textContent=link?'up':'down';
  if($('badge-eth')){
    $('badge-eth').textContent='ETH '+(link?'up':'down');
    $('badge-eth').className='badge '+(link?'on':'off');
  }
  if($('badge-pt')){
    const headOk=!!head.powered;
    $('badge-pt').textContent=ptOk?(headOk?('PT '+pwr):('PT '+pwr+' · off')):'PT dead';
    $('badge-pt').className='badge '+(ptOk?(headOk?'on':'warn'):'off');
  }
  if($('badge-cam')){
    let camTxt='Cam —';
    let camCls='badge muted';
    if(!ptOk){camTxt='Cam ?';camCls='badge muted';}
    else if(!camTx){camTxt='Cam off path';camCls='badge muted';}
    else if(camOk){camTxt='Cam '+(cam.identifier||'ok');camCls='badge on';}
    else{camTxt='Cam missing';camCls='badge '+(cam.fail_count>0?'off':'warn');}
    $('badge-cam').textContent=camTxt;
    $('badge-cam').className=camCls;
  }
  if($('linkmini')){
    $('linkmini').textContent=net.address||'';
    $('linkmini').title='ETH '+(link?'up':'down')
      +' · PT '+(ptOk?('alive p'+pcode+' '+pwr):'DEAD')
      +' · Cam '+(camOk?(cam.identifier||'ok'):(camTx?'missing':'n/a'));
  }
  if($('ip')){ $('ip').textContent=net.address;$('mask').textContent=net.mask;$('gw').textContent=net.gateway;$('mac').textContent=net.mac; }
  if($('net_ip') && document.activeElement!==$('net_ip') && !window._netLocal){
    $('net_ip').value=net.address||'';
    if($('net_mask')) $('net_mask').value=net.mask||'';
    if($('net_gw')) $('net_gw').value=net.gateway||'';
  }
  if($('ptm')){ $('ptm').textContent=head.name;$('camm').textContent=cam.name||'—'; }
  if($('ptlink')){
    const hasErr=head.error_code!=null&&head.error_code!==255;
    const err=hasErr?(' · err 0x'+Number(head.error_code).toString(16)):'';
    const optics=head.optics_alive===true?' · GZ ok':(' · GZ —'+(head.optics_fail_count?('×'+head.optics_fail_count):''));
    $('ptlink').textContent=ptOk
      ?('alive · p'+pcode+' ('+pwr+')'+optics+(head.powered?'':' · head off')+err)
      :('DEAD · fails '+(head.fail_count||0));
    $('ptlink').style.color=ptOk?(head.powered?(hasErr&&head.error_code!==0?'var(--warn)':'var(--ok)'):'var(--warn)'):'var(--bad)';
  }
  if($('camlink')){
    if(!ptOk) $('camlink').textContent='— (PT dead)';
    else if(!camTx) $('camlink').textContent='CamTX off (p'+pcode+')';
    else if(camOk) $('camlink').textContent='alive · QID '+(cam.identifier||'?');
    else $('camlink').textContent='no reply · fails '+(cam.fail_count||0);
    $('camlink').style.color=camOk?'var(--ok)':(camTx?'var(--bad)':'');
  }
  $('rateinfo').textContent=mo.rate;
  $('up').textContent=s.uptime_seconds+' s';
  /* не перетирать слайдер, пока пользователь крутит / уже задал локально */
  if(mo.rate && !window._rateLocal && document.activeElement!==$('rate')){
    $('rate').value=mo.rate; $('spd').textContent=mo.rate;
  }
  if(!window._invLocal) applyInvertUi(mo.orientation);
  if(document.activeElement!==$('ptmodel') && document.activeElement!==$('cammodel'))
    applyModels(head,cam);
  applyCaps(head.capabilities,cam.capabilities);
  applyLimits(s.limits);
  applyMotionState(mo);
  if(window.PresetUI&&PresetUI.syncFromCtrl) PresetUI.syncFromCtrl(s.presets.latest,s.presets.active);
}
async function tick(){
  if(document.body.classList.contains('login') || _tickBusy) return;
  /* grace только глушит открытие gate на 401 — бейджи всё равно обновляем */
  _tickBusy=true;
  const mark=window.AUTH?AUTH.mark():0;
  try{
    /* Был жест с прошлого tick (или держим стрелку) → X-Esp-Active, сервер сдвигает idle. */
    const active=window.AUTH&&typeof AUTH.isActive==='function'&&AUTH.isActive();
    const seq=window.AUTH?AUTH._activeSeq:0;
    const env=await api('GET','/api/status',null,{quiet:true,headers:active?{'X-Esp-Active':'1'}:null});
    if(window.AUTH&&AUTH.stale(mark)) return;
    if(env.ok && active && window.AUTH && typeof AUTH.ackActive==='function') AUTH.ackActive(seq);
    if(!env.ok){
      if(env._http!==401) noteShow('status · '+errText(env),'err');
      return;
    }
    renderStatus(env.data);
  }catch(e){ noteShow('status · '+errText(errEnv('internal',String(e&&e.message||e))),'err'); }
  finally{ _tickBusy=false; }
}
if($('cam_read_params')) $('cam_read_params').onclick=()=>loadCamParams(false);
function clampOctet(s){
  s=String(s||'').replace(/\D/g,'').slice(0,3);
  if(!s) return '';
  while(s.length && parseInt(s,10)>255) s=s.slice(0,-1);
  return s;
}
/** Собрать IP: схлопывает «...», без авто-точки (точку даём только по действию). */
function normalizeIpv4(raw){
  let v=String(raw||'').replace(/[^\d.]/g,'').replace(/\.+/g,'.');
  if(v.startsWith('.')) v=v.slice(1);
  const wantTrail=v.endsWith('.') && v.length>0;
  if(wantTrail) v=v.replace(/\.+$/,'');
  const parts=[];
  for(const seg of (v?v.split('.'):[])){
    if(parts.length>=4) break;
    if(!seg) continue;
    let s=seg.replace(/\D/g,'');
    while(s.length && parts.length<4){
      let chunk=s.slice(0,Math.min(3,s.length));
      while(chunk.length>1 && parseInt(chunk,10)>255) chunk=chunk.slice(0,-1);
      if(!chunk || parseInt(chunk,10)>255){ s=s.slice(1); continue; }
      if(chunk.length===3 && s.length>3 && parts.length<3){
        parts.push(chunk);
        s=s.slice(3);
        continue;
      }
      parts.push(chunk);
      s=s.slice(chunk.length);
    }
  }
  let out=parts.join('.');
  if(wantTrail && parts.length>0 && parts.length<4) out+='.';
  return out.slice(0,15);
}
function ipv4Parts(v){
  const bare=normalizeIpv4(v).replace(/\.$/,'');
  return bare?bare.split('.'):[];
}
function isIpv4(s){
  const p=String(s||'').split('.');
  if(p.length!==4) return false;
  return p.every(x=>/^\d{1,3}$/.test(x)&&+x>=0&&+x<=255);
}
function setIpv4Value(el, v){
  el.value=v.slice(0,15);
  try{ el.setSelectionRange(el.value.length, el.value.length); }catch(e){}
}
function ipv4AddDot(el){
  const bare=normalizeIpv4(el.value).replace(/\.$/,'');
  const parts=bare?bare.split('.'):[];
  if(parts.length===0 || parts.length>=4){ setIpv4Value(el, bare); return; }
  setIpv4Value(el, bare+'.');
}
['net_ip','net_mask','net_gw'].forEach(id=>{
  const el=$(id); if(!el) return;
  el.addEventListener('keydown',e=>{
    window._netLocal=true;
    if(e.key==='Backspace'){
      const v=el.value;
      const a=el.selectionStart|0, b=el.selectionEnd|0;
      if(a===b && a>0 && v[a-1]==='.'){
        e.preventDefault();
        setIpv4Value(el, normalizeIpv4(v.slice(0,a-1)+v.slice(b))); /* без хвостовой точки */
        return;
      }
      return; /* обычный backspace — digit; input нормализует */
    }
    if(e.key==='.' || e.key==='Decimal'){
      e.preventDefault();
      ipv4AddDot(el);
      return;
    }
    if(e.key==='Tab' && !e.shiftKey){
      const parts=ipv4Parts(el.value);
      if(parts.length>0 && parts.length<4){
        e.preventDefault();
        ipv4AddDot(el);
        return;
      }
      /* 4 октета — уходим на следующее поле */
      return;
    }
    if(/^\d$/.test(e.key) && !e.ctrlKey && !e.metaKey && !e.altKey){
      e.preventDefault();
      const a=el.selectionStart|0, b=el.selectionEnd|0;
      let v=el.value.slice(0,a)+e.key+el.value.slice(b);
      v=normalizeIpv4(v).replace(/\.$/,'');
      const parts=v?v.split('.'):[];
      if(parts.length>0 && parts.length<4 && parts[parts.length-1].length===3) v+='.';
      setIpv4Value(el, v);
    }
  });
  el.addEventListener('input',()=>{
    window._netLocal=true;
    /* paste / автозаполнение / backspace цифры — только схлопнуть «...» */
    const next=normalizeIpv4(el.value);
    if(el.value!==next) setIpv4Value(el, next);
  });
  el.addEventListener('blur',()=>{
    el.value=normalizeIpv4(el.value).replace(/\.$/,'');
  });
  el.addEventListener('paste',e=>{
    e.preventDefault();
    const t=(e.clipboardData||window.clipboardData).getData('text')||'';
    setIpv4Value(el, normalizeIpv4(t).replace(/\.$/,''));
    window._netLocal=true;
  });
});
if($('net_save')) $('net_save').onclick=async()=>{
  const ip=normalizeIpv4(($('net_ip')&&$('net_ip').value||'').trim()).replace(/\.$/,'');
  const mask=normalizeIpv4(($('net_mask')&&$('net_mask').value||'').trim()).replace(/\.$/,'');
  const gw=normalizeIpv4(($('net_gw')&&$('net_gw').value||'').trim()).replace(/\.$/,'');
  if($('net_ip')) $('net_ip').value=ip;
  if($('net_mask')) $('net_mask').value=mask;
  if($('net_gw')) $('net_gw').value=gw;
  if(!isIpv4(ip)||!isIpv4(mask)||(gw&&!isIpv4(gw))){ paramFail('network','неверный IPv4'); return; }
  const msg='Save network settings?\nIP '+ip+'\nMask '+mask+(gw?('\nGateway '+gw):'')+'\nDevice will reboot.';
  const ok=window.IptvConfirm
    ? await IptvConfirm.ask(msg,'Save & reboot',{cancelPrimary:true})
    : window.confirm(msg);
  if(!ok) return;
  const body={address:ip,mask:mask};
  if(gw) body.gateway=gw;
  const d=await api('PUT','/api/network',body,{label:'network'});
  if(d&&d.ok){
    window._netLocal=false;
    const host=(d.data&&d.data.address)||location.hostname;
    const next=location.protocol+'//'+host+(location.port?(':'+location.port):'')+'/';
    noteShow('network · reboot → '+next,'ok');
    setTimeout(()=>{ try{ location.href=next; }catch(e){} }, 1500);
  }
};
/* tick/catalog — после успешного входа (auth.js → AUTH.enterApp) */
