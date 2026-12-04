/** Контроллер удержания движения (POST /api/motion, lease 800 мс на ось).
 *  Без DOM. Зависимости приходят в opts:
 *    request(method, path, body) -> Promise<{ok:boolean,...}>  (не бросает)
 *    getRate() -> 1..100                                    текущая скорость слайдера
 *    onError(res), onIdle()                                  необязательные
 *    setInterval/clearInterval, repeatMs (по умолчанию 250)
 *  Ось держится со знаком: held[axis] = ±1. На проводе уходит ±rate; инверсию делает мост.
 *  Правила:
 *    - сразу при нажатии и затем каждые repeatMs; повтор не стартует, пока идёт запрос;
 *    - отпускание оси: её скорость 0 в следующем запросе; последняя ось -> один stop;
 *    - stop уходит строго после motion-запроса, который был в полёте;
 *    - ошибка motion -> повторы прекращены, один stop. */
(function(root){
  'use strict';
  function createHoldController(opts){
    const request=opts.request;
    const getRate=opts.getRate||(()=>60);
    const repeatMs=opts.repeatMs||250;
    const setIv=opts.setInterval||((f,ms)=>setInterval(f,ms));
    const clearIv=opts.clearInterval||(h=>clearInterval(h));
    const held={};        /* axis -> sign (+1/-1) */
    const released={};    /* axis -> true: в следующем motion уходит 0 */
    let timer=null;
    let inflight=false;
    let dirty=false;      /* состав осей изменился или тик пропущен во время запроса */
    let motionSent=false; /* после последнего stop ушёл хотя бы один motion */
    let stopWanted=false;
    let forceStop=false;
    let active=false;

    function heldCount(){ return Object.keys(held).length; }
    function clearKeys(o){ Object.keys(o).forEach(k=>{ delete o[k]; }); }
    function setActive(on){
      if(on===active) return;
      active=on;
      if(!on && opts.onIdle) opts.onIdle();
    }
    function stopTimer(){
      if(timer!==null){ clearIv(timer); timer=null; }
    }
    function fail(res){
      clearKeys(held);
      clearKeys(released);
      stopTimer();
      stopWanted=true;
      if(opts.onError) opts.onError(res);
    }
    function sendStop(){
      stopWanted=false; forceStop=false; motionSent=false;
      clearKeys(released);
      inflight=true;
      Promise.resolve(request('POST','/api/motion/stop')).then(res=>{
        inflight=false;
        if(!res||!res.ok){
          forceStop=true;
          fail(res);
          setActive(false);
          return;
        }
        pump();
      });
    }
    function sendMotion(){
      const rate=Math.max(1,Math.min(100,parseInt(getRate(),10)||1));
      const body={};
      Object.keys(held).forEach(a=>{ body[a]=held[a]*rate; });
      Object.keys(released).forEach(a=>{ if(!(a in body)) body[a]=0; });
      clearKeys(released);
      dirty=false;
      inflight=true;
      motionSent=true;
      Promise.resolve(request('POST','/api/motion',body)).then(res=>{
        inflight=false;
        if(!res||!res.ok){ fail(res); pump(); return; }
        if(heldCount()===0||dirty) pump();
      });
    }
    function pump(){
      if(inflight) return;
      if(stopWanted&&(motionSent||forceStop)){ sendStop(); return; }
      stopWanted=false;
      if(heldCount()>0){ sendMotion(); return; }
      clearKeys(released);
      setActive(false);
    }
    function tick(){
      if(inflight){ dirty=true; return; }
      if(heldCount()>0) pump();
    }
    return {
      /** Нажата ось; sign=+1/-1. Повторное нажатие той же оси обновляет знак. */
      press(axis, sign){
        setActive(true);
        delete released[axis];
        held[axis]=sign<0?-1:1;
        dirty=true;
        if(timer===null) timer=setIv(tick, repeatMs);
        pump();
      },
      /** Отпущена ось. Неудерживаемая ось игнорируется (идемпотентно). */
      release(axis){
        if(!(axis in held)) return;
        delete held[axis];
        released[axis]=true;
        dirty=true;
        if(heldCount()===0){
          stopTimer();
          stopWanted=true;
        }
        pump();
      },
      /** Отпустить всё (blur, hidden, кнопка Stop). force: stop даже если motion не уходил. */
      releaseAll(force){
        const had=heldCount()>0;
        clearKeys(held);
        stopTimer();
        if(had||motionSent||force){
          stopWanted=true;
          if(force) forceStop=true;
        }
        pump();
      },
      isHeld(axis){ return axis in held; },
      busy(){ return active; }
    };
  }
  const api={createHoldController};
  if(typeof module!=='undefined'&&module.exports) module.exports=api;
  root.HoldController=api;
})(typeof window!=='undefined'?window:globalThis);
