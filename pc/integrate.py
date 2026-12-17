# SPDX-License-Identifier: GPL-2.0-or-later
"""Specialize the pinned Boxedwine host to the installed KOTOR I PC game."""
from pathlib import Path
import subprocess
import sys

def edit(path, old, new):
    s=path.read_text(encoding='utf-8')
    if s.count(old)!=1:
        raise ValueError(f"Unexpected upstream code in {path} near {old[:50]}")
    path.write_text(s.replace(old,new),encoding='utf-8')

def install(src):
    base=src/'project/msvc/BoxedWine'
    lib=base/'libuwp/libuwp.cpp'
    with lib.open('a',encoding='utf-8') as f:
        f.write(r"""
LIBAPI bool k1Locations(char* data, char* app, unsigned capacity) {
    try {
        auto local=winrt::to_string(winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path());
        auto installed=winrt::to_string(winrt::Windows::ApplicationModel::Package::Current().InstalledLocation().Path());
        if(local.empty() || installed.empty() || local.size()>=capacity || installed.size()>=capacity)return false;
        return !strcpy_s(data,capacity,local.c_str()) && !strcpy_s(app,capacity,installed.c_str());
    } catch(...) {return false;}
}
""")
    proj=base/'BoxedWine/BoxedWine.vcxproj'
    anchor=r'<ClCompile Include="..\..\..\..\platform\sdl\knativesystem.cpp" />'
    edit(proj,anchor,anchor+'\n    '+r'<ClCompile Include="..\..\..\..\pc\boot.cpp" />')
    sdl=src/'platform/sdl/knativesystem.cpp'
    edit(sdl,'int main(int argc, char** argv) {',"""
extern "C" __declspec(dllimport) bool k1Locations(char*,char*,unsigned);
int k1Boot();
int main(int argc, char** argv) {""")
    edit(sdl,'return boxedmain(argc, (const char**)argv);','return k1Boot();')
    before=sdl.read_text(encoding='utf-8')
    a=before.index('BString KNativeSystem::getLocalDirectory() {')
    b=before.index('bool KNativeSystem::clipboardHasText()',a)
    edit(sdl,before[a:b],r"""BString KNativeSystem::getLocalDirectory() {
    char state[1024]{},installed[1024]{};
    if(!k1Locations(state,installed,1024))return BString::empty;
    return BString::copy(state)+"\\";
}

""")
    main=src/'source/sdl/main.cpp'
    s=main.read_text()
    a=s.index('#ifdef BOXEDWINE_MSVC',s.index('int boxedmain('))
    b=s.index('#ifdef _DEBUG',a)
    edit(main,s[a:b],'')
    # A power-of-two callback block prevents SDL rounding the 5512-frame
    # request up after allocating the device buffer. Tested with 44.1 kHz PCM.
    # i386 libGL starts with ENDBR32 in compiler-generated frame_dummy.
    # The legacy i586 CPU model executes the 0F 1E /r hint as a NOP, just
    # like 0F 1F /r. Consume the ModR/M byte in both operand-size tables.
    decoder=src/'source/emulation/cpu/decoder.cpp'
    for first in ('nullptr','&seePrefetch'):
        row=first+', nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &decodeHintNop,'
        edit(decoder,row,row.replace('nullptr, &decodeHintNop,','&decodeHintNop, &decodeHintNop,'))
    audio=src/'platform/sdl/kdspaudio.cpp'
    for which in ('want','got'):
        edit(audio,f'this->{which}.samples = 5512;',f'this->{which}.samples = 1024;')
    for tool in ('corewindow.py','controls.py','vertex.py','multitex.py','saves.py','uwpgl.py'):
        subprocess.run([sys.executable,str(Path(__file__).with_name(tool)),str(src)],check=True)

if __name__=='__main__':
    install(Path(sys.argv[1]).resolve())
