/** Раскладка OSD: studio (E650) ≠ HE — одни и те же Dxx, разная роль. */
function osdCamId(){
  return (window._rangesCamId||($('cammodel')&&$('cammodel').value)||'').toLowerCase();
}
function osdIsStudio(id){
  id=id||osdCamId();
  return id==='e650'||id==='e600'||id==='e800'||id.indexOf('e6')===0;
}
function osdSetBtn(el, cmd, label, title, show){
  if(!el) return;
  el.hidden=show===false;
  if(cmd) el.dataset.cmd=cmd;
  if(label!=null) el.textContent=label;
  if(title!=null) el.title=title;
}
function applyOsdLabels(){
  const nav=$('osd_nav'); if(!nav) return;
  const id=osdCamId();
  const studio=osdIsStudio(id);
  nav.dataset.osdLayout=studio?'studio':'he';

  const up=$('osd_up'), down=$('osd_down'), mid=$('osd_mid');
  const yes=$('osd_yes'), no=$('osd_no'), menu=$('osd_menu');
  const left=$('osd_left'), right=$('osd_right'), hint=$('osd_hint');

  if(studio){
    /* E650: Item↓ = ITEM(DIT); NO / YES(Enter) = значение. Item↑ = Menu (DPG): в REST ключа нет — скрыт. */
    osdSetBtn(up, 'menu_sw', 'Item ↑', 'DPG · Menu (Item Up)', false);
    osdSetBtn(down, 'item_sw', 'Item ↓', 'DIT · следующая строка (Item Down)', true);
    osdSetBtn(no, 'no_sw', 'NO −', 'DDW · − значение', true);
    osdSetBtn(yes, 'yes_sw', 'YES (Enter)', 'DUP · + значение / Enter', true);
    osdSetBtn(menu, null, null, null, false);
    osdSetBtn(mid, null, null, null, false);
    if(hint) hint.textContent='E650: Item↓=строки · NO / YES(Enter)=значение';
  }else{
    /* HE/UE: ↑↓ строки; Enter=DIT; Menu=DPG; ←→ только HE130 (cap) */
    osdSetBtn(up, 'yes_sw', '▲ Up', 'DUP · вверх по меню', true);
    osdSetBtn(down, 'no_sw', '▼ Down', 'DDW · вниз по меню', true);
    osdSetBtn(mid, 'item_sw', 'Enter', 'DIT · вход / выбор', true);
    osdSetBtn(menu, 'menu_sw', 'Menu', 'DPG · выход', false); /* ключа Menu в REST нет */
    osdSetBtn(yes, null, null, null, false);
    osdSetBtn(no, null, null, null, false);
    if(left){ left.textContent='←'; left.title='DLT · влево'; }
    if(right){ right.textContent='→'; right.title='DRT · вправо'; }
    if(hint){
      hint.textContent=(id==='he130')
        ?'HE130: ↑↓ строки · ←→ · Enter'
        :'PTZ: ↑↓ строки · Enter';
    }
  }
}
function setOsdUi(on){
  window._osdOn=!!on;
  const nav=$('osd_nav');
  if(nav) nav.hidden=!on;
  if($('osd_on')) $('osd_on').classList.toggle('is-on', !!on);
  if($('osd_off')) $('osd_off').classList.toggle('is-on', !on);
  applyOsdLabels();
}
/** Токен записи: choices — value варианта, linear — 2-значный hex кода (bias не применяется). */
function osdWire(row){
  const el=row.querySelector('[data-osd-val]');
  if(!el) return null;
  if(el.tagName==='SELECT') return el.value;
  const n=parseInt(el.value,10);
  if(isNaN(n)) return null;
  return n.toString(16).toUpperCase().padStart(2,'0');
}
function osdShowLab(row){
  const p=row._param;
  const lab=row.querySelector('.osd-lab');
  const el=row.querySelector('[data-osd-val]');
  if(!p||!lab||!el) return;
  if(p.kind==='choices'){
    const it=(p.choices||[]).find(x=>x.value===el.value);
    lab.textContent=it?it.label:el.value;
    return;
  }
  const code=parseInt(el.value,10)||0;
  if(p.low_label||p.high_label){
    lab.textContent=code.toString(16).toUpperCase().padStart(2,'0');
    return;
  }
  const n=code+(p.bias||0);
  lab.textContent=String(n)+(p.unit||'');
}
/** Результат GET/PUT /api/camera/osd/{name}: data.value — токен каталога. */
function osdPaintRow(d,row){
  const res=row.querySelector('.osd-res');
  const token=(d&&d.ok&&d.data&&d.data.value!==undefined)?String(d.data.value):null;
  if(token!==null){
    const el=row.querySelector('[data-osd-val]');
    row._apply=true;
    if(el&&el.tagName==='SELECT'){
      const o=[...el.options].find(x=>x.value.toUpperCase()===token.toUpperCase());
      if(o) el.value=o.value;
      else if(res) res.dataset.outside=token;
    }else if(el){
      const n=parseInt(token,16);
      if(n>=parseInt(el.min,10)&&n<=parseInt(el.max,10)) el.value=String(n);
      else if(res) res.dataset.outside=token;
    }
    row._apply=false;
    osdShowLab(row);
  }
  const bits=[];
  if(token!==null) bits.push(token);
  if(res&&res.dataset.outside) bits.push('вне шкалы '+res.dataset.outside);
  if(d&&!d.ok) bits.push(errText(d));
  if(res){
    delete res.dataset.outside;
    res.textContent=(d&&d.ok?'ok':'err')+' · '+(bits.join(' · ')||'—');
    res.classList.toggle('osd-ok', !!(d&&d.ok));
    res.classList.toggle('osd-bad', !!(d&&!d.ok));
  }
}
async function osdExchange(row, kind){
  const name=row.dataset.key;
  let d;
  if(kind==='set'){
    const data=osdWire(row);
    if(data==null||data==='') return paramFail('osd '+name,'нет значения');
    d=await api('PUT','/api/camera/osd/{name}',{value:data},{path:{name:name},label:'osd '+name,quiet:true});
  }else{
    d=await api('GET','/api/camera/osd/{name}',null,{path:{name:name},label:'osd '+name,quiet:true});
  }
  osdPaintRow(d,row);
  return d;
}
function osdFillPick(items){
  const pick=$('osd_pick');
  if(!pick) return;
  const prev=pick.value;
  pick.innerHTML='';
  let group='';
  let og=null;
  items.forEach((p)=>{
    if(p.group!==group){
      group=p.group;
      og=document.createElement('optgroup');
      og.label=group||'Other';
      pick.appendChild(og);
    }
    const o=document.createElement('option');
    o.value=p.name;
    o.textContent=p.title;
    (og||pick).appendChild(o);
  });
  if(prev && [...pick.options].some(o=>o.value===prev)) pick.value=prev;
  else if(pick.options.length) pick.selectedIndex=0;
}
function osdJumpTo(key){
  const list=$('osd_list');
  if(!list||!key) return;
  const row=list.querySelector('.osd-row[data-key="'+key+'"]');
  if(!row) return;
  row.scrollIntoView({block:'nearest', behavior:'smooth'});
  row.classList.add('osd-flash');
  clearTimeout(row._flashT);
  row._flashT=setTimeout(()=>row.classList.remove('osd-flash'),900);
}
function osdEsc(s){
  return String(s).replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;').replace(/"/g,'&quot;');
}
/** items — GET /api/camera/osd/catalog: {name,group,title,note?,kind,minimum/maximum/bias/unit | choices[{value,label}]}. */
function osdBuild(items){
  const list=$('osd_list');
  if(!list) return;
  window._osdItems=items||[];
  list.innerHTML='';
  let group='';
  items.forEach(p=>{
    if(p.group!==group){
      group=p.group;
      const h=document.createElement('div');
      h.className='osd-grp';
      h.textContent=group;
      list.appendChild(h);
    }
    const row=document.createElement('div');
    row.className='osd-row';
    row.dataset.key=p.name;
    row._param=p;
    let ctrl='';
    if(p.kind==='choices'){
      ctrl='<select data-osd-val>'+(p.choices||[]).map(it=>'<option value="'+osdEsc(it.value)+'">'+osdEsc(it.label)+'</option>').join('')+'</select>';
    }else{
      const lo=(p.low_label||p.high_label)?(' title="'+osdEsc(p.low_label||'')+' … '+osdEsc(p.high_label||'')+'"'):'';
      ctrl='<input type="range" data-osd-val min="'+p.minimum+'" max="'+p.maximum+'" value="'+p.minimum+'"'+lo+'>';
    }
    row.innerHTML=
      '<div class="osd-head"><span class="osd-name">'+osdEsc(p.title)+'</span>'+
      '<button type="button" data-osd="get">Read</button></div>'+
      '<div class="osd-ctl">'+ctrl+'<b class="osd-lab"></b></div>'+
      (p.note?'<p class="osd-note">'+osdEsc(p.note)+'</p>':'')+
      '<p class="osd-res"></p>';
    list.appendChild(row);
    osdShowLab(row);
  });
  osdFillPick(window._osdItems);
}
async function loadOsdCatalog(){
  const list=$('osd_list');
  if(!list) return;
  const d=await api('GET','/api/camera/osd/catalog',null,{label:'osd catalog',quiet:true});
  if(!d||!d.ok||!d.data||!Array.isArray(d.data.items)){
    list.textContent='каталог OSD не пришёл';
    return;
  }
  osdBuild(d.data.items);
}
(function initOsd(){
  const list=$('osd_list');
  if(!list) return;
  window._osdStop=false;
  const pick=$('osd_pick');
  if(pick) pick.addEventListener('change',()=>osdJumpTo(pick.value));
  list.addEventListener('click',e=>{
    const b=e.target.closest('[data-osd]');
    if(!b) return;
    const row=b.closest('.osd-row');
    if(row) osdExchange(row, b.dataset.osd);
  });
  list.addEventListener('change',e=>{
    const el=e.target.closest('select[data-osd-val]');
    if(!el) return;
    const row=el.closest('.osd-row');
    if(!row||row._apply) return;
    osdShowLab(row);
    osdExchange(row,'set');
  });
  list.addEventListener('input',e=>{
    const el=e.target;
    if(!el.matches('input[type=range][data-osd-val]')) return;
    const row=el.closest('.osd-row');
    if(!row||row._apply) return;
    osdShowLab(row);
    clearTimeout(row._t);
    row._t=setTimeout(()=>osdExchange(row,'set'),120);
  });
  if($('osd_read_all')) $('osd_read_all').onclick=async()=>{
    if(window._osdBusy) return;
    window._osdBusy=true;
    window._osdStop=false;
    let finished=false;
    try{
      const rows=list.querySelectorAll('.osd-row');
      for(const row of rows){
        if(window._osdStop) break;
        row.scrollIntoView({block:'nearest'});
        await osdExchange(row,'get');
      }
      finished=!window._osdStop && rows.length>0;
    }finally{
      window._osdBusy=false;
    }
    if(finished) flashGotAll('User Menu');
  };
  if($('osd_read_stop')) $('osd_read_stop').onclick=()=>{ window._osdStop=true; };
})();
