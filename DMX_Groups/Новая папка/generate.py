from pathlib import Path
import json, re
R=Path(__file__).parent; P=R/'pictures/ui'; manifest=[]
# Regenerate only the generated SVG tree.
for old in P.rglob('*.svg'): old.unlink()
C=dict(page='#121212',object='#292929',border='#666666',nav='#1C1C1C',action='#38434A',pressed='#53636D',selected='#A96B23',accent='#FFA629',on='#00EF39',mixed='#FFB52C',danger='#513333',text='#EEEEEE',disabled='#232823',danger_pressed='#704444',selected_pressed='#BD833D',error='#FF5555')
icons={'home':'M3 11 12 3 21 11 M5 10 V21 H10 V14 H14 V21 H19 V10','groups':'M3 7 12 2 21 7 12 12 Z M3 12 12 17 21 12 M3 17 12 22 21 17','channels':'M3 3 H10 V10 H3 Z M14 3 H21 V10 H14 Z M3 14 H10 V21 H3 Z M14 14 H21 V21 H14 Z','folder':'M3 20 V4 H10 L13 7 H21 V20 Z','settings':'M12 2 V5 M12 19 V22 M2 12 H5 M19 12 H22 M5 5 7 7 M17 17 19 19 M5 19 7 17 M17 7 19 5 M12 5 A7 7 0 1 0 12 19 A7 7 0 1 0 12 5 M12 9 A3 3 0 1 0 12 15 A3 3 0 1 0 12 9','lock':'M5 10 H19 V22 H5 Z M8 10 V6 A4 4 0 0 1 16 6 V10','unlock':'M5 10 H19 V22 H5 Z M8 10 V6 A4 4 0 0 1 16 6','back':'M10 4 2 12 10 20 M2 12 H22','left':'M15 4 7 12 15 20','right':'M9 4 17 12 9 20','edit':'M3 21 4 15 17 2 22 7 9 20 Z M14 5 19 10','add':'M12 3 V21 M3 12 H21','delete':'M3 6 H21 M9 6 V3 H15 V6 M6 6 7 21 H17 L18 6 M10 10 V17 M14 10 V17','done':'M3 12 9 18 21 5','cancel':'M4 4 20 20 M20 4 4 20','copy':'M8 8 H21 V21 H8 Z M16 8 V3 H3 V16 H8','load':'M3 20 V4 H10 L13 7 H21 V10 M3 20 7 11 H23 L19 20 Z','save':'M3 3 H18 L21 6 V21 H3 Z M7 3 V10 H17 V3 M7 21 V15 H17 V21','members':'M3 5 5 7 8 3 M11 5 H22 M3 12 5 14 8 10 M11 12 H22 M3 19 5 21 8 17 M11 19 H22','clear':'M3 14 14 3 22 11 12 21 H10 Z M8 9 16 17 M12 21 H22','shift':'M3 11 12 2 21 11 H16 V21 H8 V11 Z','backspace':'M2 12 8 4 H22 V20 H8 Z M12 8 18 16 M18 8 12 16','cursor_right':'M14 4 22 12 14 20 M2 12 H22','show':'M2 12 Q12 -2 22 12 Q12 26 2 12 Z M12 8 A4 4 0 1 0 12 16 A4 4 0 1 0 12 8','hide':'M2 12 Q12 -2 22 12 Q12 26 2 12 Z M3 3 21 21','sd':'M5 2 H15 L21 8 V22 H5 Z M9 3 V8 M13 3 V8 M17 5 V8','on':'M12 2 V11 M7 5 A9 9 0 1 0 17 5','off':'M12 2 V11 M7 5 A9 9 0 1 0 17 5','info':'M12 2 A10 10 0 1 0 12 22 A10 10 0 1 0 12 2 M12 10 V17 M12 6 V7','question':'M12 2 A10 10 0 1 0 12 22 A10 10 0 1 0 12 2 M8 8 Q8 4 12 5 Q19 6 14 11 L12 13 V15 M12 18 V19','warning':'M12 2 23 21 H1 Z M12 8 V14 M12 17 V18','error':'M12 2 A10 10 0 1 0 12 22 A10 10 0 1 0 12 2 M7 7 17 17 M17 7 7 17'}
def icon(n,x,y,size=24,color=None): return f'<g transform="translate({x} {y}) scale({size/24})" fill="none" stroke="{color or C["text"]}" stroke-width="{48/size}" stroke-linecap="round" stroke-linejoin="round"><path d="{icons[n]}"/></g>'
def rect(w,h,bg,stroke=None,sw=1,dash=False): return f'<rect x="{sw/2 if stroke else 0}" y="{sw/2 if stroke else 0}" width="{w-sw if stroke else w}" height="{h-sw if stroke else h}" fill="{C.get(bg,bg)}"'+(f' stroke="{C.get(stroke,stroke)}" stroke-width="{sw}"'+(' stroke-dasharray="7 5"' if dash else '') if stroke else '')+'/>'
def write(path,w,h,body):
 f=P/(path+'.svg'); f.parent.mkdir(parents=True,exist_ok=True); f.write_text(f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}">{body}</svg>'); manifest.append(dict(path=str(f.relative_to(R)),width=w,height=h))

# Only non-native backgrounds; empty cells include a fixed plus.
for s,b in [('normal','object'),('pressed','pressed'),('selected','selected'),('selected_pressed','selected_pressed')]:
 write('object/'+s,196,66,rect(196,66,b,'border'))
for s,b in [('normal','object'),('pressed','pressed')]: write('object/empty_'+s,196,66,rect(196,66,b,'border',2,True)+icon('add',86,21))
for d,w,h in [('tab',198,52),('tab_wide',332,52),('pagination',96,44)]:
 for s in ['normal','pressed','active','active_pressed']:
  write(d+'/'+s,w,h,rect(w,h,'pressed' if 'pressed' in s else 'nav')+(f'<rect y="{h-3}" width="{w}" height="3" fill="{C["accent"]}"/>' if s.startswith('active') else ''))
icons.update(all='M3 5 H21 M3 12 H21 M3 19 H21',selected='M3 5 H21 M6 12 H18 M10 19 H14')
for n in icons:
 if n in ['off','on','info','question','warning','error']: continue
 write('icons/'+n,24,24,icon(n,0,0,24,C['accent'] if n=='unlock' else None))
write('icons/power',24,24,icon('on',0,0,24))
# Distinct dimensions only where the approved layout needs them.
for n in ['groups','channels','folder']: write('icons/64/'+n,64,64,icon(n,0,0,64))
for n in ('folder','home','settings','lock','unlock','back'):
 write('icons/32/'+n,32,32,icon(n,0,0,32))
write('icons/48/lock',48,48,icon('lock',4,4,40))
for n in ['on','mixed','active','error','busy']:
 col=C.get(n,C['on']); body='<path d="M3 10 8 15 18 4" stroke="#00EF39" stroke-width="2" fill="none"/>' if n=='active' else '<path d="M10 2 A8 8 0 1 1 2 10" stroke="#FFB52C" stroke-width="2" fill="none"/>' if n=='busy' else f'<circle cx="10" cy="10" r="7" fill="{col}"/>'; write(f'indicators/{n}',20,20,body)
for n in ['info','question','warning','error']: write('msgbox/'+n,80,80,icon(n,8,8,64,C['mixed'] if n=='warning' else C['error'] if n=='error' else None))
(R/'manifest.json').write_text(json.dumps(manifest,indent=2)); (R/'palette.toml').write_text('[defines]\n'+'\n'.join(f'{k.upper()} = "{v}"' for k,v in C.items())+'\n'); print(len(manifest))
