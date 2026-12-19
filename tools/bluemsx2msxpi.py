#!/usr/bin/env python3
"""MSXPi - converte ROMs no formato do blueMSX (ou qualquer pasta de ROMs) para o MSXPi.

Cada arquivo e identificado pelo SHA1 contra as definicoes de maquinas/extensoes do
openMSX (share/machines e share/extensions). As ROMs reconhecidas sao copiadas para
share/systemroms com o nome usado pelo openMSX; imagens de disco (.dsk) vao para disks/.
Os arquivos originais nao sao alterados.

Uso:  bluemsx2msxpi.py <raiz msxpi do pendrive> <pasta com ROMs> [<pasta> ...]
Ex.:  bluemsx2msxpi.py /media/MSX/msxpi /media/MSX/msxpi/share/machines/FS-A1WSX
"""
import hashlib, os, re, shutil, sys

def index_share(share):
    """sha1 -> (nome de arquivo openMSX, xml de origem)"""
    idx = {}
    for sub in ("machines", "extensions"):
        base = os.path.join(share, sub)
        for root, _, files in os.walk(base):
            for f in files:
                if not f.endswith(".xml"):
                    continue
                path = os.path.join(root, f)
                text = re.sub(r"<!--.*?-->", "", open(path, encoding="utf-8", errors="replace").read(), flags=re.S)
                for rom in re.findall(r"<rom>(.*?)</rom>", text, re.S):
                    names = re.findall(r"<filename>\s*(.*?)\s*</filename>", rom)
                    for sha in re.findall(r"<sha1>\s*([0-9a-fA-F]{40})\s*</sha1>", rom):
                        idx.setdefault(sha.lower(), (names[0] if names else sha.lower() + ".rom",
                                                     os.path.relpath(path, share)))
    return idx

def sha1(path):
    h = hashlib.sha1()
    with open(path, "rb") as fp:
        for chunk in iter(lambda: fp.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()

def main():
    if len(sys.argv) < 3:
        print(__doc__); return 2
    root = sys.argv[1]
    share = os.path.join(root, "share")
    sysroms = os.path.join(share, "systemroms")
    disks = os.path.join(root, "disks")
    os.makedirs(sysroms, exist_ok=True); os.makedirs(disks, exist_ok=True)
    idx = index_share(share)
    unknown = 0
    for src in sys.argv[2:]:
        for f in sorted(os.listdir(src)):
            p = os.path.join(src, f)
            if not os.path.isfile(p):
                continue
            ext = f.lower().rsplit(".", 1)[-1]
            if ext in ("dsk", "di1", "di2", "dmk", "xsa"):
                dst = os.path.join(disks, f)
                if not os.path.exists(dst):
                    shutil.copyfile(p, dst)
                print(f"disco   {f:28s} -> disks/{f}")
                continue
            if ext in ("ini", "txt", "cfg", "xml"):
                continue
            h = sha1(p)
            if h in idx:
                name, xml = idx[h]
                dst = os.path.join(sysroms, name)
                if not (os.path.exists(dst) and sha1(dst) == h):
                    shutil.copyfile(p, dst)
                print(f"ok      {f:28s} -> systemroms/{name}   ({xml})")
            else:
                unknown += 1
                print(f"???     {f:28s} SHA1 {h} nao consta em nenhuma maquina/extensao")
    if unknown:
        print(f"\n{unknown} arquivo(s) nao reconhecido(s): versao diferente da catalogada pelo openMSX.")
    return 0

if __name__ == "__main__":
    sys.exit(main())
