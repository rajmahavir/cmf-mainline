"""Move the existing USB PHY endpoint to the device that owns usb-role-switch."""
from pathlib import Path
import hashlib,struct
b=Path("otg.dtb").read_bytes()
assert hashlib.sha256(b).hexdigest()=="fd43e99085f1917dba1a35c0018d8a5cbc6165c212c68f287e62521e7e13b57a"
word=lambda i:struct.unpack_from(">I",b,i)[0]
i=word(8)
path=[]
ranges={}
while True:
    start=i
    t=word(i)
    i+=4
    if t==1:
        j=b.index(0,i)
        path.append((b[i:j].decode(), start))
        i=(j+4)&~3
    elif t==2:
        ranges["/".join(n for n,_ in path)]=(path[-1][1],i)
        path.pop()
    elif t==3:
        i+=8+((word(i)+3)&~3)
    elif t==4: continue
    elif t==9: break
    else: raise ValueError(t)
root="/soc@0/usb0@11201000"
child=root+"/xhci0@11200000"
s,e=ranges[child+"/port"]
assert root+"/port" not in ranges and ranges[child][1]==e+4 and word(e)==2
new=b[:s]+b[e:e+4]+b[s:e]+b[e+4:]
assert len(new)==len(b)
Path("usb2.dtb").write_bytes(new)
print(hashlib.sha256(new).hexdigest())
