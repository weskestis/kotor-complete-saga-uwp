# SPDX-License-Identifier: GPL-2.0-or-later
"""Assemble the compatibility filesystem without opening any PC game files."""
from pathlib import Path
from hashlib import sha256
from zipfile import ZipFile, ZIP_DEFLATED
from io import BytesIO

def checked(data, digest):
    if sha256(data).hexdigest() != digest:
        raise ValueError("Unexpected Wine input SHA256, re-audit upstream")
    return data

with ZipFile("web.zip") as base:
    z,=[p for p in base.namelist() if Path(p).name == 'boxedwine.zip']
    profile=checked(base.read(z), '55b26c04b46986c977d6ec18989623d983274e03a72d3dc2fb048fc74d1245f9')

with ZipFile(BytesIO(profile)) as src, ZipFile("Wine.zip","w",ZIP_DEFLATED) as out:
    for file in src.infolist():
        content=src.read(file)
        if file.filename=="home/username/.wine/user.reg":
            # Keep native OpenGL for Odyssey. Wine's DirectDraw pathway
            # used by Bink needs a software surface for the video frames.
            content+=br'''
[Software\\Wine\\Direct3D] 1736266454
"renderer"="gdi"
"csmt"=dword:00000000

'''
        out.writestr(file,content)
    for name,sha in {
        'dinput8.dll':'2555b5e742a42dfc8103ff4fd3e7fcb13872c8a67b4939953f3193fc1eab5f89',
        'glu32.dll':'43a0905f7bd2061def749c202091ee7148c4e1ae7f7d32f57c8538f124852754'
    }.items():
        data=Path("wine/usr/lib/i386-linux-gnu/wine/i386-windows",name).read_bytes()
        out.writestr('opt/wine/lib/wine/'+name,checked(data,sha))
    out.write("runtime/tools/opengl/libGL.so.1","lib/libGL.so.1")
    out.write('wine/usr/share/doc/libwine/copyright','licenses/Wine.txt')
