import re, struct
d=open('third_part_information/program.bin','rb').read()
n=len(d)
kw=re.compile(rb'(?i)(music|sound|audio|pcm|wav|shutter|speaker|beep|volume|tone|melody|se_|voice)')
mins=4
res=[]
i=0
while i<n:
    # printable run
    j=i
    while j<n and 32<=d[j]<127:
        j+=1
    if j-i>=mins and kw.search(d[i:j]):
        res.append((i,d[i:j].decode('latin1')))
        i=j
    else:
        i+=1
print('keyword strings:',len(res))
for off,s in res[:400]:
    print(f'{off:08x}  {s[:100]}')
