import subprocess,sys,struct
from pathlib import Path
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'console20/bench/single'))
from compact import update
def checksum(b):
 n=1
 for x in b:n=(n*31+x)&0xffffffff
 return struct.pack('<I',n)
app=bytes([42])+bytes(134)
h=struct.pack('<5I',0x31544f42,407,0x8020000,len(app),1)+checksum(app)+bytes(28)
p=subprocess.Popen([sys.argv[1], '--bridge'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True)
class Port:
 lost=False
 def write(self,b):
  print(b.hex(),file=p.stdin,flush=True)
  self.reply=bytes.fromhex(p.stdout.readline())
  if b[1]==3 and not self.lost:
   self.lost=True
   self.reply=b''
  return len(b)
 def read(self,n):return self.reply
update(Port(),h+checksum(h)+bytes(60)+app)
p.stdin.close()
if p.wait()!=0: raise RuntimeError('image rejected')
print('PASS Python to Compact C++ to SingleSlot, dropped ACK')
