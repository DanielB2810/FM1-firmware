import zipfile,re
def load(path):
    z=zipfile.ZipFile(path); out=[]
    for n in z.namelist():
        t=z.read(n).decode('latin1'); toks=t.split(' ')
        P={}
        for m in re.finditer(r' (\d+) ([A-Za-z_][A-Za-z0-9_]*) (-?\d+(?:\.\d+)?(?:e-?\d+)?)(?= |$)',t):
            if int(m[1])==len(m[2]): P[m[2]]=float(m[3])
        out.append((n.split('/')[-1],P))
    return out
